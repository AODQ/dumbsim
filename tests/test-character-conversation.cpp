#include <sim/character-agenda.hpp>
#include <sim/character-argument.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-facing.hpp>
#include <sim/conversation-space.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-speech.hpp>
#include <sim/character.hpp>
#include <sim/memory-event.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

// an open zone with characters able to talk, run by the conversation systems
struct TestTalk {
	entt::registry registry;
	csim::Zone zone;
	csim::Schedule schedule;
	csim::Executor executor;
	csim::CalendarTimestamp timestamp;
	std::vector<entt::entity> characters;
};

static
auto test_talk_create(TestTalk & talk) -> void
{
	// -- start without speech or conversations from other tests
	csim::speech_clear();
	csim::memory_events_clear();
	talk.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 30u, 30u },
			.fill = skTestFloor,
		}
	);

	// -- systems in the same order as the scenarios
	talk.schedule = csim::schedule_create();
	csim::characters_perception_schedule_add(talk.schedule);
	csim::characters_memory_schedule_add(talk.schedule);
	csim::characters_conversation_schedule_add(talk.schedule, 1u);
	csim::characters_speech_schedule_add(talk.schedule, 1u);
	csim::characters_schedule_add(talk.schedule);
	csim::characters_facing_schedule_add(talk.schedule);
	csim::speech_schedule_add(talk.schedule);
	talk.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	talk.timestamp = {};
}

static
auto test_talk_destroy(TestTalk & talk) -> void
{
	// -- conversations left running
	srat::slice<csim::Conversation const> const activeSlice = (
		csim::conversations_active()
	);
	std::vector<csim::Conversation> const active(
		activeSlice.begin(),
		activeSlice.end()
	);
	for (csim::Conversation const conversation : active) {
		csim::conversation_destroy(conversation);
	}

	// -- everything else
	for (entt::entity const character : talk.characters) {
		csim::character_destroy(talk.registry, character);
	}
	csim::executor_destroy(talk.executor);
	csim::schedule_destroy(talk.schedule);
	csim::zone_destroy(talk.zone);
	csim::speech_clear();
	csim::memory_events_clear();
}

