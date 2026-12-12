#include <sim/character-romance.hpp>

#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/household.hpp>
#include <sim/person.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chemistry lost for every step apart in age
static constexpr i32 skImplRomanceAgeGap = 15;

// returns the age the character looks, 0 when unknown
static
auto impl_romance_age(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	auto const * const appearance = (
		registry.try_get<csim::CharacterComponentAppearance>(character)
	);
	if (!appearance) { return 0; }
	return (
		static_cast<i32>(
			appearance->value.traits.get(csim::CharacterTrait::Age)
		)
	);
}

// -----------------------------------------------------------------------------
// -- character romance
// -----------------------------------------------------------------------------

auto csim::character_romance_possible(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> bool
{
	if (from == to) { return false; }
	PersonId const a = character_person(registry, from);
	PersonId const b = character_person(registry, to);
	if (!person_valid(a) || !person_valid(b)) { return false; }
	return person_sex(a) != person_sex(b);
}

auto csim::character_chemistry(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> i32
{
	if (!character_romance_possible(registry, from, to)) { return 0; }

	// -- something about them, mostly not much
	PersonId const a = character_person(registry, from);
	PersonId const b = character_person(registry, to);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = 0u,
			.entity = hash_u64_combine(a.value, b.value),
			.tag = hash_tag("character-chemistry"),
		}
	);
	i32 const x = static_cast<i32>(stream.nextU32Range(0u, 61u));
	i32 const y = static_cast<i32>(stream.nextU32Range(0u, 61u));
	i32 const spark = (x + y) / 2 - 20;

	// -- and how far apart in age
	i32 const ageFrom = impl_romance_age(registry, from);
	i32 const ageTo = impl_romance_age(registry, to);
	bool const ages = ageFrom != 0 && ageTo != 0;
	i32 const gap = ages ? std::abs(ageFrom - ageTo) : 0;
	return (
		std::clamp(
			spark - gap * skImplRomanceAgeGap,
			-skCharacterChemistryMax,
			skCharacterChemistryMax
		)
	);
}

auto csim::character_romance_meet(
	CharacterRomanceMeetInfo const & meetInfo,
	CharacterComponentMemory & memory
) -> void
{
	// -- only someone it could fall for, and only the first time
	entt::registry const & registry = meetInfo.registry;
	bool const possible = character_romance_possible(
		registry,
		meetInfo.character,
		meetInfo.other
	);
	if (!possible) { return; }
	MemoryTieTable & ties = memory.tiesMut();
	bool const known = ties.find(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction
	).has_value();
	if (known) { return; }

	// -- however much there is between them
	i32 const chemistry = (
		character_chemistry(registry, meetInfo.character, meetInfo.other)
	);
	ties.restAssign(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction,
		chemistry
	);
	if (chemistry == 0) { return; }
	ties.change(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction,
		MemoryTieReason {
			.action = MemoryAction::Impression,
			.change = static_cast<i8>(chemistry),
			.source = skMemoryPersonaSelf,
			.timestamp = meetInfo.timestamp,
		}
	);
}

// -----------------------------------------------------------------------------
// -- impl flirting
// -----------------------------------------------------------------------------

// how much someone has to fancy another to flirt with them, or flirt back,
//   and how much less when they are seeing each other already
static constexpr i32 skImplFlirtLeast = 20;
static constexpr i32 skImplFlirtBackLeast = 10;
static constexpr i32 skImplFlirtSeeingLeast = 10;

// how much more it takes while committed to someone else, before loyalty
static constexpr i32 skImplFlirtCommitted = 30;

// how likely flirting is on a turn, at middling outspokenness and
//   sociability
static constexpr f32 skImplFlirtChance = 0.25f;

// how long before flirting with the same person again, after being turned
//   down and after being flirted back at
static constexpr csim::CalendarDuration skImplFlirtSpurnedWait = (
	csim::CalendarDuration { csim::skCalendarTicksPerDay }
);
static constexpr csim::CalendarDuration skImplFlirtReturnedWait = (
	csim::CalendarDuration { csim::skCalendarTicksPerHour * 3u }
);

// least liking, and most fear, with which a flirt is returned
static constexpr i32 skImplFlirtBackLiking = -10;
static constexpr i32 skImplFlirtBackFear = 40;

// what a returned flirt does to the one who flirted and the one who flirted
//   back
static constexpr i32 skImplFlirtReturnedAttraction = 10;
static constexpr i32 skImplFlirtReturnedLiking = 3;
static constexpr i32 skImplFlirtBackAttraction = 8;
static constexpr i32 skImplFlirtBackLikingGain = 2;

// what being spurned does to the one who flirted, at its most tolerant, and
//   what being flirted with unwanted does to respect
static constexpr i32 skImplFlirtSpurnedAttraction = -10;
static constexpr i32 skImplFlirtSpurnedLiking = 3;
static constexpr i32 skImplFlirtUnwantedRespect = -4;

// how far off someone can be to make out the flirting, and how sure it is
static constexpr i32 skImplFlirtSeenRange = 6;
static constexpr u8 skImplFlirtSeenConfidence = 60u;

