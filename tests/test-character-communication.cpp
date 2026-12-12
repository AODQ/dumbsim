#include <scenario/scenario.hpp>
#include <sim/character-action.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-communication.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/delivery.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <algorithm>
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

// runs the read system each tick from first to last, committing after each
//   the way the schedule does
static
auto test_comms_read(
	TestComms & comms,
	u64 const first,
	u64 const last
) -> void
{
	for (u64 tick = first; tick <= last; ++tick) {
		csim::characters_comms_read(
			csim::CharactersCommsReadInfo {
				.registry = comms.registry,
				.executor = comms.executor,
				.timestamp = { tick },
				.worldSeed = 1u,
			}
		);
		csim::comms_commit();
		csim::speech_commit();
	}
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
	test_comms_read(comms, 20u, 40u);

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
	test_comms_read(comms, 20u, 40u);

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
	test_comms_read(comms, 20u, 40u);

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
	test_comms_read(comms, 20u, 29u);
	bool const repliedEarly = !test_comms_replies(comms).empty();
	test_comms_read(comms, 30u, 50u);

	// check
	// -- the next check is from when the phone went away
	CHECK_FALSE(repliedEarly);
	CHECK(test_comms_replies(comms).size() == 1u);
	CHECK(component.steps.empty());
	csim::CalendarTimestamp const read { 30u };
	csim::CalendarTimestamp const away { 50u };
	CHECK(component.nextCheck >= read + csim::calendar_minutes(5u));
	CHECK(component.nextCheck <= away + csim::calendar_minutes(30u));

	test_comms_destroy(comms);
}

// -----------------------------------------------------------------------------
// -- phone
// -----------------------------------------------------------------------------

// returns the character's phone state
static
auto test_comms_phone(
	TestComms & comms,
	entt::entity const character
) -> csim::CharacterComponentComms &
{
	return comms.registry.get<csim::CharacterComponentComms>(character);
}

TEST_CASE("character phone [reading and writing back take ticks]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	test_comms_phone(comms, host).nextCheck = { 1000u };
	test_comms_invite(comms, host, 10u, 1000u, 2000u);

	// act
	// -- the phone comes out at 20, the read is done at 22 and the reply
	//   written by 26
	test_comms_read(comms, 20u, 20u);
	bool const busyAtOnce = csim::character_phone_busy(comms.registry, guest);
	test_comms_read(comms, 21u, 25u);
	bool const repliedEarly = !test_comms_replies(comms).empty();
	test_comms_read(comms, 26u, 30u);

	// check
	CHECK(busyAtOnce);
	CHECK_FALSE(repliedEarly);
	std::vector<csim::CommsMessage> const replies = test_comms_replies(comms);
	REQUIRE(replies.size() == 1u);
	CHECK(replies[0].sender == guest);
	CHECK(
		replies[0].timestamp.tick
		== (
			20u
			+ csim::skCharacterPhoneReadTime.ticks
			+ csim::skCharacterPhoneWriteTime.ticks
		)
	);
	csim::CharacterComponentComms const & phone = (
		test_comms_phone(comms, guest)
	);
	CHECK_FALSE(csim::character_phone_busy(comms.registry, guest));
	CHECK(phone.outcome == csim::CharacterPhoneOutcome::Done);
	CHECK(phone.tally.sessions == 1u);
	CHECK(phone.tally.reads == 1u);
	CHECK(phone.tally.writes == 1u);

	test_comms_destroy(comms);
}

TEST_CASE("character phone [nothing to read or write leaves it away]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 1u);
	entt::entity const lonely = comms.characters[0];

	// act
	test_comms_read(comms, 20u, 20u);

	// check
	CHECK_FALSE(csim::character_phone_busy(comms.registry, lonely));
	CHECK(test_comms_phone(comms, lonely).tally.sessions == 0u);
	CHECK(test_comms_phone(comms, lonely).nextCheck.tick > 20u);

	test_comms_destroy(comms);
}

TEST_CASE("character phone [a greeting interrupts and drops every step]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 3u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	entt::entity const stranger = comms.characters[2];
	test_comms_phone(comms, host).nextCheck = { 1000u };
	test_comms_phone(comms, stranger).nextCheck = { 1000u };
	test_comms_invite(comms, host, 10u, 1000u, 2000u);
	test_comms_read(comms, 20u, 20u);
	REQUIRE(csim::character_phone_busy(comms.registry, guest));

	// act
	// -- greeted at 21, which is found at 22
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = csim::CommunicationKind::Greet, .plan = {} },
				.speaker = stranger,
				.addressee = guest,
				.conversation = {},
				.position = {},
				.range = 4u,
				.timestamp = { 21u },
				.duration = { 2u },
			},
			.worker = 0u,
		}
	);
	test_comms_read(comms, 21u, 23u);

	// check
	// -- nothing was read, so nothing is written back, until it checks again
	//   later
	csim::CharacterComponentComms const & phone = (
		test_comms_phone(comms, guest)
	);
	CHECK(test_comms_replies(comms).empty());
	CHECK_FALSE(csim::character_phone_busy(comms.registry, guest));
	CHECK(phone.outcome == csim::CharacterPhoneOutcome::Interrupted);
	CHECK(phone.tally.interruptions == 1u);
	CHECK(phone.tally.reads == 0u);
	CHECK(phone.nextCheck.tick > 22u);

	csim::speech_clear();
	test_comms_destroy(comms);
}

