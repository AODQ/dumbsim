#include <sim/character-romance.hpp>

#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/household.hpp>
#include <sim/lore.hpp>
#include <sim/memory-report.hpp>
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
//   and what it still feels for whoever it is with
static constexpr i32 skImplFlirtCommitted = 10;

// familiarity, out of 100, with which someone knows a partner well enough to
//   tell on them
static constexpr u32 skImplRomanceWitnessFamiliar = 20u;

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
	csim::CalendarTimestamp const now,
	csim::MemoryAction const why = csim::MemoryAction::Flirt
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
			.action = why,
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
//   for being committed to someone else, the more so the more loyal and the
//   more it still fancies, respects or fears whoever it is with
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
	i32 held = skImplFlirtCommitted + loyalty / 2;
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory
		? memory->personas().believedPersona(partner)
		: std::nullopt
	);
	if (!persona) { return held; }
	using Kind = csim::MemoryTieKind;
	i32 const attraction = (
		impl_romance_tie(*memory, *persona, Kind::Attraction)
	);
	i32 const respect = impl_romance_tie(*memory, *persona, Kind::Respect);
	held += std::max(attraction, 0) / 3;
	held += std::max(respect, 0) / 4;
	held += impl_romance_tie(*memory, *persona, Kind::Fear) / 3;
	return held;
}

// returns true if nobody else in the conversation knows whoever the
//   character is committed to, so that it could carry on unseen
[[nodiscard]]
static
auto impl_romance_unseen(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other,
	srat::slice<entt::entity const> const participants
) -> bool
{
	entt::entity const partner = impl_romance_partner(registry, character);
	if (partner == entt::null || partner == other) { return true; }
	return std::ranges::none_of(
		participants,
		[&](entt::entity const watcher) {
			if (watcher == character || watcher == other) { return false; }
			if (watcher == partner) { return true; }
			auto const * const memory = (
				registry.try_get<csim::CharacterComponentMemory>(watcher)
			);
			if (!memory) { return false; }
			std::optional<csim::MemoryPersona> const known = (
				memory->personas().believedPersona(partner)
			);
			if (!known) { return false; }
			u32 const familiar = csim::memory_persona_familiarity_percent(
				memory->personas().data(*known).familiarity
			);
			return familiar >= skImplRomanceWitnessFamiliar;
		}
	);
}

