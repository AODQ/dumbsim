#include <sim/character-argument.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-name.hpp>
#include <sim/character.hpp>
#include <sim/conversation-space.hpp>
#include <sim/conversation.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// range of lines an argument lasts
static constexpr u32 skImplArgumentLinesMin = 6u;
static constexpr u32 skImplArgumentLinesMax = 12u;

// time the pair has to get face to face
static constexpr csim::CalendarDuration skImplArgumentPlaceTime { 30u };

// how long after disagreeing an argument is about that
static constexpr csim::CalendarDuration skImplArgumentTopicTime { 240u };

// makes sure the character knows who it argues with
static
auto impl_argument_recognise(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const other,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- fetch what there is to recognise them by
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	auto const * const appearance = (
		registry.try_get<csim::CharacterComponentAppearance>(other)
	);
	if (!memory || !appearance) { return; }

	// -- recognise them
	memory->observe(
		csim::MemoryPersonaObservation {
			.entity = other,
			.appearance = appearance->value,
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = std::nullopt,
		},
		timestamp
	);
}

// irritation anyone puts up with, and what patience and politeness add
static constexpr i32 skImplArgumentIrritationMin = 25;

// share of the irritation left once it is let out, out of 100
static constexpr i32 skImplArgumentIrritationLeft = 35;

// how much being argued with irritates
static constexpr i32 skImplArgumentIrritates = 15;

// returns true if the character has had enough of the other
static
auto impl_argument_fed_up(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (!memory) { return false; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(other)
	);
	if (!persona) { return false; }

	// -- what it puts up with, more so from people it hardly knows
	csim::CharacterPersonality const personality = (
		csim::character_personality(registry, character)
	);
	i32 const familiar = static_cast<i32>(
		csim::memory_persona_familiarity_percent(
			memory->personas().data(*persona).familiarity
		)
	);
	i32 const polite = (100 - familiar) * (100 - personality.bluntness) / 400;
	i32 const limit = (
		skImplArgumentIrritationMin + personality.patience / 2 + polite
	);
	return memory->irritation(*persona) >= limit;
}

// lets out the irritation of whoever started it, and irritates the other
static
auto impl_argument_vent(
	entt::registry & registry,
	entt::entity const instigator,
	entt::entity const target,
	csim::CalendarTimestamp const timestamp
) -> void
{
	auto const irritate = [&](
		entt::entity const character,
		entt::entity const other,
		bool const vents
	) {
		auto * const memory = (
			registry.try_get<csim::CharacterComponentMemory>(character)
		);
		if (!memory) { return; }
		std::optional<csim::MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		if (!persona) { return; }
		i32 const before = memory->irritation(*persona);
		i32 const gone = before * (100 - skImplArgumentIrritationLeft) / 100;
		memory->irritate(
			*persona,
			vents ? -gone : skImplArgumentIrritates,
			csim::MemoryAction::Argument,
			timestamp
		);
	};
	irritate(instigator, target, true);
	irritate(target, instigator, false);
}

// -----------------------------------------------------------------------------
// -- character argument
// -----------------------------------------------------------------------------