static
auto test_talk_spawn(TestTalk & talk, i32v2 const position) -> entt::entity
{
	entt::registry & registry = talk.registry;
	entt::entity const character = (
		csim::character_create(
			registry,
			csim::CharacterCreateInfo {
				.position = { .zone = talk.zone, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
	registry.emplace<csim::CharacterComponentPerception>(character);
	registry.emplace<csim::CharacterComponentConversation>(character);
	registry.emplace<csim::CharacterComponentMemory>(character);
	registry.emplace<csim::CharacterComponentAgenda>(character);

	// -- told apart by face and name
	u16 const index = static_cast<u16>(talk.characters.size());
	csim::SampleStream looks = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("test-talk-looks"),
		}
	);
	registry.emplace<csim::CharacterComponentAppearance>(
		character,
		csim::CharacterComponentAppearance {
			.value = {
				.face = index,
				.voice = index,
				.traits = csim::character_traits_sample(looks),
			},
		}
	);
	registry.emplace<csim::CharacterComponentName>(
		character,
		csim::CharacterComponentName {
			.value = { .given = index, .family = 0u },
		}
	);
	talk.characters.emplace_back(character);
	return character;
}

static
auto test_talk_tick(TestTalk & talk) -> void
{
	csim::schedule_run(
		csim::ScheduleRunInfo {
			.schedule = talk.schedule,
			.executor = talk.executor,
			.registry = talk.registry,
			.timestamp = talk.timestamp,
		}
	);
	talk.timestamp = talk.timestamp + csim::CalendarDuration { 1u };
}

// runs until the condition holds, returns false if it never did
template <typename Condition>
static
auto test_talk_run_until(
	TestTalk & talk,
	u32 const tickLimit,
	Condition const & condition
) -> bool
{
	for (u32 tick = 0u; tick < tickLimit; ++tick) {
		test_talk_tick(talk);
		if (condition()) { return true; }
	}
	return false;
}

static
auto test_conversation_of(
	TestTalk const & talk,
	entt::entity const character
) -> csim::Conversation
{
	return (
		talk.registry.get<csim::CharacterComponentConversation>(character)
		.conversation
	);
}

// -----------------------------------------------------------------------------
// -- forming
// -----------------------------------------------------------------------------

TEST_CASE("character conversation [characters in sight start talking]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });

	// act
	bool const formed = test_talk_run_until(talk, 3000u, [&]() {
		return test_conversation_of(talk, a).id != 0u;
	});

	// check
	REQUIRE(formed);
	csim::Conversation const conversation = test_conversation_of(talk, a);
	CHECK(test_conversation_of(talk, b).id == conversation.id);
	CHECK(csim::conversation_participants(conversation).size() == 2u);

	test_talk_destroy(talk);
}

TEST_CASE("character conversation [nobody is bothered again after a no]") {
	// arrange
	// -- someone who had more than enough company
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	csim::CharacterComponentMood full {};
	full.company = csim::skCharacterMoodMax;
	talk.registry.emplace<csim::CharacterComponentMood>(b, full);

	// act
	u64 const ticks = csim::calendar_hours(8u).ticks;
	for (u64 tick = 0u; tick < ticks; ++tick) { test_talk_tick(talk); }

	// check
	// -- asked now and then, hours apart, and turned down
	CHECK(test_conversation_of(talk, a).id == 0u);
	std::vector<u64> asked {};
	u32 rebuffs = 0u;
	for (csim::SpeechAction const & action : csim::speech_log()) {
		bool const greets = (
			action.content.kind == csim::CommunicationKind::Greet
		);
		if (greets) { asked.emplace_back(action.timestamp.tick); }
		rebuffs += (
			action.content.kind == csim::CommunicationKind::Rebuff ? 1u : 0u
		);
	}
	REQUIRE(!asked.empty());
	CHECK(rebuffs == asked.size());
	for (usize index = 1u; index < asked.size(); ++index) {
		CHECK(
			asked[index] - asked[index - 1u] >= csim::calendar_hours(2u).ticks
		);
	}
	test_talk_destroy(talk);
}

// gets everyone drunk enough to talk in groups
static
auto test_talk_drink(
	TestTalk & talk,
	std::vector<entt::entity> const & characters
) -> void
{
	for (entt::entity const character : characters) {
		talk.registry.emplace<csim::CharacterComponentIntoxication>(
			character,
			csim::CharacterComponentIntoxication { .level = 400u }
		);
	}
}

TEST_CASE("character conversation [a third character joins]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	entt::entity const c = test_talk_spawn(talk, { 11, 12 });
	test_talk_drink(talk, { a, b, c });

	// act
	bool const joined = test_talk_run_until(talk, 6000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return (
			conversation.id != 0u
			&& csim::conversation_participants(conversation).size() == 3u
		);
	});

	// check
	REQUIRE(joined);
	csim::Conversation const conversation = test_conversation_of(talk, a);
	CHECK(test_conversation_of(talk, b).id == conversation.id);
	CHECK(test_conversation_of(talk, c).id == conversation.id);

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- facing
// -----------------------------------------------------------------------------

static
auto test_facing_of(
	TestTalk const & talk,
	entt::entity const character
) -> i32v2
{
	return (
		talk.registry.get<csim::CharacterComponentFacing>(character).direction
	);
}

static
auto test_position_of(
	TestTalk const & talk,
	entt::entity const character
) -> i32v2
{
	return (
		talk.registry.get<csim::CharacterComponentPosition>(character)
		.value.position
	);
}

// returns true if every participant stands still within the footprint
static
auto test_gathered(
	TestTalk const & talk,
	csim::Conversation const conversation
) -> bool
{
	i32bbox2 const bounds = csim::conversation_footprint(conversation).bounds;
	for (
		entt::entity const character
		: csim::conversation_participants(conversation)
	) {
		i32v2 const position = test_position_of(talk, character);
		bool const inside = (
			position.x >= bounds.min.x && position.x <= bounds.max.x
			&& position.y >= bounds.min.y && position.y <= bounds.max.y
		);
		auto const & path = (
			talk.registry.get<csim::CharacterComponentPath>(character)
		);
		if (!inside || path.cursor < path.steps.size()) { return false; }
	}
	return true;
}

TEST_CASE("character conversation [a pair gathers close, facing each other]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 14, 11 });

	// act
	bool const gathered = test_talk_run_until(talk, 3000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return conversation.id != 0u && test_gathered(talk, conversation);
	});
	test_talk_tick(talk);

	// check
	REQUIRE(gathered);
	i32v2 const between = test_position_of(talk, b) - test_position_of(talk, a);
	CHECK(std::abs(between.x) + std::abs(between.y) == 1);
	CHECK(test_facing_of(talk, a) == between);
	CHECK(test_facing_of(talk, b) == i32v2 { 0, 0 } - between);

	test_talk_destroy(talk);
}

TEST_CASE("character conversation [a group faces its center]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	entt::entity const c = test_talk_spawn(talk, { 11, 12 });
	test_talk_drink(talk, { a, b, c });

	// act
	bool const gathered = test_talk_run_until(talk, 6000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return (
			conversation.id != 0u
			&& csim::conversation_participants(conversation).size() == 3u
			&& test_gathered(talk, conversation)
		);
	});
	test_talk_tick(talk);

	// check
	REQUIRE(gathered);
	i32v2 const centerDoubled = (
		csim::conversation_center_doubled(test_conversation_of(talk, a))
	);
	for (entt::entity const character : { a, b, c }) {
		i32v2 const position = test_position_of(talk, character);
		i32v2 const towards = centerDoubled - (position + position);
		if (towards == i32v2 { 0, 0 }) { continue; }
		CHECK(test_facing_of(talk, character) == towards);
	}

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- space
// -----------------------------------------------------------------------------

TEST_CASE("character conversation [bystanders step out of reserved space]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const bystander = test_talk_spawn(talk, { 11, 10 });
	csim::ConversationFootprint const footprint {
		.zone = talk.zone,
		.bounds = { .min = { 10, 9 }, .max = { 12, 11 } },
	};
	csim::Conversation const conversation = csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = talk.timestamp,
			.firstTurnDue = talk.timestamp,
			.footprint = footprint,
		}
	);

	// act
	csim::characters_conversation_make_room(
		csim::CharactersConversationInfo {
			.registry = talk.registry,
			.executor = talk.executor,
			.timestamp = talk.timestamp,
			.worldSeed = 1u,
		}
	);

	// check
	auto const & path = (
		talk.registry.get<csim::CharacterComponentPath>(bystander)
	);
	REQUIRE_FALSE(path.steps.empty());
	csim::Conversation const reserving = (
		csim::conversation_space_reserved(path.steps.back())
	);
	CHECK(reserving.id == 0u);

	csim::conversation_destroy(conversation);
	test_talk_destroy(talk);
}

