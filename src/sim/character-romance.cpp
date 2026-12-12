#include <sim/character-romance.hpp>

#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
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
static constexpr i32 skImplFlirtReturnedAttraction = 8;
static constexpr i32 skImplFlirtReturnedLiking = 3;
static constexpr i32 skImplFlirtBackAttraction = 5;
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
	auto const view = registry.view<
		csim::CharacterComponentMemory const,
		csim::CharacterComponentPosition const
	>();
	for (auto const [other, memory, position] : view.each()) {
		if (other == flirter || other == target) { continue; }
		i32v2 const offset = action.position.position - position.value.position;
		i32 const distance = std::max(std::abs(offset.x), std::abs(offset.y));
		if (distance > skImplFlirtSeenRange) { continue; }
		if (!csim::speech_audible(action, position.value)) { continue; }
		impl_romance_believe(
			registry,
			other,
			flirter,
			target,
			csim::RomanceStage::Flirting,
			skImplFlirtSeenConfidence,
			now
		);
	}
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

auto csim::characters_flirts_settle(
	CharactersRomanceInfo const & romanceInfo
) -> void
{
	if (romanceInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = romanceInfo.registry;
	CalendarTimestamp const previous = (
		romanceInfo.timestamp - CalendarDuration { 1u }
	);
	CalendarTimestamp const now = romanceInfo.timestamp;

	// -- last tick's flirting, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		bool const flirting = (
			action.content.kind == CommunicationKind::Flirt
			|| action.content.kind == CommunicationKind::FlirtBack
			|| action.content.kind == CommunicationKind::Spurn
		);
		if (!flirting) { continue; }
		bool const valid = (
			registry.valid(action.speaker) && registry.valid(action.addressee)
		);
		if (!valid) { continue; }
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
	srat::array<ScheduleSection, 6> const sections {{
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
			.name = "character-flirts-settle",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_flirts_settle(
					CharactersRomanceInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}