// returns everyone in the character's conversation, if it is in one
[[nodiscard]]
static
auto impl_romance_company(
	entt::registry const & registry,
	entt::entity const character
) -> srat::slice<entt::entity const>
{
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	bool const talking = (
		conversation && csim::conversation_valid(conversation->conversation)
	);
	if (!talking) { return {}; }
	return csim::conversation_participants(conversation->conversation);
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

// writes down what happened between the characters, if they are people
static
auto impl_romance_lore(
	entt::registry const & registry,
	csim::LoreKind const kind,
	std::array<entt::entity, csim::skLoreActorsMax> const & actors,
	csim::RomanceStage const stage,
	csim::CalendarTimestamp const now,
	bool const secret = false
) -> void
{
	std::array<csim::PersonId, csim::skLoreActorsMax> people {
		csim::skPersonIdSentinel,
		csim::skPersonIdSentinel,
		csim::skPersonIdSentinel,
	};
	for (usize index = 0u; index < actors.size(); ++index) {
		if (actors[index] == entt::null) { break; }
		people[index] = csim::character_person(registry, actors[index]);
		if (!csim::person_valid(people[index])) { return; }
	}
	csim::lore_record(
		csim::LoreRecordInfo {
			.kind = kind,
			.actors = people,
			.stage = stage,
			.timestamp = now,
			.secret = secret,
		}
	);
}

// writes down an affair for either of the two carrying on with the other
//   while committed to someone else, unless it was already
static
auto impl_romance_lore_affair(
	entt::registry const & registry,
	entt::entity const a,
	entt::entity const b,
	csim::RomanceStage const stage,
	csim::CalendarTimestamp const now
) -> void
{
	for (bool const first : { true, false }) {
		entt::entity const cheat = first ? a : b;
		entt::entity const lover = first ? b : a;
		csim::PersonId const self = csim::character_person(registry, cheat);
		csim::PersonId const them = csim::character_person(registry, lover);
		bool const people = (
			csim::person_valid(self) && csim::person_valid(them)
		);
		if (!people) { continue; }
		std::optional<csim::PersonId> const partner = csim::bond_partner(self);
		if (!partner || *partner == them) { continue; }
		bool const known = std::ranges::any_of(
			csim::lore_entries(),
			[&](csim::LoreEntry const & entry) {
				return (
					entry.kind == csim::LoreKind::Affair
					&& entry.actors[0] == self
					&& entry.actors[1] == them
					&& entry.actors[2] == *partner
				);
			}
		);
		if (known) { continue; }
		csim::lore_record(
			csim::LoreRecordInfo {
				.kind = csim::LoreKind::Affair,
				.actors = { self, them, *partner },
				.stage = stage,
				.timestamp = now,
				.secret = true,
			}
		);
	}
}

// lets anyone close enough to make out the line believe what it says of the
//   speaker and the one it was said to
static
auto impl_romance_overheard(
	entt::registry & registry,
	csim::SpeechAction const & action,
	entt::entity const a,
	entt::entity const b,
	csim::RomanceStage const stage,
	csim::CalendarTimestamp const now,
	u8 const confidence = skImplFlirtSeenConfidence
) -> void
{
	// -- nothing carries that wasn't said out loud
	if (action.range == 0u) { return; }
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
		if (other == a || other == b) { continue; }
		impl_romance_believe(registry, other, a, b, stage, confidence, now);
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
		impl_romance_lore(
			registry,
			csim::LoreKind::Flirted,
			{ flirter, target, entt::null },
			csim::RomanceStage::Flirting,
			now
		);
		impl_romance_lore_affair(
			registry,
			flirter,
			target,
			csim::RomanceStage::Flirting,
			now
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
		flirter,
		target,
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
	impl_romance_lore(
		registry,
		csim::LoreKind::Courted,
		{ proposer, accepter, entt::null },
		stage,
		now
	);
	impl_romance_lore_affair(registry, proposer, accepter, stage, now);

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
		impl_romance_overheard(
			registry,
			action,
			proposer,
			accepter,
			stage,
			now
		);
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
	impl_romance_lore(
		registry,
		csim::LoreKind::Refused,
		{ proposer, refuser, entt::null },
		stage,
		now
	);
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

// ends whatever the two have, the leaver walking out on whoever is left, who
//   is hurt and angry, the more so the less patient, and lets both and those
//   at home know
// returns false if there was nothing between them
static
auto impl_romance_end(
	entt::registry & registry,
	entt::entity const leaver,
	entt::entity const left,
	csim::CalendarTimestamp const now
) -> bool
{
	using Kind = csim::MemoryTieKind;
	csim::PersonId const a = csim::character_person(registry, leaver);
	csim::PersonId const b = csim::character_person(registry, left);
	if (!csim::person_valid(a) || !csim::person_valid(b)) { return false; }
	std::optional<csim::Bond> const bond = (
		csim::bond_find(a, b, csim::BondKind::Romance)
	);
	if (!bond || !csim::romance_stage_current(bond->stage)) { return false; }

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
	impl_romance_lore(
		registry,
		csim::LoreKind::BrokeUp,
		{ leaver, left, entt::null },
		bond->stage,
		now
	);

	// -- hurt and angry
	u8 const patience = (
		csim::character_personality_base(registry, left).patience
	);
	csim::MemoryAction const why = csim::MemoryAction::BreakUp;
	impl_romance_feel(
		registry,
		left,
		leaver,
		Kind::Liking,
		skImplBreakupLiking,
		now,
		why
	);
	impl_romance_feel(
		registry,
		left,
		leaver,
		Kind::Attraction,
		skImplBreakupAttraction,
		now,
		why
	);
	impl_romance_feel(
		registry,
		leaver,
		left,
		Kind::Attraction,
		skImplBreakupLeaverAttraction,
		now,
		why
	);
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(left)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory
		? memory->personas().believedPersona(leaver)
		: std::nullopt
	);
	if (persona) {
		memory->irritate(
			*persona,
			skImplBreakupIrritation + (100 - patience) / 4,
			why,
			now
		);
	}

	// -- which both know, and those at home come to
	csim::RomanceStage const ex = csim::RomanceStage::Ex;
	impl_romance_believe(registry, leaver, leaver, left, ex, 100u, now);
	impl_romance_believe(registry, left, leaver, left, ex, 100u, now);
	if (csim::romance_stage_committed(bond->stage)) {
		impl_romance_household_told(registry, leaver, left, ex, now);
	}
	return true;
}

// lets the two take in that it is over, and whoever would know of it
static
auto impl_romance_breakup(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	entt::entity const leaver = action.speaker;
	entt::entity const left = action.addressee;
	if (!impl_romance_end(registry, leaver, left, now)) { return; }
	csim::RomanceStage const ex = csim::RomanceStage::Ex;
	impl_romance_overheard(registry, action, leaver, left, ex, now);
}

// -----------------------------------------------------------------------------
// -- impl rumours and confrontations
// -----------------------------------------------------------------------------

// how likely passing on a romance is on a turn, at middling outspokenness,
//   how sure the teller has to be, and how long before telling it again
static constexpr f32 skImplGossipChance = 0.12f;
static constexpr u8 skImplGossipSure = 40u;
static constexpr csim::CalendarDuration skImplGossipAgain = (
	csim::CalendarDuration { csim::skCalendarTicksPerDay }
);

// how long a romance that isn't an affair stays news
static constexpr csim::CalendarDuration skImplGossipFresh = (
	csim::CalendarDuration { csim::skCalendarTicksPerDay * 2u }
);

// how sure someone has to be of its partner seeing someone else to have it
//   out with them, how likely it does on a turn, and how long before asking
//   again
static constexpr u8 skImplAccuseSure = 50u;
static constexpr f32 skImplAccuseChance = 0.5f;
static constexpr csim::CalendarDuration skImplAccuseAgain = (
	csim::CalendarDuration { csim::skCalendarTicksPerDay }
);

// satisfaction below which a cheat found out leaves, and the loyalty and
//   bluntness below which it lies instead of confessing
static constexpr i32 skImplCaughtLeaves = 20;
static constexpr u8 skImplCaughtLiesLoyalty = 50u;
static constexpr u8 skImplCaughtLiesBluntness = 60u;

// trust it takes to believe a denial, and the forgiveness it takes to stay
static constexpr i32 skImplDenialBelieved = 40;
static constexpr u8 skImplForgives = 40u;

// what finding out does to the one cheated on, about the cheat and whoever
//   it cheated with, when confessed and when admitted on the way out
static constexpr i32 skImplCheatedLiking = -25;
static constexpr i32 skImplCheatedRespect = -30;
static constexpr i32 skImplCheatedAttraction = -15;
static constexpr i32 skImplCheatedDistrust = 40;
static constexpr i32 skImplCheatedLeftLiking = -15;
static constexpr i32 skImplCheatedRival = -40;

// distrust a denial costs even when believed
static constexpr i32 skImplDenialDistrust = 10;

// how sure bystanders are of an affair they heard confessed
static constexpr u8 skImplConfessionHeard = 80u;

// returns the persona the believer knows the entity by, itself if it is them
[[nodiscard]]
static
auto impl_romance_persona_of(
	csim::CharacterComponentMemory const & memory,
	entt::entity const believer,
	entt::entity const who
) -> std::optional<csim::MemoryPersona>
{
	if (who == believer) { return csim::skMemoryPersonaSelf; }
	return memory.personas().believedPersona(who);
}

// returns who the one telling the report means by an actor, as the listener
//   takes it, if it can tell
[[nodiscard]]
static
auto impl_romance_report_entity(
	csim::CharacterComponentMemory const & memory,
	entt::entity const listener,
	csim::MemoryReportActor const & actor
) -> entt::entity
{
	if (actor.kind != csim::MemoryReportActorKind::Named) { return entt::null; }
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().named(actor.name)
	);
	if (!persona) { return entt::null; }
	if (*persona == csim::skMemoryPersonaSelf) { return listener; }
	return memory.personas().data(*persona).believed;
}

// returns whoever the believer believes is committed to the person, other
//   than the one given, if anyone
[[nodiscard]]
static
auto impl_romance_believed_partner(
	csim::MemoryBondTable const & bonds,
	csim::MemoryPersona const person,
	csim::MemoryPersona const besides
) -> std::optional<csim::MemoryPersona>
{
	for (csim::MemoryBondBelief const & belief : bonds.beliefsOf(person)) {
		if (belief.kind != csim::BondKind::Romance) { continue; }
		if (!csim::romance_stage_committed(belief.stage)) { continue; }
		csim::MemoryPersona const other = (
			belief.a == person ? belief.b : belief.a
		);
		if (other == besides) { continue; }
		return other;
	}
	return std::nullopt;
}

// returns the report the believer would make of the two seeing each other
[[nodiscard]]
static
auto impl_romance_report(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const a,
	csim::MemoryPersona const b,
	u8 const confidence,
	csim::CalendarTimestamp const now
) -> csim::MemoryReport
{
	csim::MemoryClaim const claim {
		.action = csim::MemoryAction::Flirt,
		.actorCount = 2u,
		.actors = { a, b, csim::skMemoryPersonaSentinel },
		.site = std::nullopt,
		.timestamp = now,
	};
	return csim::memory_report_create(
		csim::MemoryReportCreateInfo {
			.claim = claim,
			.personas = memory.personas(),
			.confidence = confidence,
			.event = {},
		}
	);
}

// lets a listener take in who the teller says is seeing whom, believed as
//   much as the teller is trusted
static
auto impl_romance_gossip_heard(
	entt::registry & registry,
	csim::SpeechAction const & action,
	entt::entity const listener,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(listener)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const teller = (
		memory->personas().believedPersona(action.speaker)
	);
	if (!teller) { return; }
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(listener)
	);
	csim::MemoryClaim const claim = memory->understand(
		action.content.report,
		*teller,
		name ? std::optional { name->value } : std::nullopt,
		now
	);
	csim::MemoryPersona const a = claim.actors[0];
	csim::MemoryPersona const b = claim.actors[1];
	bool const clear = (
		a != csim::skMemoryPersonaSentinel
		&& b != csim::skMemoryPersonaSentinel
		&& a != b
	);
	if (!clear) { return; }

	// -- about itself, which it knows better
	if (a == csim::skMemoryPersonaSelf || b == csim::skMemoryPersonaSelf) {
		return;
	}

	// -- as much as the teller is trusted, never over what it saw itself
	i32 const trust = std::clamp(
		50 + memory->liking(*teller) / 2 - memory->distrust(*teller) / 2,
		10,
		90
	);
	auto const confidence = static_cast<u8>(
		action.content.report.confidence * trust / 100
	);
	std::optional<csim::MemoryBondBelief> const before = (
		memory->bonds().find(a, b, csim::BondKind::Romance)
	);
	if (before && before->confidence >= confidence) { return; }

	// -- about whoever it is with, which it won't forget
	std::optional<csim::MemoryPersona> const partner = (
		impl_romance_believed_partner(
			memory->bonds(),
			csim::skMemoryPersonaSelf,
			csim::skMemoryPersonaSentinel
		)
	);
	bool const ours = partner && (*partner == a || *partner == b);
	if (ours) {
		csim::MemoryPersona const other = *partner == a ? b : a;
		impl_romance_lore(
			registry,
			csim::LoreKind::Suspected,
			{
				listener,
				memory->personas().data(*partner).believed,
				memory->personas().data(other).believed,
			},
			action.content.romance,
			now
		);
	}
	memory->bondsMut().believe(
		csim::MemoryBondBelief {
			.a = a,
			.b = b,
			.kind = csim::BondKind::Romance,
			.stage = action.content.romance,
			.source = *teller,
			.confidence = confidence,
			.timestamp = now,
		}
	);
}