[[nodiscard]]
static
auto impl_romance_tie(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona,
	csim::MemoryTieKind const kind
) -> i32
{
	return memory.ties().strength(csim::skMemoryPersonaSelf, persona, kind);
}

static
auto impl_romance_feel(
	entt::registry & registry,
	entt::entity const from,
	entt::entity const to,
	csim::MemoryTieKind const kind,
	i32 const change,
	csim::CalendarTimestamp const now
) -> void
{
	if (change == 0) { return; }
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(from)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(to)
	);
	if (!persona) { return; }
	memory->tiesMut().change(
		csim::skMemoryPersonaSelf,
		*persona,
		kind,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Flirt,
			.change = static_cast<i8>(change),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

// returns who the character is committed to, or entt::null
[[nodiscard]]
static
auto impl_romance_partner(
	entt::registry const & registry,
	entt::entity const character
) -> entt::entity
{
	csim::PersonId const person = csim::character_person(registry, character);
	if (!csim::person_valid(person)) { return entt::null; }
	std::optional<csim::PersonId> const partner = csim::bond_partner(person);
	if (!partner) { return entt::null; }
	return csim::person_entity(*partner);
}

// returns the romance between the two that isn't over, if any
[[nodiscard]]
static
auto impl_romance_between(
	entt::registry const & registry,
	entt::entity const a,
	entt::entity const b
) -> std::optional<csim::Bond>
{
	csim::PersonId const x = csim::character_person(registry, a);
	csim::PersonId const y = csim::character_person(registry, b);
	if (!csim::person_valid(x) || !csim::person_valid(y)) {
		return std::nullopt;
	}
	std::optional<csim::Bond> const bond = (
		csim::bond_find(x, y, csim::BondKind::Romance)
	);
	if (!bond || !csim::romance_stage_current(bond->stage)) {
		return std::nullopt;
	}
	return bond;
}

// returns how much more it takes the character to flirt with the other,
//   for being committed to someone else, the more so the more loyal
[[nodiscard]]
static
auto impl_romance_held_back(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> i32
{
	entt::entity const partner = impl_romance_partner(registry, character);
	if (partner == entt::null || partner == other) { return 0; }
	u8 const loyalty = csim::character_personality_base(
		registry,
		character
	).loyalty;
	return skImplFlirtCommitted + loyalty / 2;
}

// lets the one believe the two are flirting, unless it already believes they
//   are further along
static
auto impl_romance_believe(
	entt::registry & registry,
	entt::entity const believer,
	entt::entity const a,
	entt::entity const b,
	csim::RomanceStage const stage,
	u8 const confidence,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(believer)
	);
	if (!memory) { return; }
	auto const persona = [&](entt::entity const who) {
		return (
			who == believer
			? std::optional { csim::skMemoryPersonaSelf }
			: memory->personas().believedPersona(who)
		);
	};
	std::optional<csim::MemoryPersona> const x = persona(a);
	std::optional<csim::MemoryPersona> const y = persona(b);
	if (!x || !y) { return; }
	std::optional<csim::MemoryBondBelief> const before = (
		memory->bonds().find(*x, *y, csim::BondKind::Romance)
	);
	bool const further = (
		before
		&& csim::romance_stage_current(stage)
		&& csim::romance_stage_current(before->stage)
		&& before->stage > stage
	);
	if (further) { return; }
	memory->bondsMut().believe(
		csim::MemoryBondBelief {
			.a = *x,
			.b = *y,
			.kind = csim::BondKind::Romance,
			.stage = stage,
			.source = csim::skMemoryPersonaSelf,
			.confidence = confidence,
			.timestamp = now,
		}
	);
}

// lets anyone close enough to make out the line believe what it says of the
//   speaker and the one it was said to
static
auto impl_romance_overheard(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::RomanceStage const stage,
	csim::CalendarTimestamp const now
) -> void
{
	auto const view = registry.view<
		csim::CharacterComponentMemory const,
		csim::CharacterComponentPosition const
	>();
	for (auto const [other, memory, position] : view.each()) {
		if (other == action.speaker || other == action.addressee) { continue; }
		i32v2 const offset = action.position.position - position.value.position;
		i32 const distance = std::max(std::abs(offset.x), std::abs(offset.y));
		if (distance > skImplFlirtSeenRange) { continue; }
		if (!csim::speech_audible(action, position.value)) { continue; }
		impl_romance_believe(
			registry,
			other,
			action.addressee,
			action.speaker,
			stage,
			skImplFlirtSeenConfidence,
			now
		);
	}
}

// lets the flirt returned be taken in, by the two and anyone who made it out
static
auto impl_romance_returned(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	entt::entity const flirter = action.addressee;
	entt::entity const target = action.speaker;

	// -- fancying each other more
	impl_romance_feel(
		registry,
		flirter,
		target,
		Kind::Attraction,
		skImplFlirtReturnedAttraction,
		now
	);
	impl_romance_feel(
		registry,
		flirter,
		target,
		Kind::Liking,
		skImplFlirtReturnedLiking,
		now
	);
	impl_romance_feel(
		registry,
		target,
		flirter,
		Kind::Attraction,
		skImplFlirtBackAttraction,
		now
	);
	impl_romance_feel(
		registry,
		target,
		flirter,
		Kind::Liking,
		skImplFlirtBackLikingGain,
		now
	);

	// -- something between them, unless there is already
	std::optional<csim::Bond> const seeing = (
		impl_romance_between(registry, flirter, target)
	);
	csim::PersonId const a = csim::character_person(registry, flirter);
	csim::PersonId const b = csim::character_person(registry, target);
	if (!seeing && csim::person_valid(a) && csim::person_valid(b)) {
		csim::bond_set(
			csim::BondSetInfo {
				.a = a,
				.b = b,
				.kind = csim::BondKind::Romance,
				.stage = csim::RomanceStage::Flirting,
				.timestamp = now,
			}
		);
	}
	csim::RomanceStage const stage = (
		seeing ? seeing->stage : csim::RomanceStage::Flirting
	);
	impl_romance_believe(registry, flirter, flirter, target, stage, 100u, now);
	impl_romance_believe(registry, target, flirter, target, stage, 100u, now);

	// -- and anyone close enough to make it out
	impl_romance_overheard(
		registry,
		action,
		csim::RomanceStage::Flirting,
		now
	);
}

// lets the one who flirted feel the sting of being spurned, the more so the
//   less tolerant, and the one spurning mind being flirted with unwanted
static
auto impl_romance_spurned(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	entt::entity const flirter = action.addressee;
	entt::entity const target = action.speaker;
	u8 const tolerance = csim::character_personality_base(
		registry,
		flirter
	).tolerance;
	impl_romance_feel(
		registry,
		flirter,
		target,
		Kind::Attraction,
		skImplFlirtSpurnedAttraction,
		now
	);
	impl_romance_feel(
		registry,
		flirter,
		target,
		Kind::Liking,
		-(skImplFlirtSpurnedLiking + (100 - tolerance) / 12),
		now
	);
	impl_romance_feel(
		registry,
		target,
		flirter,
		Kind::Respect,
		skImplFlirtUnwantedRespect,
		now
	);
}

static
auto impl_romance_record(
	entt::registry & registry,
	entt::entity const character,
	csim::CharacterFlirt const & flirt
) -> void
{
	auto * const romance = (
		registry.try_get<csim::CharacterComponentRomance>(character)
	);
	if (romance) { romance->flirtRecord(flirt); }
}

// -----------------------------------------------------------------------------
// -- impl proposals
// -----------------------------------------------------------------------------

// how attracted someone has to be for a fling, before romanticism lowers or
//   raises it, and to go out
static constexpr i32 skImplDesireHookup = 40;
static constexpr i32 skImplDesireDating = 30;
static constexpr i32 skImplDesireDatingLiking = 20;
static constexpr u8 skImplDesireDatingRomantic = 30u;

// liking, respect, attraction, romanticism and familiarity it takes to want
//   to be together, and to marry
static constexpr i32 skImplDesireSteadyLiking = 40;
static constexpr i32 skImplDesireSteadyRespect = 30;
static constexpr i32 skImplDesireSteadyAttraction = 15;
static constexpr u8 skImplDesireSteadyRomantic = 35u;
static constexpr u32 skImplDesireSteadyFamiliar = 30u;
static constexpr i32 skImplDesireMarriedLiking = 50;
static constexpr i32 skImplDesireMarriedRespect = 60;
static constexpr i32 skImplDesireMarriedAttraction = 5;
static constexpr u8 skImplDesireMarriedRomantic = 50u;
static constexpr u32 skImplDesireMarriedFamiliar = 50u;

// how much more drawn someone is to whoever it is already seeing
static constexpr i32 skImplDesireSeeing = 10;

// fear past which nothing is wanted
static constexpr i32 skImplDesireFear = 50;

// romanticism from which dating is wanted over a fling, and up to which a
//   fling is agreed to by someone who wanted to date
static constexpr u8 skImplDesireRomantic = 50u;
static constexpr u8 skImplDesireFlingAgreeable = 60u;

// how likely asking is on a turn, at middling outspokenness and
//   sociability, and days before asking again after a no, for each rank
static constexpr f32 skImplProposeChance = 0.2f;
static constexpr u64 skImplProposeAgainDays = 2u;

// what a yes does to both, for each rank and one more
static constexpr i32 skImplProposalYesLiking = 3;
static constexpr i32 skImplProposalYesAttraction = 3;
static constexpr i32 skImplProposalYesRespect = 2;

// what a no does to the one asking, at its most tolerant and patient, for
//   each rank and one more
static constexpr i32 skImplProposalNoLiking = 4;
static constexpr i32 skImplProposalNoAttraction = 5;

// how much respect the one asked loses for being asked far too soon
static constexpr i32 skImplProposalForwardRespect = -5;

// how sure those living with them are of a couple getting together
static constexpr u8 skImplProposalHouseholdConfidence = 95u;

// lets everyone the two live with believe they are together now
static
auto impl_romance_household_told(
	entt::registry & registry,
	entt::entity const a,
	entt::entity const b,
	csim::RomanceStage const stage,
	csim::CalendarTimestamp const now
) -> void
{
	for (entt::entity const party : { a, b }) {
		auto const * const home = (
			registry.try_get<csim::CharacterComponentHousehold>(party)
		);
		if (!home || !csim::household_valid(home->household)) { continue; }
		srat::slice<entt::entity const> const members = (
			csim::household_members(home->household)
		);
		for (entt::entity const member : members) {
			if (member == a || member == b) { continue; }
			impl_romance_believe(
				registry,
				member,
				a,
				b,
				stage,
				skImplProposalHouseholdConfidence,
				now
			);
		}
	}
}

// lets the two take the yes in, and whoever would know of it
static
auto impl_romance_proposal_yes(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	entt::entity const proposer = action.addressee;
	entt::entity const accepter = action.speaker;
	csim::RomanceStage const stage = action.content.romance;
	csim::PersonId const a = csim::character_person(registry, proposer);
	csim::PersonId const b = csim::character_person(registry, accepter);
	if (!csim::person_valid(a) || !csim::person_valid(b)) { return; }

	// -- that far now
	csim::bond_set(
		csim::BondSetInfo {
			.a = a,
			.b = b,
			.kind = csim::BondKind::Romance,
			.stage = stage,
			.timestamp = now,
		}
	);

	// -- and happy of it, the more so the further
	i32 const scale = csim::romance_stage_rank(stage) + 1;
	for (bool const first : { true, false }) {
		entt::entity const from = first ? proposer : accepter;
		entt::entity const to = first ? accepter : proposer;
		impl_romance_feel(
			registry,
			from,
			to,
			Kind::Liking,
			skImplProposalYesLiking * scale,
			now
		);
		impl_romance_feel(
			registry,
			from,
			to,
			Kind::Attraction,
			skImplProposalYesAttraction * scale,
			now
		);
		impl_romance_feel(
			registry,
			from,
			to,
			Kind::Respect,
			skImplProposalYesRespect * scale,
			now
		);
		impl_romance_believe(
			registry,
			from,
			proposer,
			accepter,
			stage,
			100u,
			now
		);
	}

	// -- which those at home and around them come to know, unless it is a
	//   fling
	if (csim::romance_stage_committed(stage)) {
		impl_romance_household_told(registry, proposer, accepter, stage, now);
	}
	if (stage != csim::RomanceStage::Hookup) {
		impl_romance_overheard(registry, action, stage, now);
	}
}

// lets the one asking feel the no, the more so the further it asked for and
//   the less tolerant and patient it is, and the one asked mind being asked
//   far too soon
static
auto impl_romance_proposal_no(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	entt::entity const proposer = action.addressee;
	entt::entity const refuser = action.speaker;
	csim::RomanceStage const stage = action.content.romance;
	i32 const scale = csim::romance_stage_rank(stage) + 1;
	csim::CharacterPersonality const own = (
		csim::character_personality_base(registry, proposer)
	);
	impl_romance_feel(
		registry,
		proposer,
		refuser,
		Kind::Liking,
		-(skImplProposalNoLiking * scale + (100 - own.tolerance) / 15),
		now
	);
	impl_romance_feel(
		registry,
		proposer,
		refuser,
		Kind::Attraction,
		-skImplProposalNoAttraction * scale,
		now
	);
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(proposer)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory
		? memory->personas().believedPersona(refuser)
		: std::nullopt
	);
	if (persona) {
		memory->irritate(
			*persona,
			(100 - own.patience) / 10 * scale,
			csim::MemoryAction::Proposal,
			now
		);
	}

	// -- far more than it wanted
	std::optional<csim::RomanceStage> const wanted = (
		csim::character_romance_desire(registry, refuser, proposer)
	);
	i32 const wantedRank = (
		wanted ? csim::romance_stage_rank(*wanted) : -1
	);
	if (csim::romance_stage_rank(stage) > wantedRank + 1) {
		impl_romance_feel(
			registry,
			refuser,
			proposer,
			Kind::Respect,
			skImplProposalForwardRespect,
			now
		);
	}
}

