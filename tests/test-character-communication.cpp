#include <sim/character-agenda.hpp>
#include <sim/character-communication.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>

#include <doctest/doctest.h>

#include <vector>

// characters in a single channel, reading it through the comms read system
struct TestComms {
	entt::registry registry;
	csim::Executor executor;
	csim::CommsChannel channel;
	std::vector<entt::entity> characters;
};

static
auto test_comms_create(TestComms & comms, u32 const characterCount) -> void
{
	comms.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	comms.channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "test" }
		)
	);
	for (u32 index = 0u; index < characterCount; ++index) {
		entt::entity const character = comms.registry.create();
		comms.registry.emplace<csim::CharacterComponentAgenda>(character);
		comms.registry.emplace<csim::CharacterComponentComms>(
			character,
			csim::CharacterComponentComms { .nextCheck = { 0u } }
		);
		csim::comms_channel_member_add(comms.channel, character);
		comms.characters.emplace_back(character);
	}
}

static
auto test_comms_destroy(TestComms & comms) -> void
{
	csim::comms_channel_destroy(comms.channel);
	csim::executor_destroy(comms.executor);
}

// posts and commits an invitation to region 1 over [start, end)
static
auto test_comms_invite(
	TestComms & comms,
	entt::entity const sender,
	u64 const tick,
	u64 const start,
	u64 const end
) -> void
{
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = comms.channel,
			.message = csim::CommsMessage {
				.content = {
					.kind = csim::CommunicationKind::Invitation,
					.plan = {
						.region = csim::ZoneRegion { 1u },
						.start = { start },
						.end = { end },
					},
				},
				.sender = sender,
				.timestamp = { tick },
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = 0u,
		}
	);
	csim::comms_commit();
}

// reads at the tick, then commits the replies
static
auto test_comms_read(TestComms & comms, u64 const tick) -> void
{
	csim::characters_comms_read(
		csim::CharactersCommsReadInfo {
			.registry = comms.registry,
			.executor = comms.executor,
			.timestamp = { tick },
			.worldSeed = 1u,
		}
	);
	csim::comms_commit();
}

// returns every message in the channel after the first
static
auto test_comms_replies(
	TestComms const & comms
) -> std::vector<csim::CommsMessage>
{
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(comms.channel)
	);
	REQUIRE(messages.size() >= 1u);
	return { messages.begin() + 1, messages.end() };
}

// -----------------------------------------------------------------------------
// -- invitation
// -----------------------------------------------------------------------------

TEST_CASE("character communication [busy character declines]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	auto & agenda = (
		comms.registry.get<csim::CharacterComponentAgenda>(guest)
	);
	REQUIRE(
		agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = csim::ZoneRegion { 2u },
				.start = { 150u },
				.end = { 250u },
			}
		)
	);

	// act
	test_comms_invite(comms, host, 10u, 100u, 200u);
	test_comms_read(comms, 20u);

	// check
	std::vector<csim::CommsMessage> const replies = test_comms_replies(comms);
	REQUIRE(replies.size() == 1u);
	CHECK(replies[0].sender == guest);
	CHECK(replies[0].content.kind == csim::CommunicationKind::Decline);
	CHECK(replies[0].replyTo == 0u);
	CHECK(replies[0].content.plan.start.tick == 100u);
	REQUIRE(agenda.entries().size() == 1u);
	CHECK(agenda.entries()[0].region.id == 2u);

	test_comms_destroy(comms);
}

TEST_CASE("character communication [free characters accept or decline]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 33u);
	entt::entity const host = comms.characters[0];

	// act
	test_comms_invite(comms, host, 10u, 100u, 200u);
	test_comms_read(comms, 20u);

	// check
	// -- everyone but the host replies, and accepting fills the agenda
	std::vector<csim::CommsMessage> const replies = test_comms_replies(comms);
	CHECK(replies.size() == 32u);
	u32 acceptCount = 0u;
	for (csim::CommsMessage const & reply : replies) {
		CHECK(reply.sender != host);
		CHECK(reply.replyTo == 0u);
		bool const accepted = (
			reply.content.kind == csim::CommunicationKind::Accept
		);
		auto const & agenda = (
			comms.registry.get<csim::CharacterComponentAgenda>(reply.sender)
		);
		CHECK(agenda.entries().size() == (accepted ? 1u : 0u));
		acceptCount += accepted ? 1u : 0u;
	}
	CHECK(acceptCount > 0u);
	CHECK(acceptCount < 32u);

	test_comms_destroy(comms);
}

TEST_CASE("character communication [started invitations are ignored]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);

	// act
	test_comms_invite(comms, comms.characters[0], 10u, 15u, 200u);
	test_comms_read(comms, 20u);

	// check
	CHECK(test_comms_replies(comms).empty());

	test_comms_destroy(comms);
}

// -----------------------------------------------------------------------------
// -- comms read
// -----------------------------------------------------------------------------