TEST_CASE("character conversation [a fifth joiner grows the space]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	std::vector<entt::entity> const others {
		test_talk_spawn(talk, { 12, 10 }),
		test_talk_spawn(talk, { 11, 13 }),
		test_talk_spawn(talk, { 8, 12 }),
		test_talk_spawn(talk, { 14, 12 }),
	};
	test_talk_drink(talk, others);
	test_talk_drink(talk, { a });

	// act
	bool const grown = test_talk_run_until(talk, 60000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return (
			conversation.id != 0u
			&& csim::conversation_participants(conversation).size() == 5u
		);
	});

	// check
	REQUIRE(grown);
	i32bbox2 const bounds = (
		csim::conversation_footprint(test_conversation_of(talk, a)).bounds
	);
	CHECK(bounds.max.x - bounds.min.x + 1 >= 3);

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- argument
// -----------------------------------------------------------------------------

// returns how many tiles apart the characters are, counting diagonals as one
static
auto test_distance(
	TestTalk const & talk,
	entt::entity const a,
	entt::entity const b
) -> i32
{
	i32v2 const offset = test_position_of(talk, b) - test_position_of(talk, a);
	return std::max(std::abs(offset.x), std::abs(offset.y));
}

static
auto test_argument_start(
	TestTalk & talk,
	entt::entity const instigator,
	entt::entity const target
) -> void
{
	csim::character_argument_start(
		csim::CharacterArgumentStartInfo {
			.registry = talk.registry,
			.instigator = instigator,
			.target = target,
			.timestamp = talk.timestamp,
			.worldSeed = 1u,
		}
	);
}