// -----------------------------------------------------------------------------
// -- impl break-ups
// -----------------------------------------------------------------------------

// satisfaction below which someone of no loyalty at all leaves, and how much
//   lower each point of loyalty lets it go
static constexpr i32 skImplBreakupLeast = 15;
static constexpr i32 skImplBreakupLoyalty = 2;

// how likely leaving is on a turn, once it would
static constexpr f32 skImplBreakupChance = 0.5f;

// what being left does to whoever is left, at its most patient, and to
//   whoever leaves
static constexpr i32 skImplBreakupLiking = -20;
static constexpr i32 skImplBreakupAttraction = -10;
static constexpr i32 skImplBreakupIrritation = 15;
static constexpr i32 skImplBreakupLeaverAttraction = -5;

// hour of the night flirting that went nowhere is forgotten, and days it is
//   given first
static constexpr u64 skImplRomanceFadeHour = 4u;
static constexpr u64 skImplRomanceFadeDays = 3u;

// lets the two take in that it is over, and whoever would know of it
static
auto impl_romance_breakup(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	entt::entity const leaver = action.speaker;
	entt::entity const left = action.addressee;
	csim::PersonId const a = csim::character_person(registry, leaver);
	csim::PersonId const b = csim::character_person(registry, left);
	if (!csim::person_valid(a) || !csim::person_valid(b)) { return; }
	std::optional<csim::Bond> const bond = (
		csim::bond_find(a, b, csim::BondKind::Romance)
	);
	if (!bond || !csim::romance_stage_current(bond->stage)) { return; }

	// -- over
	csim::bond_set(
		csim::BondSetInfo {
			.a = a,
			.b = b,
			.kind = csim::BondKind::Romance,
			.stage = csim::RomanceStage::Ex,
			.timestamp = now,
		}
	);

	// -- hurt and angry, the more so the less patient
	u8 const patience = (
		csim::character_personality_base(registry, left).patience
	);
	auto const feel = [&](
		entt::entity const from,
		entt::entity const to,
		Kind const kind,
		i32 const change
	) {
		auto * const memory = (
			registry.try_get<csim::CharacterComponentMemory>(from)
		);
		if (!memory) { return; }
		std::optional<csim::MemoryPersona> const persona = (
			memory->personas().believedPersona(to)
		);
		if (!persona) { return; }
		if (kind == Kind::Irritation) {
			memory->irritate(
				*persona,
				change,
				csim::MemoryAction::BreakUp,
				now
			);
			return;
		}
		memory->tiesMut().change(
			csim::skMemoryPersonaSelf,
			*persona,
			kind,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::BreakUp,
				.change = static_cast<i8>(change),
				.source = csim::skMemoryPersonaSelf,
				.timestamp = now,
			}
		);
	};
	feel(left, leaver, Kind::Liking, skImplBreakupLiking);
	feel(left, leaver, Kind::Attraction, skImplBreakupAttraction);
	feel(
		left,
		leaver,
		Kind::Irritation,
		skImplBreakupIrritation + (100 - patience) / 4
	);
	feel(leaver, left, Kind::Attraction, skImplBreakupLeaverAttraction);

	// -- which both know, and those at home and around them come to
	csim::RomanceStage const ex = csim::RomanceStage::Ex;
	impl_romance_believe(registry, leaver, leaver, left, ex, 100u, now);
	impl_romance_believe(registry, left, leaver, left, ex, 100u, now);
	if (csim::romance_stage_committed(bond->stage)) {
		impl_romance_household_told(registry, leaver, left, ex, now);
	}
	impl_romance_overheard(registry, action, ex, now);
}