TEST_CASE("character comms [characters only read when due]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const guest = comms.characters[1];
	auto & component = (
		comms.registry.get<csim::CharacterComponentComms>(guest)
	);
	component.nextCheck = { 30u };

	// act
	test_comms_invite(comms, comms.characters[0], 10u, 1000u, 2000u);
	test_comms_read(comms, 20u);
	bool const repliedEarly = !test_comms_replies(comms).empty();
	test_comms_read(comms, 30u);

	// check
	CHECK_FALSE(repliedEarly);
	CHECK(test_comms_replies(comms).size() == 1u);
	csim::CalendarTimestamp const read { 30u };
	CHECK(component.nextCheck >= read + csim::calendar_minutes(5u));
	CHECK(component.nextCheck <= read + csim::calendar_minutes(30u));

	test_comms_destroy(comms);
}

// -----------------------------------------------------------------------------
// -- make way
// -----------------------------------------------------------------------------

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

// someone asking from the left of someone standing still
struct TestMakeWay {
	entt::registry registry;
	csim::Zone zone;
	entt::entity asker;
	entt::entity asked;
};

static
auto test_make_way_create(TestMakeWay & test) -> void
{
	test.zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "test",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = { 9u, 5u },
				.fill = skTestFloor,
			}
		)
	);
	auto const spawn = [&](i32v2 const position) {
		return csim::character_create(
			test.registry,
			csim::CharacterCreateInfo {
				.position = { .zone = test.zone, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		);
	};
	test.asker = spawn({ 3, 2 });
	test.asked = spawn({ 4, 2 });
}

static
auto test_make_way_destroy(TestMakeWay & test) -> void
{
	csim::character_destroy(test.registry, test.asker);
	csim::character_destroy(test.registry, test.asked);
	csim::zone_destroy(test.zone);
}

// asks at the tick, returns where the one asked heads, or where it stands
static
auto test_make_way_ask(TestMakeWay & test, u64 const tick) -> i32v2
{
	csim::character_communication_react(
		csim::CharacterCommunicationReactInfo {
			.registry = test.registry,
			.character = test.asked,
			.content = { .kind = csim::CommunicationKind::MakeWay, .plan = {} },
			.sender = test.asker,
			.medium = csim::CharacterCommunicationMedium::Spoken,
			.senderPosition = (
				test.registry.get<csim::CharacterComponentPosition>(test.asker)
				.value
			),
			.channel = {},
			.message = csim::skCommsMessageSentinel,
			.timestamp = { tick },
			.worldSeed = 1u,
			.worker = 0u,
		}
	);
	auto const & path = (
		test.registry.get<csim::CharacterComponentPath>(test.asked)
	);
	i32v2 const heading = (
		path.steps.empty() ? i32v2 { 4, 2 } : path.steps.back().position
	);
	csim::character_path_set(test.registry, test.asked, {});
	return heading;
}

TEST_CASE("character communication [makes way to the sides before backing up]") {
	// arrange
	TestMakeWay test;
	test_make_way_create(test);
	auto const tradesWith = [&]() {
		return (
			test.registry.get<csim::CharacterComponentMovement>(test.asked)
			.tradeWith
		);
	};

	// -- up, then down, then back
	CHECK(test_make_way_ask(test, 10u) == i32v2 { 4, 1 });
	csim::zone_tile_set(test.zone, { 4, 1 }, skTestWall);
	CHECK(test_make_way_ask(test, 20u) == i32v2 { 4, 3 });
	csim::zone_tile_set(test.zone, { 4, 3 }, skTestWall);
	CHECK(test_make_way_ask(test, 30u) == i32v2 { 5, 2 });
	CHECK(tradesWith() == entt::entity { entt::null });

	// -- asked again soon after, it trades places instead
	CHECK(test_make_way_ask(test, 35u) == i32v2 { 4, 2 });
	CHECK(tradesWith() == test.asker);

	test_make_way_destroy(test);
}

TEST_CASE("character communication [trades places at once with no way out]") {
	// arrange
	// -- a dead end, with the asker heading for where the other stands
	TestMakeWay test;
	test_make_way_create(test);
	for (i32v2 const wall : { i32v2 { 4, 1 }, { 4, 3 }, { 5, 2 } }) {
		csim::zone_tile_set(test.zone, wall, skTestWall);
	}
	csim::ZonePosition const goal { .zone = test.zone, .position = { 4, 2 } };
	csim::character_path_set(test.registry, test.asker, { &goal, 1u });
	CHECK(test_make_way_ask(test, 10u) == i32v2 { 4, 2 });

	// act
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	for (u64 tick = 11u; tick < 14u; ++tick) {
		csim::characters_move_intent(test.registry, executor);
		csim::characters_move_resolve(
			csim::CharactersMoveResolveInfo {
				.registry = test.registry,
				.executor = executor,
				.timestamp = { tick },
			}
		);
	}

	// check
	auto const at = [&](entt::entity const character) {
		return (
			test.registry.get<csim::CharacterComponentPosition>(character)
			.value.position
		);
	};
	CHECK(at(test.asker) == i32v2 { 4, 2 });
	CHECK(at(test.asked) == i32v2 { 3, 2 });

	csim::executor_destroy(executor);
	test_make_way_destroy(test);
}
