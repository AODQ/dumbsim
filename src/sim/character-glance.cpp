#include <sim/character-glance.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-argument.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-transit.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>
#include <optional>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between noticing, the chance of it up close, and the part of it left
//   for those behind one's back
static constexpr u64 skImplGlanceInterval = 4u;
static constexpr f32 skImplGlanceChance = 0.05f;
static constexpr f32 skImplGlanceBehind = 0.25f;

// tiles within which anyone notices
static constexpr i32 skImplGlanceRange = 8;

// how long a look back is, how long whoever was caught looks away, and time
//   until it could happen between the two again
static constexpr csim::CalendarDuration skImplGlanceLength { 6u };
static constexpr csim::CalendarDuration skImplGlanceAshamed = (
	csim::calendar_minutes(10u)
);
static constexpr csim::CalendarDuration skImplGlanceApart = (
	csim::calendar_days(1u)
);

// ticks of suspicion being caught following someone is worth
static constexpr u32 skImplGlanceSuspicion = 20u;

// chance of someone tailing another losing its nerve
static constexpr f32 skImplGlanceNerves = 0.5f;

// chance of trying to talk, and of each taking to the other
static constexpr f32 skImplGlanceTalks = 0.4f;
static constexpr f32 skImplGlanceSpark = 0.7f;

// liking from which people would rather argue
static constexpr i32 skImplGlanceDisliked = -15;

// how far "stop looking at me" carries
static constexpr u32 skImplGlanceConfrontRange = 8u;

static
auto impl_glance_persona(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> std::optional<csim::MemoryPersona>
{
	return (
		registry.get<csim::CharacterComponentMemory>(character)
		.personas().believedPersona(other)
	);
}

static
auto impl_glance_offset(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> std::optional<i32v2>
{
	auto const & a = registry.get<csim::CharacterComponentPosition>(from).value;
	auto const & b = registry.get<csim::CharacterComponentPosition>(to).value;
	if (a.zone.id != b.zone.id) { return std::nullopt; }
	return b.position - a.position;
}

static
auto impl_glance_say(
	csim::CharacterGlanceInfo const & glanceInfo,
	entt::entity const speaker,
	entt::entity const addressee,
	csim::CommunicationKind const kind,
	u32 const range
) -> void
{
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = kind, .plan = {} },
				.speaker = speaker,
				.addressee = addressee,
				.conversation = {},
				.position = (
					glanceInfo.registry.get<csim::CharacterComponentPosition>(
						speaker
					).value
				),
				.range = range,
				.timestamp = glanceInfo.timestamp,
				.duration = { 4u },
			},
			.worker = csim::executor_worker_index(glanceInfo.executor),
		}
	);
}

// -----------------------------------------------------------------------------
// -- character glance
// -----------------------------------------------------------------------------

auto csim::character_spark(
	entt::entity const a,
	entt::entity const b
) -> bool
{
	u64 const idA = entt::to_integral(a);
	u64 const idB = entt::to_integral(b);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = std::min(idA, idB),
			.entity = std::max(idA, idB),
			.tag = hash_tag("glance-spark"),
		}
	);
	// -- either can turn it down
	bool const first = stream.nextChance(skImplGlanceSpark);
	bool const second = stream.nextChance(skImplGlanceSpark);
	return first && second;
}

// tells the watcher off
static
auto impl_glance_confront(
	csim::CharacterGlanceInfo const & glanceInfo,
	entt::entity const character,
	entt::entity const watcher
) -> void
{
	entt::registry & registry = glanceInfo.registry;
	impl_glance_say(
		glanceInfo,
		character,
		watcher,
		csim::CommunicationKind::Confront,
		skImplGlanceConfrontRange
	);
	bool const free = (
		csim::character_conversation_free(registry, character)
		&& csim::character_conversation_free(registry, watcher)
	);
	if (!free) { return; }
	bool const starts = csim::character_conversation_pair_start(
		csim::CharactersConversationInfo {
			.registry = registry,
			.executor = glanceInfo.executor,
			.timestamp = glanceInfo.timestamp,
			.worldSeed = glanceInfo.worldSeed,
		},
		character,
		watcher,
		glanceInfo.timestamp + csim::CalendarDuration { 4u }
	);
	if (!starts) { return; }
	csim::character_argument_start(
		csim::CharacterArgumentStartInfo {
			.registry = registry,
			.instigator = character,
			.target = watcher,
			.timestamp = glanceInfo.timestamp,
			.worldSeed = glanceInfo.worldSeed,
		}
	);
}