// -----------------------------------------------------------------------------
// -- flirting
// -----------------------------------------------------------------------------

auto csim::CharacterComponentRomance::flirt(
	entt::entity const other
) const -> CharacterFlirt const *
{
	auto const it = std::ranges::find(flirts, other, &CharacterFlirt::who);
	return it == flirts.end() ? nullptr : &*it;
}

auto csim::CharacterComponentRomance::flirtRecord(
	CharacterFlirt const & flirt
) -> void
{
	auto const it = std::ranges::find(flirts, flirt.who, &CharacterFlirt::who);
	if (it == flirts.end()) {
		flirts.emplace_back(flirt);
		return;
	}
	*it = flirt;
}

auto csim::CharacterComponentRomance::proposal(
	entt::entity const other
) const -> CharacterProposal const *
{
	auto const it = (
		std::ranges::find(proposals, other, &CharacterProposal::who)
	);
	return it == proposals.end() ? nullptr : &*it;
}

auto csim::CharacterComponentRomance::proposalRecord(
	CharacterProposal const & proposal
) -> void
{
	auto const it = std::ranges::find(
		proposals,
		proposal.who,
		&CharacterProposal::who
	);
	if (it == proposals.end()) {
		proposals.emplace_back(proposal);
		return;
	}
	*it = proposal;
}

