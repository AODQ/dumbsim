#include <scenario/scenario.hpp>
#include <shim/character-idle-region.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character.hpp>
#include <sim/character-activity.hpp>
#include <sim/comms.hpp>
#include <sim/household.hpp>
#include <sim/world-site.hpp>
#include <sim/conversation.hpp>

#include <doctest/doctest.h>

#include <optional>

// a running plaza scenario with its own registry, schedule and executor
struct TestPlaza {
	entt::registry registry;
	csim::Schedule schedule;
	csim::Scenario scenario;
	csim::Executor executor;
	csim::CalendarTimestamp timestamp;
};

static
auto test_plaza_create(TestPlaza & plaza) -> void
{
	plaza.schedule = csim::schedule_create();
	plaza.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::Plaza,
			.registry = plaza.registry,
			.schedule = plaza.schedule,
			.worldSeed = 1u,
		}
	);
	plaza.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 16u }
		)
	);
	plaza.timestamp = {};
}

static
auto test_plaza_destroy(TestPlaza & plaza) -> void
{
	csim::executor_destroy(plaza.executor);
	csim::scenario_destroy(plaza.scenario);
	csim::schedule_destroy(plaza.schedule);
}

static
auto test_plaza_run(
	TestPlaza & plaza,
	csim::CalendarDuration const duration
) -> void
{
	csim::CalendarTimestamp const end = plaza.timestamp + duration;
	while (plaza.timestamp < end) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = plaza.schedule,
				.executor = plaza.executor,
				.registry = plaza.registry,
				.timestamp = plaza.timestamp,
			}
		);
		plaza.timestamp = plaza.timestamp + csim::CalendarDuration { 1u };
	}
}

// returns the first area of the first site of the kind
static
auto test_plaza_region(csim::WorldSiteKind const kind) -> csim::ZoneRegion
{
	for (csim::WorldSite const site : csim::world_sites()) {
		if (csim::world_site_kind(site) != kind) { continue; }
		return csim::world_site_areas(site)[0].region;
	}
	FAIL("no site of the kind");
	return {};
}

static
auto test_inside(
	TestPlaza const & plaza,
	entt::entity const character,
	csim::ZoneRegion const region
) -> bool
{
	csim::ZonePosition const position = (
		plaza.registry.get<csim::CharacterComponentPosition>(character).value
	);
	return csim::zone_region_contains(region, position);
}

// -----------------------------------------------------------------------------
// -- idle
// -----------------------------------------------------------------------------

TEST_CASE("scenario plaza [characters stay home with empty agendas]") {
	// arrange
	TestPlaza plaza;
	test_plaza_create(plaza);

	// act
	test_plaza_run(plaza, csim::calendar_minutes(5u));

	// check
	for (
		entt::entity const character
		: csim::scenario_characters(plaza.scenario)
	) {
		csim::ZoneRegion const home = (
			plaza.registry.get<csim::shim::CharacterComponentIdleRegion>(
				character
			).region
		);
		CHECK(test_inside(plaza, character, home));
	}

	test_plaza_destroy(plaza);
}

// -----------------------------------------------------------------------------
// -- agenda
// -----------------------------------------------------------------------------

TEST_CASE("scenario plaza [agenda entry sends a character there and back]") {
	// arrange
	TestPlaza plaza;
	test_plaza_create(plaza);
	entt::entity const character = (
		csim::scenario_characters(plaza.scenario)[0]
	);
	csim::ZoneRegion const meeting = (
		test_plaza_region(csim::WorldSiteKind::Meeting)
	);
	csim::ZoneRegion const home = (
		plaza.registry.get<csim::shim::CharacterComponentIdleRegion>(
			character
		).region
	);
	csim::CalendarTimestamp const start = (
		plaza.timestamp + csim::calendar_minutes(1u)
	);
	csim::CalendarTimestamp const end = start + csim::calendar_minutes(10u);
	REQUIRE(
		plaza.registry.get<csim::CharacterComponentAgenda>(character).add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = meeting,
				.start = start,
				.end = end,
			}
		)
	);

	// check
	// -- home before the entry starts
	test_plaza_run(plaza, start - plaza.timestamp);
	CHECK(test_inside(plaza, character, home));

	// -- at the meeting during the entry
	test_plaza_run(plaza, csim::calendar_minutes(5u));
	CHECK(test_inside(plaza, character, meeting));

	// -- home again after the entry ends
	test_plaza_run(plaza, end - plaza.timestamp + csim::calendar_minutes(10u));
	CHECK(test_inside(plaza, character, home));
	CHECK(
		plaza.registry.get<csim::CharacterComponentAgenda>(character)
		.entries().empty()
	);

	test_plaza_destroy(plaza);
}

// -----------------------------------------------------------------------------
// -- conversations
// -----------------------------------------------------------------------------