// lets two people who locked eyes get to know each other, or not
static
auto impl_glance_meet(
	csim::CharacterGlanceInfo const & glanceInfo,
	entt::entity const character,
	entt::entity const watcher,
	csim::SampleStream & stream
) -> void
{
	entt::registry & registry = glanceInfo.registry;
	csim::CalendarTimestamp const now = glanceInfo.timestamp;
	if (!stream.nextChance(skImplGlanceTalks)) { return; }
	std::optional<csim::MemoryPersona> const theirs = (
		impl_glance_persona(registry, character, watcher)
	);
	std::optional<csim::MemoryPersona> const own = (
		impl_glance_persona(registry, watcher, character)
	);

	// -- not their type
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	if (!csim::character_spark(character, watcher)) {
		if (theirs) {
			memory.impress(*theirs, -2, csim::MemoryAction::Stare, now);
		}
		return;
	}

	// -- or something there
	if (theirs) { memory.impress(*theirs, 2, csim::MemoryAction::Stare, now); }
	if (own) {
		registry.get<csim::CharacterComponentMemory>(watcher).impress(
			*own,
			2,
			csim::MemoryAction::Stare,
			now
		);
	}
	bool const free = (
		csim::character_conversation_free(registry, character)
		&& csim::character_conversation_free(registry, watcher)
	);
	if (!free) { return; }
	u32 const outgoing = (
		csim::character_personality(registry, character).sociability
	);
	u32 const shy = (
		csim::character_personality(registry, watcher).sociability
	);
	bool const first = outgoing >= shy;
	impl_glance_say(
		glanceInfo,
		first ? character : watcher,
		first ? watcher : character,
		csim::CommunicationKind::Greet,
		csim::skCharacterConversationRange
	);
}

auto csim::character_glance(
	CharacterGlanceInfo const & glanceInfo,
	entt::entity const character,
	entt::entity const watcher
) -> void
{
	entt::registry & registry = glanceInfo.registry;
	CalendarTimestamp const now = glanceInfo.timestamp;
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = glanceInfo.worldSeed,
			.time = now.tick,
			.entity = entt::to_integral(watcher),
			.tag = hash_tag("glance"),
		}
	);

	// -- looks back
	auto & glance = registry.get<CharacterComponentGlance>(character);
	glance.at = watcher;
	glance.until = now + skImplGlanceLength;
	glance.caught.emplace_back(
		CharacterCaught { .watcher = watcher, .timestamp = now }
	);

	// -- and the other looks away
	auto & watch = registry.get<CharacterComponentWatch>(watcher);
	watch.subject = entt::null;
	watch.last = character;
	watch.awayUntil = now + skImplGlanceAshamed;

	// -- when up to no good
	character_suspect(
		registry,
		character,
		watcher,
		skImplGlanceSuspicion,
		now
	);
	bool const following = (
		registry.get<CharacterComponentFollow>(watcher).target == character
	);
	if (following) {
		bool const runs = stream.nextChance(skImplGlanceNerves);
		auto & follow = registry.get<CharacterComponentFollow>(watcher);
		if (runs) { follow = {}; }
	}

	// -- told off by those who don't like them
	std::optional<MemoryPersona> const persona = (
		impl_glance_persona(registry, character, watcher)
	);
	i32 const liking = (
		persona
		? registry.get<CharacterComponentMemory>(character).liking(*persona)
		: 0
	);
	if (liking <= skImplGlanceDisliked) {
		impl_glance_confront(glanceInfo, character, watcher);
		return;
	}
	if (following) { return; }
	impl_glance_meet(glanceInfo, character, watcher, stream);
}