auto csim::romance_stage_rank(RomanceStage const stage) -> i32
{
	switch (stage) {
		case RomanceStage::Flirting: return 0;
		case RomanceStage::Dating:
		case RomanceStage::Hookup:
			return 1;
		case RomanceStage::Steady: return 2;
		case RomanceStage::Married: return 3;
		case RomanceStage::Ex: return -1;
	}
	return -1;
}

auto csim::character_romance_desire(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> std::optional<RomanceStage>
{
	if (!character_romance_possible(registry, character, other)) {
		return std::nullopt;
	}
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!memory) { return std::nullopt; }
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(other)
	);
	if (!persona) { return std::nullopt; }
	i32 const attraction = (
		impl_romance_tie(*memory, *persona, MemoryTieKind::Attraction)
	);
	i32 const respect = (
		impl_romance_tie(*memory, *persona, MemoryTieKind::Respect)
	);
	i32 const fear = impl_romance_tie(*memory, *persona, MemoryTieKind::Fear);
	i32 const liking = memory->liking(*persona);
	u32 const familiar = memory_persona_familiarity_percent(
		memory->personas().data(*persona).familiarity
	);
	if (fear >= skImplDesireFear) { return std::nullopt; }
	CharacterPersonality const personality = (
		character_personality_base(registry, character)
	);
	u8 const romantic = personality.romanticism;
	i32 const held = impl_romance_held_back(registry, character, other);
	bool const seeing = (
		impl_romance_between(registry, character, other).has_value()
	);
	i32 const drawn = attraction - held + (seeing ? skImplDesireSeeing : 0);

	// -- for good, unless committed to someone else
	if (held == 0) {
		bool const marry = (
			liking >= skImplDesireMarriedLiking
			&& respect >= skImplDesireMarriedRespect
			&& attraction >= skImplDesireMarriedAttraction
			&& romantic >= skImplDesireMarriedRomantic
			&& familiar >= skImplDesireMarriedFamiliar
		);
		if (marry) { return RomanceStage::Married; }
		bool const steady = (
			liking >= skImplDesireSteadyLiking
			&& respect >= skImplDesireSteadyRespect
			&& attraction >= skImplDesireSteadyAttraction
			&& romantic >= skImplDesireSteadyRomantic
			&& familiar >= skImplDesireSteadyFamiliar
		);
		if (steady) { return RomanceStage::Steady; }
	}

	// -- going out, or a fling, the less romantic the sooner
	bool const date = (
		drawn >= skImplDesireDating
		&& liking >= skImplDesireDatingLiking
		&& romantic >= skImplDesireDatingRomantic
	);
	i32 const flingLeast = skImplDesireHookup - (50 - romantic) / 2;
	bool const fling = drawn >= flingLeast && liking >= 0;
	if (date && (!fling || romantic >= skImplDesireRomantic)) {
		return RomanceStage::Dating;
	}
	if (fling) { return RomanceStage::Hookup; }
	return std::nullopt;
}