// lets everyone in the conversation take in the gossip, and the teller
//   remember telling it
static
auto impl_romance_gossip_settle(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const own = (
		registry.try_get<csim::CharacterComponentMemory>(action.speaker)
	);
	if (own) { own->recordTold(action.content.report, now); }

	// -- the conversation, or whoever it was said to outside of one
	std::vector<entt::entity> listeners {};
	if (csim::conversation_valid(action.conversation)) {
		srat::slice<entt::entity const> const there = (
			csim::conversation_participants(action.conversation)
		);
		listeners.assign(there.begin(), there.end());
	} else if (registry.valid(action.addressee)) {
		listeners.emplace_back(action.addressee);
	}
	for (entt::entity const listener : listeners) {
		if (listener == action.speaker) { continue; }
		impl_romance_gossip_heard(registry, action, listener, now);
	}
}

// lets whoever was cheated on take in the affair, thinking far less of the
//   cheat and badly of whoever it was with
static
auto impl_romance_cheated(
	entt::registry & registry,
	entt::entity const cheated,
	entt::entity const cheat,
	entt::entity const lover,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::MemoryTieKind;
	csim::MemoryAction const why = csim::MemoryAction::Cheating;
	impl_romance_feel(
		registry,
		cheated,
		cheat,
		Kind::Liking,
		skImplCheatedLiking,
		now,
		why
	);
	impl_romance_feel(
		registry,
		cheated,
		cheat,
		Kind::Respect,
		skImplCheatedRespect,
		now,
		why
	);
	impl_romance_feel(
		registry,
		cheated,
		cheat,
		Kind::Attraction,
		skImplCheatedAttraction,
		now,
		why
	);
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(cheated)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory ? memory->personas().believedPersona(cheat) : std::nullopt
	);
	if (persona) {
		memory->distrustChange(*persona, skImplCheatedDistrust, now);
	}
	if (lover == entt::null) { return; }
	impl_romance_feel(
		registry,
		cheated,
		lover,
		Kind::Liking,
		skImplCheatedRival,
		now,
		why
	);
}