// -----------------------------------------------------------------------------
// -- glance system
// -----------------------------------------------------------------------------

// returns the chance of the character noticing the watcher
static
auto impl_glance_chance(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const watcher
) -> f32
{
	// -- awake, with eyes to spare
	auto const & activity = (
		registry.get<csim::CharacterComponentActivity>(character)
	);
	bool const busy = (
		activity.kind == csim::CharacterActivityKind::Working
		|| activity.kind == csim::CharacterActivityKind::Robbing
		|| csim::character_activity_unconscious(activity.kind)
		|| registry.get<csim::CharacterComponentConversation>(character)
			.conversation.id != 0u
	);
	if (busy) { return 0.0f; }

	// -- close by, and rather in front
	std::optional<i32v2> const offset = (
		impl_glance_offset(registry, character, watcher)
	);
	if (!offset) { return 0.0f; }
	i32 const away = std::max(std::abs(offset->x), std::abs(offset->y));
	if (away > skImplGlanceRange) { return 0.0f; }
	f32 const close = (
		static_cast<f32>(skImplGlanceRange + 1 - away)
		/ static_cast<f32>(skImplGlanceRange)
	);
	bool const ahead = csim::character_perception_ahead(
		registry.get<csim::CharacterComponentFacing>(character).direction,
		*offset
	);
	// -- and more so for the cautious
	u32 const cautious = std::min<u32>(
		csim::character_personality(registry, character).cautiousness,
		100u
	);
	f32 const alert = static_cast<f32>(50u + cautious) / 100.0f;
	return (
		skImplGlanceChance * close * alert
		* (ahead ? 1.0f : skImplGlanceBehind)
	);
}

static
auto impl_glances_update(csim::CharacterGlanceInfo const & glanceInfo) -> void
{
	entt::registry & registry = glanceInfo.registry;
	csim::CalendarTimestamp const now = glanceInfo.timestamp;
	auto const view = registry.view<
		csim::CharacterComponentWatch,
		csim::CharacterComponentGlance
	>();
	for (entt::entity const watcher : view) {
		// -- watching someone
		u64 const stagger = now.tick + entt::to_integral(watcher);
		if (stagger % skImplGlanceInterval != 0u) { continue; }
		entt::entity const character = (
			view.get<csim::CharacterComponentWatch>(watcher).subject
		);
		bool const sees = (
			registry.valid(character)
			&& registry.all_of<csim::CharacterComponentGlance>(character)
			&& registry.get<csim::CharacterComponentPerception>(watcher)
				.sees(character)
		);
		if (!sees) { continue; }

		// -- who didn't catch it already
		auto & glance = (
			registry.get<csim::CharacterComponentGlance>(character)
		);
		std::erase_if(
			glance.caught,
			[now](csim::CharacterCaught const & caught) {
				return caught.timestamp + skImplGlanceApart < now;
			}
		);
		bool const before = std::ranges::contains(
			glance.caught,
			watcher,
			&csim::CharacterCaught::watcher
		);
		if (before) { continue; }
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = glanceInfo.worldSeed,
				.time = now.tick,
				.entity = entt::to_integral(watcher),
				.tag = csim::hash_tag("glance-notice"),
			}
		);
		f32 const chance = impl_glance_chance(registry, character, watcher);
		if (!stream.nextChance(chance)) { continue; }
		csim::character_glance(glanceInfo, character, watcher);
	}
}

auto csim::characters_glance_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 24> const sections {{
		schedule_section_read<Tile>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentFacing>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_append<SpeechAction>(),
		schedule_section_write<CharacterComponentGlance>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentSuspicion>(),
		schedule_section_write<CharacterComponentWitness>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<MemoryEvent>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-glance",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				impl_glances_update(
					CharacterGlanceInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