TEST_CASE("character argument [breaks a group up into a pair and onlookers]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	entt::entity const c = test_talk_spawn(talk, { 11, 12 });
	test_talk_drink(talk, { a, b, c });
	REQUIRE(test_talk_run_until(talk, 6000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return (
			conversation.id != 0u
			&& csim::conversation_participants(conversation).size() == 3u
			&& test_gathered(talk, conversation)
		);
	}));

	// act
	test_argument_start(talk, a, b);
	csim::Conversation const argument = test_conversation_of(talk, a);
	for (u32 tick = 0u; tick < 10u; ++tick) { test_talk_tick(talk); }

	// check
	// -- only the two are left in it
	REQUIRE(test_conversation_of(talk, a).id == argument.id);
	CHECK(test_conversation_of(talk, b).id == argument.id);
	CHECK(test_conversation_of(talk, c).id == 0u);
	CHECK(csim::conversation_participants(argument).size() == 2u);

	// -- face to face on neighbouring tiles
	i32v2 const between = test_position_of(talk, b) - test_position_of(talk, a);
	CHECK(std::abs(between.x) + std::abs(between.y) == 1);
	CHECK(test_facing_of(talk, a) == between);
	CHECK(test_facing_of(talk, b) == i32v2 { 0, 0 } - between);

	// -- the other steps back and watches
	CHECK(test_distance(talk, a, c) >= 2);
	CHECK(test_distance(talk, b, c) >= 2);
	i32v2 const watching = test_position_of(talk, c);
	CHECK(
		test_facing_of(talk, c)
		== csim::conversation_center_doubled(argument) - (watching + watching)
	);

	test_talk_destroy(talk);
}

TEST_CASE("character argument [is loud, ends, and sours the day]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	REQUIRE(test_talk_run_until(talk, 3000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return conversation.id != 0u && test_gathered(talk, conversation);
	}));

	// act
	test_argument_start(talk, a, b);
	bool const ended = test_talk_run_until(talk, 300u, [&]() {
		return test_conversation_of(talk, a).id == 0u;
	});

	// check
	REQUIRE(ended);
	CHECK(test_conversation_of(talk, b).id == 0u);
	CHECK(csim::conversations_active().empty());
	u32 lines = 0u;
	for (csim::SpeechAction const & action : csim::speech_log()) {
		if (action.content.kind != csim::CommunicationKind::Argue) { continue; }
		lines += 1u;
		CHECK(action.range == csim::skCharacterArgumentRange);
	}
	CHECK(lines >= 6u);
	CHECK(lines <= 12u);

	// -- no talking again until tomorrow
	csim::CalendarTimestamp const tomorrow = (
		csim::calendar_day_start(
			csim::calendar_day_index(talk.timestamp) + 1u
		)
	);
	u32 const left = static_cast<u32>((tomorrow - talk.timestamp).ticks);
	CHECK_FALSE(test_talk_run_until(talk, left, [&]() {
		return test_conversation_of(talk, a).id != 0u;
	}));
	CHECK(test_talk_run_until(talk, 3000u, [&]() {
		return test_conversation_of(talk, a).id != 0u;
	}));

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- witnessing
// -----------------------------------------------------------------------------