TEST_CASE("character phone [a step in a destroyed channel fails]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	test_comms_phone(comms, host).nextCheck = { 1000u };
	test_comms_invite(comms, host, 10u, 1000u, 2000u);
	test_comms_read(comms, 20u, 20u);
	REQUIRE(csim::character_phone_busy(comms.registry, guest));

	// act
	csim::CommsChannel const gone = comms.channel;
	csim::comms_channel_destroy(gone);
	comms.channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "other" }
		)
	);
	test_comms_read(comms, 21u, 30u);

	// check
	csim::CharacterComponentComms const & phone = (
		test_comms_phone(comms, guest)
	);
	CHECK_FALSE(csim::comms_channel_valid(gone));
	CHECK_FALSE(csim::character_phone_busy(comms.registry, guest));
	CHECK(phone.outcome == csim::CharacterPhoneOutcome::ChannelGone);
	CHECK(phone.tally.failures == 1u);
	CHECK(phone.tally.reads == 0u);

	test_comms_destroy(comms);
}

TEST_CASE("character phone [the phone goes away after a while]") {
	// arrange
	// -- more invitations than there is time to answer in one session
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	test_comms_phone(comms, host).nextCheck = { 1000u };
	for (u64 index = 0u; index < 8u; ++index) {
		test_comms_invite(
			comms,
			host,
			10u + index,
			1000u + index * 200u,
			1100u + index * 200u
		);
	}

	// act
	u64 const end = 20u + csim::skCharacterPhoneSessionMax.ticks;
	test_comms_read(comms, 20u, end + 5u);

	// check
	// -- one read of all of them, and some answers before time ran out
	csim::CharacterComponentComms const & phone = (
		test_comms_phone(comms, guest)
	);
	CHECK_FALSE(csim::character_phone_busy(comms.registry, guest));
	CHECK(phone.outcome == csim::CharacterPhoneOutcome::TimedOut);
	CHECK(phone.tally.timeouts == 1u);
	CHECK(phone.tally.reads == 1u);
	CHECK(phone.tally.writes > 0u);
	CHECK(phone.tally.writes < 8u);
	CHECK(test_comms_replies(comms).size() == 7u + phone.tally.writes);

	test_comms_destroy(comms);
}

TEST_CASE("character phone [working means checking far less often]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const idle = comms.characters[0];
	entt::entity const working = comms.characters[1];
	comms.registry.emplace<csim::CharacterComponentActivity>(
		working,
		csim::CharacterComponentActivity {
			.kind = csim::CharacterActivityKind::Working,
			.until = { 100000u },
		}
	);

	// act
	test_comms_read(comms, 20u, 20u);

	// check
	u64 const minute = csim::calendar_minutes(1u).ticks;
	CHECK(test_comms_phone(comms, idle).nextCheck.tick <= 20u + 30u * minute);
	CHECK(
		test_comms_phone(comms, working).nextCheck.tick >= 20u + 15u * minute
	);

	test_comms_destroy(comms);
}

TEST_CASE("character phone [texting shows under the main action]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 2u);
	entt::entity const host = comms.characters[0];
	entt::entity const guest = comms.characters[1];
	test_comms_phone(comms, host).nextCheck = { 1000u };
	comms.registry.emplace<csim::CharacterComponentActivity>(
		guest,
		csim::CharacterComponentActivity {
			.kind = csim::CharacterActivityKind::Working,
			.until = { 100000u },
		}
	);
	csim::CharacterActions const before = (
		csim::character_actions(comms.registry, guest)
	);

	// act
	test_comms_invite(comms, host, 10u, 1000u, 2000u);
	test_comms_read(comms, 20u, 20u);
	csim::CharacterActions const texting = (
		csim::character_actions(comms.registry, guest)
	);

	// check
	REQUIRE(before.count == 1u);
	CHECK(before.kinds[0] == csim::CharacterActionKind::Working);
	REQUIRE(texting.count == 2u);
	CHECK(texting.kinds[0] == csim::CharacterActionKind::Working);
	CHECK(texting.kinds[1] == csim::CharacterActionKind::Texting);
	CHECK(csim::character_actions(comms.registry, host).items().empty());

	test_comms_destroy(comms);
}