auto csim::character_propose_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<CharacterProposalPick>
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	auto const * const romance = (
		registry.try_get<CharacterComponentRomance>(speaker)
	);
	if (!romance) { return std::nullopt; }

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("propose"),
		}
	);
	CharacterPersonality const personality = (
		character_personality(registry, speaker)
	);
	f32 const bold = (
		static_cast<f32>(personality.outspokenness + personality.sociability)
		/ 100.0f
	);
	if (!stream.nextChance(skImplProposeChance * bold)) { return std::nullopt; }

	// -- whoever it wants the most more with, past where they are
	entt::entity const partner = impl_romance_partner(registry, speaker);
	bool const watched = (
		partner != entt::null
		&& std::ranges::contains(pickInfo.participants, partner)
	);
	std::optional<CharacterProposalPick> best {};
	i32 bestGap = 0;
	u64 const today = calendar_day_index(pickInfo.timestamp);
	for (entt::entity const other : pickInfo.participants) {
		if (other == speaker) { continue; }
		if (watched && other != partner) { continue; }
		std::optional<RomanceStage> const wanted = (
			character_romance_desire(registry, speaker, other)
		);
		if (!wanted) { continue; }
		std::optional<Bond> const now = (
			impl_romance_between(registry, speaker, other)
		);
		i32 const gap = (
			romance_stage_rank(*wanted)
			- (now ? romance_stage_rank(now->stage) : -1)
		);
		if (gap <= bestGap) { continue; }

		// -- not again so soon after a no
		CharacterProposal const * const last = romance->proposal(other);
		bool const waiting = (
			last
			&& !last->accepted
			&& calendar_day_index(last->at)
				+ skImplProposeAgainDays
					* static_cast<u64>(romance_stage_rank(last->stage) + 1)
				> today
		);
		if (waiting) { continue; }
		best = CharacterProposalPick { .who = other, .stage = *wanted };
		bestGap = gap;
	}
	return best;
}

auto csim::character_propose_answer(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const proposer,
	RomanceStage const stage
) -> CommunicationKind
{
	// -- never in front of a partner
	entt::entity const partner = impl_romance_partner(registry, character);
	auto const * const conversation = (
		registry.try_get<CharacterComponentConversation>(character)
	);
	bool const watched = (
		partner != entt::null
		&& partner != proposer
		&& conversation
		&& conversation_valid(conversation->conversation)
		&& std::ranges::contains(
			conversation_participants(conversation->conversation),
			partner
		)
	);
	if (watched) { return CommunicationKind::ProposalNo; }

	// -- wants at least as much, and a fling only from the not so romantic
	std::optional<RomanceStage> const wanted = (
		character_romance_desire(registry, character, proposer)
	);
	if (!wanted) { return CommunicationKind::ProposalNo; }
	if (romance_stage_rank(*wanted) < romance_stage_rank(stage)) {
		return CommunicationKind::ProposalNo;
	}
	bool const fling = (
		stage == RomanceStage::Hookup && *wanted != RomanceStage::Hookup
	);
	u8 const romantic = (
		character_personality_base(registry, character).romanticism
	);
	if (fling && romantic > skImplDesireFlingAgreeable) {
		return CommunicationKind::ProposalNo;
	}
	return CommunicationKind::ProposalYes;
}