// returns who the character believes the persona to be
static
auto test_believed(
	TestTalk const & talk,
	entt::entity const character,
	csim::MemoryPersona const persona
) -> entt::entity
{
	if (persona == csim::skMemoryPersonaSelf) { return character; }
	auto const & memory = (
		talk.registry.get<csim::CharacterComponentMemory>(character)
	);
	REQUIRE(memory.personas().valid(persona));
	return memory.personas().data(persona).believed;
}

TEST_CASE("character argument [remembered by those in it and those nearby]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	entt::entity const onlooker = test_talk_spawn(talk, { 11, 12 });
	test_talk_drink(talk, { a, b, onlooker });
	REQUIRE(test_talk_run_until(talk, 6000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return (
			conversation.id != 0u
			&& csim::conversation_participants(conversation).size() == 3u
			&& test_gathered(talk, conversation)
		);
	}));
	entt::entity const far = test_talk_spawn(talk, { 29, 29 });

	// act
	test_argument_start(talk, a, b);
	csim::CalendarTimestamp const started = talk.timestamp;
	for (u32 tick = 0u; tick < 25u; ++tick) { test_talk_tick(talk); }

	// check
	// -- one event, with both as they are known by each
	REQUIRE(csim::memory_events().size() == 1u);
	csim::MemoryEvent const event = csim::memory_events()[0];
	for (entt::entity const character : { a, b, onlooker }) {
		auto const & memory = (
			talk.registry.get<csim::CharacterComponentMemory>(character)
		);
		REQUIRE(memory.episodes().size() == 1u);
		csim::MemoryEpisode const & episode = memory.episodes()[0];
		CHECK(episode.event == event);
		CHECK(episode.claim.action == csim::MemoryAction::Argument);
		CHECK(episode.createdAt >= started);
		REQUIRE(episode.claim.actorCount == 2u);
		CHECK(test_believed(talk, character, episode.claim.actors[0]) == a);
		CHECK(test_believed(talk, character, episode.claim.actors[1]) == b);
	}

	// -- not by someone too far to see
	auto const & unaware = (
		talk.registry.get<csim::CharacterComponentMemory>(far)
	);
	CHECK(unaware.episodes().empty());

	test_talk_destroy(talk);
}

TEST_CASE("character argument [doesn't count as talking]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	REQUIRE(test_talk_run_until(talk, 3000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return conversation.id != 0u && test_gathered(talk, conversation);
	}));
	test_argument_start(talk, a, b);

	// -- past the last line of small talk
	for (u32 tick = 0u; tick < 5u; ++tick) { test_talk_tick(talk); }
	auto const & memory = (
		talk.registry.get<csim::CharacterComponentMemory>(a)
	);
	std::optional<csim::MemoryPersona> const other = (
		memory.personas().believedPersona(b)
	);
	REQUIRE(other.has_value());
	auto const talked = [&]() -> u32 {
		std::optional<csim::MemoryExchange> const exchange = (
			memory.exchangeWith(*other)
		);
		return exchange ? exchange->count : 0u;
	};
	u32 const before = talked();

	// act
	REQUIRE(test_talk_run_until(talk, 300u, [&]() {
		return test_conversation_of(talk, a).id == 0u;
	}));

	// check
	CHECK(talked() == before);

	test_talk_destroy(talk);
}