auto csim::character_argument_start(
	CharacterArgumentStartInfo const & startInfo
) -> void
{
	entt::registry & registry = startInfo.registry;
	entt::entity const instigator = startInfo.instigator;
	entt::entity const target = startInfo.target;
	Conversation const conversation = (
		registry.get<CharacterComponentConversation>(instigator).conversation
	);
	SRAT_ASSERT(instigator != target);
	SRAT_ASSERT(
		registry.get<CharacterComponentConversation>(target).conversation.id
		== conversation.id
	);

	// -- everyone else leaves
	// copied, as exiting changes the participants
	srat::slice<entt::entity const> const participantSlice = (
		conversation_participants(conversation)
	);
	std::vector<entt::entity> const participants(
		participantSlice.begin(),
		participantSlice.end()
	);
	for (entt::entity const character : participants) {
		if (character == instigator || character == target) { continue; }
		character_conversation_exit(registry, character);
	}

	// -- face to face, between where they stand
	ZonePosition const from = (
		registry.get<CharacterComponentPosition>(instigator).value
	);
	ZonePosition const to = (
		registry.get<CharacterComponentPosition>(target).value
	);
	ConversationFootprint const space = conversation_footprint(conversation);
	conversation_kind_set(conversation, ConversationKind::Argument);
	bool const together = from.zone.id == to.zone.id;
	std::optional<ConversationFootprint> const faceToFace = (
		conversation_space_pair_find(
			ConversationSpacePairFindInfo {
				.zone = space.zone,
				.centerDoubled = (
					together && from.zone.id == space.zone.id
					? from.position + to.position
					: conversation_center_doubled(conversation)
				),
				.ignore = conversation,
			}
		)
	);
	if (faceToFace) { conversation_footprint_set(conversation, *faceToFace); }

	// -- what it is about, if they just disagreed
	entt::entity topicPerson = entt::null;
	MemorySubject topic {};
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(instigator)
	);
	std::optional<MemoryPersona> const targetPersona = (
		memory ? memory->personas().believedPersona(target) : std::nullopt
	);
	std::optional<MemoryDisagreement> const disagreement = (
		memory ? memory->disagreement() : std::nullopt
	);
	bool const disagreed = (
		disagreement
		&& targetPersona
		&& disagreement->with == *targetPersona
		&& (
			startInfo.timestamp
			< disagreement->timestamp + skImplArgumentTopicTime
		)
	);
	if (disagreed) {
		MemorySubject const about = disagreement->about;
		if (about.kind != MemorySubjectKind::Person) { topic = about; }
		if (memory->personas().valid(about.persona)) {
			topicPerson = memory->personas().data(about.persona).believed;
		}
	}

	// -- something to remember
	conversation_event_set(
		conversation,
		memory_event_create(
			MemoryEventCreateInfo {
				.action = MemoryAction::Argument,
				.actorCount = 2u,
				.actors = { instigator, target, entt::null },
				.place = {
					.zone = space.zone,
					.position = conversation_footprint(conversation).bounds.min,
				},
				.timestamp = startInfo.timestamp,
				.topicPerson = topicPerson,
				.topic = topic,
			}
		)
	);

	// -- how long it lasts
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = startInfo.worldSeed,
			.time = startInfo.timestamp.tick,
			.entity = entt::to_integral(instigator),
			.tag = hash_tag("argument-length"),
		}
	);
	u32 const lines = (
		stream.nextU32Range(
			skImplArgumentLinesMin,
			skImplArgumentLinesMax + 1u
		)
	);
	for (entt::entity const character : { instigator, target }) {
		auto & component = (
			registry.get<CharacterComponentConversation>(character)
		);
		component.turnBudget = lines;
		component.placeDeadline = (
			startInfo.timestamp + skImplArgumentPlaceTime
		);
		component.yieldUntil = {};
	}
	conversation_turn_restart(conversation, instigator, startInfo.timestamp);

	// -- and someone to hold it against
	impl_argument_recognise(
		registry,
		instigator,
		target,
		startInfo.timestamp
	);
	impl_argument_recognise(
		registry,
		target,
		instigator,
		startInfo.timestamp
	);
	impl_argument_vent(registry, instigator, target, startInfo.timestamp);
}

// makes the apology something to remember for everyone there
static
auto impl_argument_make_up(
	entt::registry const & registry,
	csim::SpeechAction const & action,
	csim::CalendarTimestamp const timestamp
) -> void
{
	csim::conversation_event_set(
		action.conversation,
		csim::memory_event_create(
			csim::MemoryEventCreateInfo {
				.action = csim::MemoryAction::Reconciliation,
				.actorCount = 2u,
				.actors = { action.speaker, action.addressee, entt::null },
				.place = (
					registry.get<csim::CharacterComponentPosition>(
						action.speaker
					).value
				),
				.timestamp = timestamp,
			}
		)
	);
}

auto csim::characters_argument_break_out(
	CharactersArgumentInfo const & argumentInfo
) -> void
{
	if (argumentInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = argumentInfo.registry;
	CalendarTimestamp const previous = (
		argumentInfo.timestamp - CalendarDuration { 1u }
	);

	// -- last tick's lines, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		// -- check if still talking
		if (!registry.valid(action.speaker)) { continue; }
		if (!conversation_valid(action.conversation)) { continue; }
		if (conversation_kind(action.conversation) != ConversationKind::Talk) {
			continue;
		}
		srat::slice<entt::entity const> const participants = (
			conversation_participants(action.conversation)
		);
		if (!std::ranges::contains(participants, action.speaker)) { continue; }

		// -- making up
		bool const apology = (
			action.content.kind == CommunicationKind::Apologize
			&& std::ranges::contains(participants, action.addressee)
		);
		if (apology) {
			impl_argument_make_up(registry, action, argumentInfo.timestamp);
			continue;
		}

		// -- or too much for someone listening
		auto const fedUp = (
			std::ranges::find_if(
				participants,
				[&](entt::entity const listener) {
					return (
						listener != action.speaker
						&& impl_argument_fed_up(registry, listener, action.speaker)
					);
				}
			)
		);
		if (fedUp == participants.end()) { continue; }
		character_argument_start(
			CharacterArgumentStartInfo {
				.registry = registry,
				.instigator = *fedUp,
				.target = action.speaker,
				.timestamp = argumentInfo.timestamp,
				.worldSeed = argumentInfo.worldSeed,
			}
		);
	}
}

auto csim::characters_argument_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 9> const sections {{
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_write<MemoryEvent>(),
		schedule_section_read<Tile>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentMemory>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-argument-break-out",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_argument_break_out(
					CharactersArgumentInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