TEST_CASE("character phone [an order texted to a depot is taken in]") {
	// arrange
	// -- a depot taking orders on a channel the customer isn't in
	TestComms comms;
	test_comms_create(comms, 1u);
	entt::entity const customer = comms.characters[0];
	test_comms_phone(comms, customer).nextCheck = { 1000u };
	csim::CommsChannel const orders = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "orders", .open = true }
		)
	);
	csim::DeliveryDepot const depot = csim::delivery_depot_create(
		csim::DeliveryDepotCreateInfo {
			.name = "depot",
			.workplace = {},
			.garage = {},
			.vans = 0u,
			.orders = orders,
		}
	);

	// act
	// -- the phone comes out at once, and the order is sent by 24
	bool const sent = csim::character_phone_send(
		comms.registry,
		customer,
		orders,
		csim::CommunicationContent {
			.kind = csim::CommunicationKind::Order,
			.plan = {},
			.site = csim::WorldSite { 7u },
		}
	);
	test_comms_read(comms, 20u, 23u);
	csim::delivery_orders_receive(depot);
	usize const early = csim::delivery_orders(depot).size();
	test_comms_read(comms, 24u, 30u);
	csim::delivery_orders_receive(depot);
	csim::delivery_orders_receive(depot);

	// check
	CHECK(sent);
	CHECK(early == 0u);
	CHECK_FALSE(csim::comms_channel_member_contains(orders, customer));
	srat::slice<csim::DeliveryOrder const> const waiting = (
		csim::delivery_orders(depot)
	);
	REQUIRE(waiting.size() == 1u);
	CHECK(waiting[0].to.id == 7u);
	CHECK(
		waiting[0].placed.tick == 20u + csim::skCharacterPhoneWriteTime.ticks
	);
	CHECK(test_comms_phone(comms, customer).tally.writes == 1u);

	csim::delivery_depots_clear();
	csim::comms_channel_destroy(orders);
	test_comms_destroy(comms);
}

TEST_CASE("character phone [writing to a closed channel it isn't in fails]") {
	// arrange
	TestComms comms;
	test_comms_create(comms, 1u);
	entt::entity const outsider = comms.characters[0];
	test_comms_phone(comms, outsider).nextCheck = { 1000u };
	csim::CommsChannel const closed = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "closed" }
		)
	);

	// act
	(void)csim::character_phone_send(
		comms.registry,
		outsider,
		closed,
		csim::CommunicationContent {
			.kind = csim::CommunicationKind::SmallTalk,
			.plan = {},
		}
	);
	test_comms_read(comms, 20u, 30u);

	// check
	csim::CharacterComponentComms const & phone = (
		test_comms_phone(comms, outsider)
	);
	CHECK(csim::comms_channel_messages(closed).empty());
	CHECK(phone.outcome == csim::CharacterPhoneOutcome::NotMember);
	CHECK(phone.tally.failures == 1u);
	CHECK(phone.tally.writes == 0u);

	csim::comms_channel_destroy(closed);
	test_comms_destroy(comms);
}

TEST_CASE("character phone [a town texts now and then, but not all day]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
	);

	// act
	// -- a day, counting who is on the phone every tick
	csim::CalendarTimestamp const end = csim::calendar_timestamp_at(1u, 0u, 0u);
	u64 busyTicks = 0u;
	u32 busyMost = 0u;
	for (u64 tick = 0u; tick < end.tick; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);
		u32 busy = 0u;
		for (entt::entity const character : csim::scenario_characters(scenario)) {
			busy += csim::character_phone_busy(registry, character) ? 1u : 0u;
		}
		busyTicks += busy;
		busyMost = std::max(busyMost, busy);
	}

	// check
	csim::CharacterPhoneTally total {};
	u64 const people = csim::scenario_characters(scenario).size();
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		csim::CharacterPhoneTally const & tally = (
			registry.get<csim::CharacterComponentComms>(character).tally
		);
		total.sessions += tally.sessions;
		total.reads += tally.reads;
		total.writes += tally.writes;
		total.failures += tally.failures;
		total.interruptions += tally.interruptions;
		total.timeouts += tally.timeouts;
		total.ticks += tally.ticks;
	}
	f64 const share = (
		100.0 * static_cast<f64>(busyTicks)
		/ static_cast<f64>(people * end.tick)
	);
	MESSAGE(
		"people ", people, " sessions ", total.sessions,
		" reads ", total.reads, " writes ", total.writes,
		" interrupted ", total.interruptions, " timed out ", total.timeouts,
		" failed ", total.failures, " on the phone ", share, "% of the day",
		" most at once ", busyMost
	);
	CHECK(total.sessions > 0u);
	CHECK(total.reads > 0u);
	CHECK(total.writes > 0u);
	CHECK(share > 0.0);
	CHECK(share < 25.0);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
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