TEST_CASE("character gossip [what one saw, the other hears in conversation]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const teller = test_talk_spawn(talk, { 10, 10 });
	entt::entity const listener = test_talk_spawn(talk, { 12, 10 });
	csim::MemoryEvent const event = csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = csim::MemoryAction::Argument,
			.actorCount = 2u,
			.actors = { entt::entity { 7u }, entt::entity { 8u }, entt::null },
			.place = { .zone = talk.zone, .position = { 10, 10 } },
			.timestamp = {},
		}
	);
	csim::CharacterName const name { .given = 9u, .family = 3u };
	auto & memory = talk.registry.get<csim::CharacterComponentMemory>(teller);
	csim::MemoryPersona const seen = memory.observe(
		csim::MemoryPersonaObservation {
			.entity = entt::entity { 7u },
			.appearance = {
				.face = 99u,
				.voice = 0u,
				.traits = {},
			},
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = name,
		},
		{}
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = csim::MemoryAction::Argument,
				.actorCount = 2u,
				.actors = {
					seen,
					csim::skMemoryPersonaSentinel,
					csim::skMemoryPersonaSentinel,
				},
				.site = std::nullopt,
				.timestamp = {},
			},
			.perceived = 0u,
			.salience = 0u,
			.confidence = 100u,
			.createdAt = {},
			.lastRecalled = {},
		}
	);

	// -- good friends, who talk more than once a day
	for (entt::entity const character : { teller, listener }) {
		entt::entity const friendly = character == teller ? listener : teller;
		auto & own = (
			talk.registry.get<csim::CharacterComponentMemory>(character)
		);
		csim::MemoryPersona const persona = own.observe(
			csim::MemoryPersonaObservation {
				.entity = friendly,
				.appearance = (
					talk.registry.get<csim::CharacterComponentAppearance>(friendly)
					.value
				),
				.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
				.name = std::nullopt,
			},
			{}
		);
		own.personaFamiliarize(persona, 2000u);
	}

	// act
	auto const & heard = (
		talk.registry.get<csim::CharacterComponentMemory>(listener)
	);
	bool const told = test_talk_run_until(talk, 5700u, [&]() {
		return !heard.hearsay().empty();
	});

	// check
	REQUIRE(told);
	csim::MemoryHearsay const & hearsay = heard.hearsay()[0];
	CHECK(hearsay.event == event);
	CHECK(hearsay.confidence < 100u);
	REQUIRE(hearsay.sources.size() == 1u);
	CHECK(hearsay.sources[0].entity == teller);
	CHECK(test_believed(talk, listener, hearsay.sources[0].persona) == teller);
	REQUIRE(heard.personas().valid(hearsay.claim.actors[0]));
	CHECK(heard.personas().data(hearsay.claim.actors[0]).name == name);

	test_talk_destroy(talk);
}