// lets the accuser take in the answer, believing a denial or leaving,
//   forgiving a confession or leaving, and being left by whoever admits it
static
auto impl_romance_answered(
	entt::registry & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const now
) -> void
{
	using Kind = csim::CommunicationKind;
	entt::entity const accused = action.speaker;
	entt::entity const accuser = action.addressee;
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(accuser)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const toAccused = (
		memory->personas().believedPersona(accused)
	);
	if (!toAccused) { return; }
	entt::entity const lover = impl_romance_report_entity(
		*memory,
		accuser,
		action.content.report.actors[1]
	);
	std::optional<csim::MemoryPersona> const toLover = (
		lover == entt::null
		? std::nullopt
		: impl_romance_persona_of(*memory, accuser, lover)
	);

	// -- written down as it went
	csim::LoreKind const said = (
		action.content.kind == Kind::Admit
		? csim::LoreKind::Admitted
		: action.content.kind == Kind::Confess
		? csim::LoreKind::Confessed
		: action.content.question.lie
		? csim::LoreKind::Lied
		: csim::LoreKind::Denied
	);
	if (lover != entt::null) {
		impl_romance_lore(
			registry,
			csim::LoreKind::Accused,
			{ accuser, accused, lover },
			action.content.romance,
			now
		);
		impl_romance_lore(
			registry,
			said,
			{ accuser, accused, lover },
			action.content.romance,
			now,
			said == csim::LoreKind::Lied
		);
	}

	// -- denied, and believed if the accused is trusted enough
	if (action.content.kind == Kind::Deny) {
		std::optional<csim::MemoryBondBelief> const suspicion = (
			toLover
			? memory->bonds().find(
				*toAccused,
				*toLover,
				csim::BondKind::Romance
			)
			: std::nullopt
		);
		i32 const sure = suspicion ? suspicion->confidence : 50;
		csim::MemoryTieTable const & ties = memory->ties();
		i32 const trust = (
			50
			+ ties.strength(
				csim::skMemoryPersonaSelf,
				*toAccused,
				csim::MemoryTieKind::Respect
			) / 2
			+ memory->liking(*toAccused) / 4
			- memory->distrust(*toAccused)
			- (sure - 50) / 2
		);
		if (trust >= skImplDenialBelieved) {
			if (toLover) {
				memory->bondsMut().disbelieve(
					*toAccused,
					*toLover,
					csim::BondKind::Romance
				);
			}
			memory->distrustChange(*toAccused, skImplDenialDistrust, now);
			return;
		}
		impl_romance_cheated(registry, accuser, accused, lover, now);
		impl_romance_end(registry, accuser, accused, now);
		return;
	}

	// -- not denied, so certain of the affair now, as is anyone who heard
	if (toLover) {
		memory->bondsMut().believe(
			csim::MemoryBondBelief {
				.a = *toAccused,
				.b = *toLover,
				.kind = csim::BondKind::Romance,
				.stage = action.content.romance,
				.source = *toAccused,
				.confidence = 100u,
				.timestamp = now,
			}
		);
	}
	impl_romance_cheated(registry, accuser, accused, lover, now);
	if (lover != entt::null) {
		impl_romance_overheard(
			registry,
			action,
			accused,
			lover,
			action.content.romance,
			now,
			skImplConfessionHeard
		);
	}

	// -- admitted on the way out
	if (action.content.kind == Kind::Admit) {
		impl_romance_end(registry, accused, accuser, now);
		return;
	}

	// -- confessed, and forgiven if there is still enough to stay for and the
	//   accuser forgives readily, on condition the affair ends
	csim::CharacterPersonality const own = (
		csim::character_personality_base(registry, accuser)
	);
	i32 const tolerated = static_cast<i32>(own.loyalty) / skImplBreakupLoyalty;
	i32 const least = skImplBreakupLeast - tolerated;
	bool const forgives = (
		own.forgiveness >= skImplForgives
		&& csim::character_romance_satisfaction(registry, accuser, accused)
			>= least
	);
	if (!forgives) {
		impl_romance_end(registry, accuser, accused, now);
		return;
	}
	impl_romance_lore(
		registry,
		csim::LoreKind::Forgave,
		{ accuser, accused, entt::null },
		action.content.romance,
		now
	);
	if (lover != entt::null) {
		impl_romance_end(registry, accused, lover, now);
	}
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

auto csim::CharacterComponentRomance::accusation(
	entt::entity const other
) const -> CharacterAccusation const *
{
	auto const it = (
		std::ranges::find(accusations, other, &CharacterAccusation::who)
	);
	return it == accusations.end() ? nullptr : &*it;
}

auto csim::CharacterComponentRomance::accusationRecord(
	CharacterAccusation const & accusation
) -> void
{
	auto const it = std::ranges::find(
		accusations,
		accusation.who,
		&CharacterAccusation::who
	);
	if (it == accusations.end()) {
		accusations.emplace_back(accusation);
		return;
	}
	*it = accusation;
}

auto csim::character_romance_gossip_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<CommunicationContent>
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(speaker)
	);
	if (!memory || pickInfo.participants.size() < 2u) { return std::nullopt; }

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("romance-gossip"),
		}
	);
	f32 const outspoken = (
		static_cast<f32>(character_personality(registry, speaker).outspokenness)
		/ 50.0f
	);
	if (!stream.nextChance(skImplGossipChance * outspoken)) {
		return std::nullopt;
	}

	// -- the juiciest it is sure enough of, about nobody there, an affair
	//   above all
	std::optional<CommunicationContent> best {};
	i32 bestJuice = 0;
	for (MemoryBondBelief const & belief : memory->bonds().beliefs()) {
		if (belief.kind != BondKind::Romance) { continue; }
		if (!romance_stage_current(belief.stage)) { continue; }
		if (belief.confidence < skImplGossipSure) { continue; }
		bool const self = (
			belief.a == skMemoryPersonaSelf || belief.b == skMemoryPersonaSelf
		);
		if (self) { continue; }
		bool const there = std::ranges::any_of(
			pickInfo.participants,
			[&](entt::entity const who) {
				std::optional<MemoryPersona> const known = (
					memory->personas().believedPersona(who)
				);
				return known && (*known == belief.a || *known == belief.b);
			}
		);
		if (there) { continue; }
		MemoryBondTable const & believed = memory->bonds();
		bool const affair = (
			impl_romance_believed_partner(believed, belief.a, belief.b)
			|| impl_romance_believed_partner(believed, belief.b, belief.a)
		);
		// -- anything else only while it is news, and nothing known since
		//   before the world began
		bool const fresh = (
			belief.timestamp.tick > 0u
			&& pickInfo.timestamp < belief.timestamp + skImplGossipFresh
		);
		i32 const juice = affair ? 3 : fresh ? 1 : 0;
		if (juice <= bestJuice) { continue; }
		MemoryReport const report = impl_romance_report(
			*memory,
			belief.a,
			belief.b,
			belief.confidence,
			pickInfo.timestamp
		);
		if (memory->toldWithin(report, skImplGossipAgain, pickInfo.timestamp)) {
			continue;
		}
		best = CommunicationContent {
			.kind = CommunicationKind::RomanceGossip,
			.plan = {},
			.report = report,
			.romance = belief.stage,
		};
		bestJuice = juice;
	}
	return best;
}