// returns true if any two active conversations reserve the same tile
static
auto test_plaza_footprints_overlap() -> bool
{
	srat::slice<csim::Conversation const> const active = (
		csim::conversations_active()
	);
	for (usize i = 0u; i < active.size(); ++i) {
		for (usize j = i + 1u; j < active.size(); ++j) {
			csim::ConversationFootprint const a = (
				csim::conversation_footprint(active[i])
			);
			csim::ConversationFootprint const b = (
				csim::conversation_footprint(active[j])
			);
			bool const overlaps = (
				a.zone.id == b.zone.id
				&& a.bounds.min.x <= b.bounds.max.x
				&& b.bounds.min.x <= a.bounds.max.x
				&& a.bounds.min.y <= b.bounds.max.y
				&& b.bounds.min.y <= a.bounds.max.y
			);
			if (overlaps) { return true; }
		}
	}
	return false;
}

TEST_CASE("scenario plaza [conversations happen without overlapping]") {
	// arrange
	TestPlaza plaza;
	test_plaza_create(plaza);

	// act
	u32 activeSeen = 0u;
	bool overlapped = false;
	for (u32 step = 0u; step < 360u; ++step) {
		test_plaza_run(plaza, csim::CalendarDuration { 10u });
		activeSeen += static_cast<u32>(csim::conversations_active().size());
		overlapped = overlapped || test_plaza_footprints_overlap();
	}

	// check
	CHECK(activeSeen > 0u);
	CHECK_FALSE(overlapped);

	test_plaza_destroy(plaza);
}

// -----------------------------------------------------------------------------
// -- households
// -----------------------------------------------------------------------------

TEST_CASE("scenario plaza [households eat and restock over half a day]") {
	// arrange
	TestPlaza plaza;
	test_plaza_create(plaza);
	srat::slice<csim::Household const> const live = csim::households();
	REQUIRE(live.size() == 8u);
	std::vector<u32> previousFood {};
	for (csim::Household const household : live) {
		previousFood.emplace_back(csim::household_food(household));
	}

	// act
	// -- watch who eats and whether any household gains food
	std::vector<entt::entity> ate {};
	bool restocked = false;
	bool overfull = false;
	for (u32 step = 0u; step < 12u * 60u; ++step) {
		test_plaza_run(plaza, csim::calendar_minutes(1u));
		for (
			entt::entity const character
			: csim::scenario_characters(plaza.scenario)
		) {
			bool const eating = (
				plaza.registry.get<csim::CharacterComponentActivity>(character)
				.kind == csim::CharacterActivityKind::Eating
			);
			if (eating && !std::ranges::contains(ate, character)) {
				ate.emplace_back(character);
			}
		}
		for (usize index = 0u; index < live.size(); ++index) {
			u32 const food = csim::household_food(live[index]);
			restocked = restocked || food > previousFood[index];
			overfull = overfull || food > csim::skHouseholdFoodMax;
			previousFood[index] = food;
		}
	}

	// check
	CHECK(ate.size() == csim::scenario_characters(plaza.scenario).size());
	CHECK(restocked);
	CHECK_FALSE(overfull);

	// -- trips to the store are only posted to the household's own chat
	for (csim::Household const household : live) {
		csim::CommsChannel const channel = csim::household_channel(household);
		srat::slice<entt::entity const> const members = (
			csim::household_members(household)
		);
		for (
			csim::CommsMessage const & message
			: csim::comms_channel_messages(channel)
		) {
			CHECK(std::ranges::contains(members, message.sender));
		}
	}

	test_plaza_destroy(plaza);
}

// -----------------------------------------------------------------------------
// -- invites
// -----------------------------------------------------------------------------

// returns the first accepted invitation in any channel
static
auto test_plaza_accept() -> std::optional<csim::CommsMessage>
{
	for (csim::CommsChannel const channel : csim::comms_channels()) {
		for (
			csim::CommsMessage const & message
			: csim::comms_channel_messages(channel)
		) {
			if (message.content.kind == csim::CommunicationKind::Accept) {
				return message;
			}
		}
	}
	return std::nullopt;
}

TEST_CASE("scenario plaza [housemates join an accepted shopping trip]") {
	// arrange
	TestPlaza plaza;
	test_plaza_create(plaza);

	// act
	// -- wait for someone to accept, which is always before the trip starts
	std::optional<csim::CommsMessage> accept {};
	while (!accept && plaza.timestamp.tick < 12u * 60u * 60u) {
		test_plaza_run(plaza, csim::calendar_minutes(1u));
		accept = test_plaza_accept();
		bool const missed = (
			accept && accept->content.plan.start <= plaza.timestamp
		);
		if (missed) { accept.reset(); }
	}
	REQUIRE(accept.has_value());

	// -- then for the trip to be underway
	csim::CommunicationPlan const plan = accept->content.plan;
	REQUIRE(plan.start > plaza.timestamp);
	std::optional<csim::WorldSite> const store = (
		csim::world_site_of_region(plan.region)
	);
	REQUIRE(store.has_value());
	CHECK(csim::world_site_kind(*store) == csim::WorldSiteKind::Store);
	test_plaza_run(
		plaza,
		plan.start - plaza.timestamp + csim::calendar_minutes(10u)
	);

	// check
	CHECK(test_inside(plaza, accept->sender, plan.region));

	test_plaza_destroy(plaza);
}