auto csim::character_flirt_pick(
	CharacterGossipPickInfo const & pickInfo
) -> entt::entity
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(speaker)
	);
	auto const * const romance = (
		registry.try_get<CharacterComponentRomance>(speaker)
	);
	if (!memory || !romance) { return entt::null; }

	// -- never in front of a partner
	entt::entity const partner = impl_romance_partner(registry, speaker);
	bool const watched = (
		partner != entt::null
		&& std::ranges::contains(pickInfo.participants, partner)
	);
	if (watched) { return entt::null; }

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("flirt"),
		}
	);
	CharacterPersonality const personality = (
		character_personality(registry, speaker)
	);
	f32 const bold = (
		static_cast<f32>(personality.outspokenness + personality.sociability)
		/ 100.0f
	);
	if (!stream.nextChance(skImplFlirtChance * bold)) { return entt::null; }

	// -- whoever it fancies the most past what holds it back
	entt::entity best = entt::null;
	i32 bestMargin = -1;
	for (entt::entity const other : pickInfo.participants) {
		if (!character_romance_possible(registry, speaker, other)) { continue; }
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		if (!persona) { continue; }

		// -- not again so soon
		CharacterFlirt const * const last = romance->flirt(other);
		if (last) {
			CalendarDuration const wait = (
				last->returned
				? skImplFlirtReturnedWait
				: skImplFlirtSpurnedWait
			);
			if (pickInfo.timestamp < last->at + wait) { continue; }
		}
		bool const seeing = (
			impl_romance_between(registry, speaker, other).has_value()
		);
		i32 const least = (
			(seeing ? skImplFlirtSeeingLeast : skImplFlirtLeast)
			+ impl_romance_held_back(registry, speaker, other)
		);
		i32 const margin = (
			impl_romance_tie(*memory, *persona, MemoryTieKind::Attraction)
			- least
		);
		if (margin <= bestMargin) { continue; }
		best = other;
		bestMargin = margin;
	}
	return best;
}

auto csim::character_flirt_answer(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const flirter
) -> CommunicationKind
{
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!memory) { return CommunicationKind::Spurn; }
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(flirter)
	);
	if (!persona) { return CommunicationKind::Spurn; }

	// -- never in front of a partner
	entt::entity const partner = impl_romance_partner(registry, character);
	auto const * const conversation = (
		registry.try_get<CharacterComponentConversation>(character)
	);
	bool const watched = (
		partner != entt::null
		&& partner != flirter
		&& conversation
		&& conversation_valid(conversation->conversation)
		&& std::ranges::contains(
			conversation_participants(conversation->conversation),
			partner
		)
	);
	if (watched) { return CommunicationKind::Spurn; }

	// -- fancies them back, enough to get past what holds it back
	i32 const least = (
		skImplFlirtBackLeast
		+ impl_romance_held_back(registry, character, flirter)
	);
	i32 const fancies = (
		impl_romance_tie(*memory, *persona, MemoryTieKind::Attraction)
	);
	bool const back = (
		character_romance_possible(registry, character, flirter)
		&& fancies >= least
		&& memory->liking(*persona) >= skImplFlirtBackLiking
		&& impl_romance_tie(*memory, *persona, MemoryTieKind::Fear)
			< skImplFlirtBackFear
	);
	return back ? CommunicationKind::FlirtBack : CommunicationKind::Spurn;
}

auto csim::character_romance_satisfaction(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> i32
{
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!memory) { return 0; }
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(other)
	);
	if (!persona) { return 0; }
	return (
		impl_romance_tie(*memory, *persona, MemoryTieKind::Respect)
		+ memory->liking(*persona) / 2
		+ impl_romance_tie(*memory, *persona, MemoryTieKind::Attraction) / 4
		- memory->irritation(*persona) / 2
	);
}

auto csim::character_breakup_pick(
	CharacterGossipPickInfo const & pickInfo
) -> entt::entity
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	u8 const loyalty = character_personality_base(registry, speaker).loyalty;
	i32 const least = (
		skImplBreakupLeast - static_cast<i32>(loyalty) / skImplBreakupLoyalty
	);

	// -- the one it is least happy with, past what its loyalty puts up with
	entt::entity worst = entt::null;
	i32 worstSatisfaction = least;
	for (entt::entity const other : pickInfo.participants) {
		if (other == speaker) { continue; }
		std::optional<Bond> const bond = (
			impl_romance_between(registry, speaker, other)
		);
		if (!bond || bond->stage == RomanceStage::Flirting) { continue; }
		i32 const satisfaction = (
			character_romance_satisfaction(registry, speaker, other)
		);
		if (satisfaction >= worstSatisfaction) { continue; }
		worst = other;
		worstSatisfaction = satisfaction;
	}
	if (worst == entt::null) { return entt::null; }

	// -- and has it out with them
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("breakup"),
		}
	);
	return stream.nextChance(skImplBreakupChance) ? worst : entt::null;
}