auto csim::character_accuse_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<ConversationQuestion>
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(speaker)
	);
	auto const * const romance = (
		registry.try_get<CharacterComponentRomance>(speaker)
	);
	if (!memory || !romance) { return std::nullopt; }

	// -- whoever it believes it is with, there now
	std::optional<MemoryPersona> const partner = (
		impl_romance_believed_partner(
			memory->bonds(),
			skMemoryPersonaSelf,
			skMemoryPersonaSentinel
		)
	);
	if (!partner) { return std::nullopt; }
	entt::entity const accused = memory->personas().data(*partner).believed;
	if (!std::ranges::contains(pickInfo.participants, accused)) {
		return std::nullopt;
	}
	CharacterAccusation const * const last = romance->accusation(accused);
	if (last && pickInfo.timestamp < last->at + skImplAccuseAgain) {
		return std::nullopt;
	}

	// -- and seeing someone else, as far as it is sure
	std::optional<MemoryBondBelief> worst {};
	std::vector<MemoryBondBelief> const about = (
		memory->bonds().beliefsOf(*partner)
	);
	for (MemoryBondBelief const & belief : about) {
		if (belief.kind != BondKind::Romance) { continue; }
		if (!romance_stage_current(belief.stage)) { continue; }
		if (belief.confidence < skImplAccuseSure) { continue; }
		MemoryPersona const other = (
			belief.a == *partner ? belief.b : belief.a
		);
		if (other == skMemoryPersonaSelf) { continue; }
		if (worst && worst->confidence >= belief.confidence) { continue; }
		worst = belief;
	}
	if (!worst) { return std::nullopt; }

	// -- has it out with them
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("accuse"),
		}
	);
	if (!stream.nextChance(skImplAccuseChance)) { return std::nullopt; }
	MemoryPersona const lover = worst->a == *partner ? worst->b : worst->a;
	return ConversationQuestion {
		.asker = speaker,
		.asked = accused,
		.content = {
			.kind = CommunicationKind::Accuse,
			.plan = {},
			.report = impl_romance_report(
				*memory,
				*partner,
				lover,
				worst->confidence,
				pickInfo.timestamp
			),
			.romance = worst->stage,
		},
	};
}