TEST_CASE("memory event [swept once nobody remembers it]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const witness = test_talk_spawn(talk, { 10, 10 });
	csim::MemoryEventCreateInfo const info {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { entt::entity { 7u }, entt::entity { 8u }, entt::null },
		.place = { .zone = talk.zone, .position = { 10, 10 } },
		.timestamp = {},
	};
	csim::MemoryEvent const remembered = csim::memory_event_create(info);
	csim::MemoryEvent const unnoticed = csim::memory_event_create(info);
	auto & memory = talk.registry.get<csim::CharacterComponentMemory>(witness);
	memory.witness(
		csim::MemoryEpisode {
			.event = remembered,
			.claim = {
				.action = csim::MemoryAction::Argument,
				.actorCount = 2u,
				.actors = {
					csim::skMemoryPersonaSentinel,
					csim::skMemoryPersonaSentinel,
					csim::skMemoryPersonaSentinel,
				},
				.site = std::nullopt,
				.timestamp = {},
			},
			.perceived = 0u,
			.salience = 0u,
			.confidence = 100u,
			.createdAt = {},
			.lastRecalled = {},
		}
	);
	auto const sweep = [&](u64 const day) {
		csim::characters_memory_events_sweep(
			csim::CharactersMemoryInfo {
				.registry = talk.registry,
				.executor = talk.executor,
				.timestamp = csim::calendar_day_start(day),
			}
		);
	};

	// -- kept while fresh
	sweep(0u);
	CHECK(csim::memory_event_valid(unnoticed));

	// -- only what is remembered outlives the day
	sweep(1u);
	CHECK_FALSE(csim::memory_event_valid(unnoticed));
	CHECK(csim::memory_event_valid(remembered));

	// -- until it is forgotten
	memory.consolidate(csim::calendar_day_start(4u));
	CHECK(memory.episodes().size() == 1u);
	memory.consolidate(csim::calendar_day_start(5u));
	CHECK(memory.episodes().empty());
	sweep(5u);
	CHECK_FALSE(csim::memory_event_valid(remembered));

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- names
// -----------------------------------------------------------------------------

// returns true if the character knows the other by name
static
auto test_knows_name(
	TestTalk const & talk,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	auto const & memory = (
		talk.registry.get<csim::CharacterComponentMemory>(character)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(other)
	);
	return persona && memory.personas().data(*persona).name.has_value();
}

TEST_CASE("character conversation [greetings give names to those near]") {
	// arrange
	// -- b is greeted, c stands by, d is busy talking, e is out of earshot
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 11, 10 });
	entt::entity const c = test_talk_spawn(talk, { 12, 11 });
	entt::entity const d = test_talk_spawn(talk, { 12, 9 });
	entt::entity const e = test_talk_spawn(talk, { 25, 25 });
	csim::Conversation const busy = csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = { 0u },
			.firstTurnDue = { 0u },
			.footprint = {},
		}
	);
	talk.registry.get<csim::CharacterComponentConversation>(d).conversation = (
		busy
	);

	// act
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = csim::CommunicationKind::Greet, .plan = {} },
				.speaker = a,
				.addressee = b,
				.conversation = {},
				.position = { .zone = talk.zone, .position = { 10, 10 } },
				.range = csim::skCharacterConversationRange,
				.timestamp = { 10u },
				.duration = { 3u },
			},
			.worker = 0u,
		}
	);
	csim::speech_commit();
	csim::characters_speech_respond(
		csim::CharactersSpeechRespondInfo {
			.registry = talk.registry,
			.executor = talk.executor,
			.timestamp = { 11u },
			.worldSeed = 1u,
		}
	);

	// check
	CHECK(test_knows_name(talk, b, a));
	CHECK(test_knows_name(talk, c, a));
	CHECK_FALSE(test_knows_name(talk, d, a));
	CHECK_FALSE(test_knows_name(talk, e, a));

	talk.registry.get<csim::CharacterComponentConversation>(d).conversation = {};
	csim::conversation_destroy(busy);
	test_talk_destroy(talk);
}

TEST_CASE("character conversation [overheard voices are only made out near]") {
	// arrange
	// -- a talks, b stands two tiles away, c five
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	entt::entity const c = test_talk_spawn(talk, { 15, 10 });

	// act
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = {
					.kind = csim::CommunicationKind::SmallTalk,
					.plan = {},
				},
				.speaker = a,
				.addressee = entt::null,
				.conversation = {},
				.position = { .zone = talk.zone, .position = { 10, 10 } },
				.range = csim::skCharacterConversationRange,
				.timestamp = { 10u },
				.duration = { 3u },
			},
			.worker = 0u,
		}
	);
	csim::speech_commit();
	csim::characters_speech_respond(
		csim::CharactersSpeechRespondInfo {
			.registry = talk.registry,
			.executor = talk.executor,
			.timestamp = { 11u },
			.worldSeed = 1u,
		}
	);

	// check
	// -- the near one knows the voice, but not the name
	auto const heardVoice = [&](entt::entity const listener) {
		auto const & memory = (
			talk.registry.get<csim::CharacterComponentMemory>(listener)
		);
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(a)
		);
		if (!persona) { return false; }
		u8 const cues = memory.personas().data(*persona).cues;
		return (cues & static_cast<u8>(csim::MemoryPersonaCue::Voice)) != 0u;
	};
	CHECK(heardVoice(b));
	CHECK_FALSE(test_knows_name(talk, b, a));
	CHECK_FALSE(heardVoice(c));

	test_talk_destroy(talk);
}

TEST_CASE("character conversation [both strangers learn each other's name]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });

	// act
	bool const introduced = test_talk_run_until(talk, 3000u, [&]() {
		return test_knows_name(talk, a, b) && test_knows_name(talk, b, a);
	});

	// check
	CHECK(introduced);

	test_talk_destroy(talk);
}