auto csim::characters_romance_fade(
	CharactersRomanceInfo const & romanceInfo
) -> void
{
	// -- once a night
	CalendarTimestamp const now = romanceInfo.timestamp;
	u64 const hour = calendar_hours(skImplRomanceFadeHour).ticks;
	if (now.tick % skCalendarTicksPerDay != hour) { return; }
	entt::registry & registry = romanceInfo.registry;

	// -- flirting neither wants anything more from
	std::vector<Bond> const all (bonds().begin(), bonds().end());
	for (Bond const & bond : all) {
		if (bond.kind != BondKind::Romance) { continue; }
		if (bond.stage != RomanceStage::Flirting) { continue; }
		bool const young = (
			calendar_day_index(bond.stageSince) + skImplRomanceFadeDays
			> calendar_day_index(now)
		);
		if (young) { continue; }
		entt::entity const a = person_entity(bond.a);
		entt::entity const b = person_entity(bond.b);
		if (a == entt::null || b == entt::null) { continue; }
		bool const wanted = (
			character_romance_desire(registry, a, b).has_value()
			|| character_romance_desire(registry, b, a).has_value()
		);
		if (wanted) { continue; }
		bond_end(bond.a, bond.b, BondKind::Romance);
		for (bool const first : { true, false }) {
			entt::entity const self = first ? a : b;
			entt::entity const other = first ? b : a;
			auto * const memory = (
				registry.try_get<CharacterComponentMemory>(self)
			);
			if (!memory) { continue; }
			std::optional<MemoryPersona> const persona = (
				memory->personas().believedPersona(other)
			);
			if (!persona) { continue; }
			memory->bondsMut().disbelieve(
				skMemoryPersonaSelf,
				*persona,
				BondKind::Romance
			);
		}
	}
}

// takes in a proposal, or its answer
static
auto impl_romance_proposal_settle(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::CommunicationKind;
	bool const asked = action.content.kind == Kind::Propose;
	bool const yes = action.content.kind == Kind::ProposalYes;
	entt::entity const proposer = asked ? action.speaker : action.addressee;
	entt::entity const proposed = asked ? action.addressee : action.speaker;
	auto * const romance = (
		registry.try_get<csim::CharacterComponentRomance>(proposer)
	);
	if (romance) {
		romance->proposalRecord(
			csim::CharacterProposal {
				.who = proposed,
				.stage = action.content.romance,
				.at = now,
				.accepted = yes,
			}
		);
	}
	if (asked) { return; }
	if (yes) {
		impl_romance_proposal_yes(registry, action, now);
		return;
	}
	impl_romance_proposal_no(registry, action, now);
}

auto csim::characters_romance_settle(
	CharactersRomanceInfo const & romanceInfo
) -> void
{
	if (romanceInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = romanceInfo.registry;
	CalendarTimestamp const previous = (
		romanceInfo.timestamp - CalendarDuration { 1u }
	);
	CalendarTimestamp const now = romanceInfo.timestamp;

	// -- last tick's flirting and proposing, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		bool const valid = (
			registry.valid(action.speaker) && registry.valid(action.addressee)
		);
		if (!valid) { continue; }
		bool const proposing = (
			action.content.kind == CommunicationKind::Propose
			|| action.content.kind == CommunicationKind::ProposalYes
			|| action.content.kind == CommunicationKind::ProposalNo
		);
		if (proposing) {
			impl_romance_proposal_settle(registry, action, now);
			continue;
		}
		if (action.content.kind == CommunicationKind::BreakUp) {
			impl_romance_breakup(registry, action, now);
			continue;
		}
		bool const flirting = (
			action.content.kind == CommunicationKind::Flirt
			|| action.content.kind == CommunicationKind::FlirtBack
			|| action.content.kind == CommunicationKind::Spurn
		);
		if (!flirting) { continue; }
		if (action.content.kind == CommunicationKind::Flirt) {
			impl_romance_record(
				registry,
				action.speaker,
				CharacterFlirt {
					.who = action.addressee,
					.at = now,
					.returned = false,
				}
			);
			continue;
		}
		if (action.content.kind == CommunicationKind::Spurn) {
			impl_romance_spurned(registry, action, now);
			continue;
		}

		// -- flirted back
		impl_romance_returned(registry, action, now);
		for (bool const flirter : { true, false }) {
			impl_romance_record(
				registry,
				flirter ? action.addressee : action.speaker,
				CharacterFlirt {
					.who = flirter ? action.speaker : action.addressee,
					.at = now,
					.returned = true,
				}
			);
		}
	}
}

auto csim::characters_romance_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 8> const sections {{
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<Household>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_write<CharacterComponentRomance>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<Bond>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-romance-settle",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_romance_settle(
					CharactersRomanceInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- flirting that went nowhere, once a night
	srat::array<ScheduleSection, 5> const fadeSections {{
		schedule_section_read<CharacterComponentPerson>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentAppearance>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<Bond>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-romance-fade",
			.sections = { fadeSections.ptr(), fadeSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_romance_fade(
					CharactersRomanceInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}