auto csim::character_accuse_answer(
	entt::registry const & registry,
	entt::entity const accused,
	entt::entity const accuser,
	CommunicationContent const & accusation
) -> CommunicationContent
{
	// -- innocent of it, as far as anyone can tell
	CommunicationContent content = accusation;
	content.kind = CommunicationKind::Deny;
	content.question.lie = false;
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(accused)
	);
	if (!memory) { return content; }
	entt::entity const lover = impl_romance_report_entity(
		*memory,
		accused,
		accusation.report.actors[1]
	);
	if (lover == entt::null) { return content; }
	std::optional<Bond> const affair = (
		impl_romance_between(registry, accused, lover)
	);
	if (!affair) { return content; }

	// -- or caught, and leaving for them if there is little left to stay
	//   for or the affair is the real thing
	i32 const satisfaction = (
		character_romance_satisfaction(registry, accused, accuser)
	);
	std::optional<RomanceStage> const wanted = (
		character_romance_desire(registry, accused, lover)
	);
	bool const leaves = (
		satisfaction < skImplCaughtLeaves
		|| (wanted && romance_stage_rank(*wanted) >= 2)
	);
	content.romance = affair->stage;
	if (leaves) {
		content.kind = CommunicationKind::Admit;
		return content;
	}

	// -- lying about it if it can, confessing otherwise
	CharacterPersonality const own = (
		character_personality_base(registry, accused)
	);
	bool const lies = (
		own.loyalty < skImplCaughtLiesLoyalty
		&& own.bluntness < skImplCaughtLiesBluntness
	);
	content.kind = lies ? CommunicationKind::Deny : CommunicationKind::Confess;
	content.question.lie = lies;
	return content;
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
	srat::slice<entt::entity const> const participants = (
		pickInfo.participants
	);
	std::optional<CharacterProposalPick> best {};
	i32 bestGap = 0;
	u64 const today = calendar_day_index(pickInfo.timestamp);
	for (entt::entity const other : pickInfo.participants) {
		if (other == speaker) { continue; }
		if (watched && other != partner) { continue; }
		bool const unseen = (
			impl_romance_unseen(registry, speaker, other, participants)
			&& impl_romance_unseen(registry, other, speaker, participants)
		);
		if (!unseen) { continue; }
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
	// -- never where it would be told on
	bool const unseen = impl_romance_unseen(
		registry,
		character,
		proposer,
		impl_romance_company(registry, character)
	);
	if (!unseen) { return CommunicationKind::ProposalNo; }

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
	srat::slice<entt::entity const> const participants = (
		pickInfo.participants
	);
	entt::entity best = entt::null;
	i32 bestMargin = -1;
	for (entt::entity const other : pickInfo.participants) {
		if (!character_romance_possible(registry, speaker, other)) { continue; }
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		if (!persona) { continue; }

		// -- not where it would be told on, for either of them
		bool const unseen = (
			impl_romance_unseen(registry, speaker, other, participants)
			&& impl_romance_unseen(registry, other, speaker, participants)
		);
		if (!unseen) { continue; }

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

	// -- never where it would be told on
	bool const unseen = impl_romance_unseen(
		registry,
		character,
		flirter,
		impl_romance_company(registry, character)
	);
	if (!unseen) { return CommunicationKind::Spurn; }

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
		lore_record(
			LoreRecordInfo {
				.kind = LoreKind::Faded,
				.actors = { bond.a, bond.b, skPersonIdSentinel },
				.stage = RomanceStage::Flirting,
				.timestamp = now,
			}
		);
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

auto csim::character_romance_said(
	entt::registry & registry,
	SpeechAction const & action,
	CalendarTimestamp const now
) -> void
{
	// -- said to everyone
	if (!registry.valid(action.speaker)) { return; }
	if (action.content.kind == CommunicationKind::RomanceGossip) {
		impl_romance_gossip_settle(registry, action, now);
		return;
	}

	// -- or to someone
	if (!registry.valid(action.addressee)) { return; }
	bool const proposing = (
		action.content.kind == CommunicationKind::Propose
		|| action.content.kind == CommunicationKind::ProposalYes
		|| action.content.kind == CommunicationKind::ProposalNo
	);
	if (proposing) {
		impl_romance_proposal_settle(registry, action, now);
		return;
	}
	if (action.content.kind == CommunicationKind::BreakUp) {
		impl_romance_breakup(registry, action, now);
		return;
	}
	if (action.content.kind == CommunicationKind::Accuse) {
		auto * const romance = (
			registry.try_get<CharacterComponentRomance>(action.speaker)
		);
		if (romance) {
			romance->accusationRecord(
				CharacterAccusation { .who = action.addressee, .at = now }
			);
		}
		return;
	}
	bool const answered = (
		action.content.kind == CommunicationKind::Deny
		|| action.content.kind == CommunicationKind::Admit
		|| action.content.kind == CommunicationKind::Confess
	);
	if (answered) {
		impl_romance_answered(registry, action, now);
		return;
	}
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
		return;
	}
	if (action.content.kind == CommunicationKind::Spurn) {
		impl_romance_spurned(registry, action, now);
		return;
	}
	if (action.content.kind != CommunicationKind::FlirtBack) { return; }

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

auto csim::characters_romance_settle(
	CharactersRomanceInfo const & romanceInfo
) -> void
{
	if (romanceInfo.timestamp.tick == 0u) { return; }
	CalendarTimestamp const previous = (
		romanceInfo.timestamp - CalendarDuration { 1u }
	);

	// -- last tick's flirting, proposing and the rest, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		character_romance_said(
			romanceInfo.registry,
			action,
			romanceInfo.timestamp
		);
	}
}

auto csim::CharacterComponentRomance::forget() -> void
{
	flirts.clear();
	proposals.clear();
	accusations.clear();
}

auto csim::characters_romance_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 10> const sections {{
		schedule_section_read<CharacterComponentName>(),
		schedule_section_read<Conversation>(),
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