// -----------------------------------------------------------------------------
// -- ending
// -----------------------------------------------------------------------------

TEST_CASE("character conversation [runs its course and builds familiarity]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	REQUIRE(test_talk_run_until(talk, 3000u, [&]() {
		return test_conversation_of(talk, a).id != 0u;
	}));

	// act
	bool const ended = test_talk_run_until(talk, 6000u, [&]() {
		return (
			test_conversation_of(talk, a).id == 0u
			&& test_conversation_of(talk, b).id == 0u
		);
	});

	// check
	REQUIRE(ended);
	CHECK(csim::conversations_active().empty());
	// -- a now knows b by name, and is familiar with them
	auto const & memory = talk.registry.get<csim::CharacterComponentMemory>(a);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(b)
	);
	REQUIRE(persona.has_value());
	csim::MemoryPersonaData const & known = memory.personas().data(*persona);
	CHECK(known.familiarity > 0u);
	REQUIRE(known.name.has_value());
	CHECK(known.name->given == 1u);
	REQUIRE(memory.exchangeWith(*persona).has_value());
	CHECK(memory.exchangeWith(*persona)->count > 0u);

	test_talk_destroy(talk);
}

TEST_CASE("character conversation [leaves with a farewell when called away]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	REQUIRE(test_talk_run_until(talk, 3000u, [&]() {
		return test_conversation_of(talk, a).id != 0u;
	}));
	csim::ZoneRegion const elsewhere = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "elsewhere",
			.zone = talk.zone,
			.bounds = { { 25, 25 }, { 28, 28 } },
		}
	);
	REQUIRE(
		talk.registry.get<csim::CharacterComponentAgenda>(a).add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = elsewhere,
				.start = talk.timestamp,
				.end = talk.timestamp + csim::calendar_hours(1u),
			}
		)
	);

	// act
	csim::CalendarTimestamp const calledAt = talk.timestamp;
	test_talk_tick(talk);
	test_talk_tick(talk);

	// check
	CHECK(test_conversation_of(talk, a).id == 0u);
	CHECK(test_conversation_of(talk, b).id == 0u);
	bool saidFarewell = false;
	for (csim::SpeechAction const & action : csim::speech_log_at(calledAt)) {
		if (
			action.speaker == a
			&& action.content.kind == csim::CommunicationKind::Farewell
		) {
			saidFarewell = true;
		}
	}
	CHECK(saidFarewell);

	csim::zone_region_destroy(elsewhere);
	test_talk_destroy(talk);
}

TEST_CASE("character conversation [leaves after straying from the group]") {
	// arrange
	TestTalk talk;
	test_talk_create(talk);
	entt::entity const a = test_talk_spawn(talk, { 10, 10 });
	entt::entity const b = test_talk_spawn(talk, { 12, 10 });
	REQUIRE(test_talk_run_until(talk, 3000u, [&]() {
		csim::Conversation const conversation = test_conversation_of(talk, a);
		return conversation.id != 0u && test_gathered(talk, conversation);
	}));
	for (u32 tick = 0u; tick < 30u; ++tick) { test_talk_tick(talk); }
	REQUIRE(test_conversation_of(talk, a).id != 0u);

	// act
	// moved far from b, as if it had walked off
	csim::Occupant const occupant = csim::character_occupant(a);
	i32v2 const from = test_position_of(talk, a);
	csim::zone_vacate(talk.zone, from, occupant);
	REQUIRE(csim::zone_occupy(talk.zone, { 28, 28 }, occupant));
	talk.registry.get<csim::CharacterComponentPosition>(a).value.position = (
		i32v2 { 28, 28 }
	);
	test_talk_tick(talk);

	// check
	CHECK(test_conversation_of(talk, a).id == 0u);
	CHECK(test_conversation_of(talk, b).id == 0u);
	CHECK(csim::conversations_active().empty());

	test_talk_destroy(talk);
}
