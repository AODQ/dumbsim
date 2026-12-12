#include <scenario/scenario.hpp>
#include <render/transit.hpp>
#include <sim/character-transit.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/crosswalk.hpp>
#include <sim/traffic.hpp>
#include <sim/transit.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <vector>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestCrosswalk {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Crosswalk,
	.height = csim::TileHeight::Flat,
};

// a bus going round a long field, with a stop at either end of its top side
//   and a crosswalk in between
struct TestTransit {
	csim::Zone zone;
	csim::ZoneRegion west;
	csim::ZoneRegion east;
	csim::ZoneRegion goal;
	csim::Crosswalk crosswalk;
	csim::TransitLine line;
};

static
auto test_transit_create(
	u32 const vehicleCount = 1u,
	csim::CommsChannel const channel = {}
) -> TestTransit
{
	// -- field with a crosswalk over the route
	csim::Zone const zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "field",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = { 300u, 60u },
				.fill = skTestFloor,
			}
		)
	);
	for (i32 y = 10; y < 14; ++y) {
		for (i32 x = 150; x < 152; ++x) {
			csim::zone_tile_set(zone, { x, y }, skTestCrosswalk);
		}
	}
	csim::Crosswalk const crosswalk = (
		csim::crosswalk_create(
			csim::CrosswalkCreateInfo {
				.zone = zone,
				.bounds = { { 150, 10 }, { 151, 13 } },
			}
		)
	);

	// -- stops, and somewhere to go by the east one
	auto const region = [&](char const * const name, i32bbox2 const bounds) {
		return csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = name,
				.zone = zone,
				.bounds = bounds,
			}
		);
	};
	csim::ZoneRegion const west = region("west", { { 20, 16 }, { 30, 18 } });
	csim::ZoneRegion const east = region("east", { { 270, 16 }, { 280, 18 } });
	csim::ZoneRegion const goal = region("goal", { { 285, 20 }, { 295, 26 } });

	// -- around the field, clockwise
	std::vector<i32v2> route {};
	for (i32 x = 4; x < 290; ++x) { route.emplace_back(i32v2 { x, 10 }); }
	for (i32 y = 10; y < 40; ++y) { route.emplace_back(i32v2 { 290, y }); }
	for (i32 x = 290; x > 4; --x) { route.emplace_back(i32v2 { x, 40 }); }
	for (i32 y = 40; y > 10; --y) { route.emplace_back(i32v2 { 4, y }); }
	csim::TransitLine const line = (
		csim::transit_line_create(
			csim::TransitLineCreateInfo {
				.name = "bus",
				.kind = csim::TransitKind::Suspended,
				.zone = zone,
				.route = route,
				.calls = {
					{ .name = "west", .platform = west, .routeIndex = 25u },
					{ .name = "east", .platform = east, .routeIndex = 270u },
				},
				.vehicleCount = vehicleCount,
				.cars = 2u,
				.speed = 10u,
				.dwell = { 4u },
				.seats = 2u,
				.lapChannel = channel.id,
			}
		)
	);
	csim::transit_network_build();
	return {
		.zone = zone,
		.west = west,
		.east = east,
		.goal = goal,
		.crosswalk = crosswalk,
		.line = line,
	};
}

static
auto test_transit_destroy(TestTransit const & test) -> void
{
	csim::transit_line_destroy(test.line);
	csim::transit_network_build();
	csim::traffic_clear();
	csim::crosswalk_destroy(test.crosswalk);
	csim::zone_region_destroy(test.goal);
	csim::zone_region_destroy(test.east);
	csim::zone_region_destroy(test.west);
	csim::zone_destroy(test.zone);
}

static
auto test_bus(TestTransit const & test) -> csim::TransitVehicleData const &
{
	return csim::transit_vehicle_data(
		csim::transit_line_vehicles(test.line)[0]
	);
}

// returns what moves of the first vehicle
static
auto test_moving(TestTransit const & test) -> csim::VehicleData const &
{
	return csim::vehicle_data(test_bus(test).vehicle);
}

static
auto test_spawn(
	entt::registry & registry,
	csim::Zone const zone,
	i32v2 const position
) -> entt::entity
{
	entt::entity const character = (
		csim::character_create(
			registry,
			csim::CharacterCreateInfo {
				.position = { .zone = zone, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
	registry.emplace<csim::CharacterComponentTransit>(character);
	return character;
}

static
auto test_zone_of(
	entt::registry const & registry,
	entt::entity const character
) -> csim::Zone
{
	return registry.get<csim::CharacterComponentPosition>(character).value.zone;
}

// -----------------------------------------------------------------------------
// -- vehicles
// -----------------------------------------------------------------------------

// returns people waiting at each of the line's stops
static
auto test_waiting(
	TestTransit const & test,
	u32 const west,
	u32 const east
) -> csim::TransitDemand
{
	csim::TransitDemand demand {};
	demand.waiting[test.line.id] = { west, east };
	return demand;
}

static
auto test_move(csim::TransitDemand const & demand, u64 const tick) -> void
{
	csim::transit_lines_run(
		csim::TransitLinesRunInfo {
			.timestamp = { tick },
			.demand = demand,
			.worker = 0u,
		}
	);
	csim::traffic_drive(csim::TrafficDriveInfo { .timestamp = { tick } });
}

// runs a lap and returns how many ticks it took, and the calls stopped at
struct TestLap {
	u64 ticks;
	std::vector<u32> calls;
};

static
auto test_lap(
	TestTransit const & test,
	csim::TransitDemand const & demand
) -> TestLap
{
	TestLap lap { .ticks = 0u, .calls = {} };
	test_move(demand, 0u);
	REQUIRE_FALSE(test_bus(test).parked);
	for (u64 tick = 1u; tick < 500u; ++tick) {
		bool const wasStanding = test_bus(test).call.has_value();
		test_move(demand, tick);
		std::optional<u32> const call = test_bus(test).call;
		if (call && !wasStanding) { lap.calls.emplace_back(*call); }
		if (test_bus(test).parked || test_bus(test).leftAt.tick == tick) {
			lap.ticks = tick;
			break;
		}
	}
	return lap;
}

TEST_CASE("transit [trams only stop where anyone gets on or off]") {
	TestTransit const test = test_transit_create();
	TestLap const empty = test_lap(test, {});
	test_transit_destroy(test);
	TestTransit const again = test_transit_create();
	TestLap const some = test_lap(again, test_waiting(again, 0u, 3u));
	test_transit_destroy(again);
	TestTransit const last = test_transit_create();
	TestLap const both = test_lap(last, test_waiting(last, 1u, 3u));
	test_transit_destroy(last);

	// check
	CHECK(empty.calls.empty());
	CHECK(empty.ticks > 0u);
	CHECK(some.calls == std::vector<u32> { 1u });
	CHECK(both.calls == std::vector<u32> { 0u, 1u });
	CHECK(empty.ticks < some.ticks);
	CHECK(some.ticks < both.ticks);
}

TEST_CASE("transit [trams drive into the depot before they are put away]") {
	// arrange
	TestTransit const test = test_transit_create();
	csim::TransitVehicle const tram = csim::transit_line_vehicles(test.line)[0];
	auto const hidden = [&](u32 const car, f32 const fraction) {
		return csim::render_transit_car(tram, car, fraction).hidden;
	};
	test_move({}, 0u);

	// act
	// -- to the tick before it is put away
	csim::TransitVehicleData const & data = test_bus(test);
	csim::VehicleData const & moving = test_moving(test);
	u32 const length = static_cast<u32>(
		csim::transit_line_info(test.line).route.size()
	);
	u64 tick = 1u;
	while (moving.cursor < length + 4u && tick < 300u) {
		test_move({}, tick);
		tick += 1u;
	}

	// check
	// -- still moving into it, the front car first
	CHECK_FALSE(data.parked);
	CHECK(moving.cursor > moving.previousCursor);
	CHECK_FALSE(hidden(1u, 0.0f));
	CHECK(hidden(0u, 1.0f));
	CHECK(hidden(1u, 1.0f));

	// -- and put away after
	test_move({}, tick);
	CHECK((data.parked || data.leftAt.tick == tick));

	test_transit_destroy(test);
}

TEST_CASE("transit [more trams go out the busier it is, spread apart]") {
	// arrange
	TestTransit const test = test_transit_create(3u);
	auto const out = [&]() {
		u32 count = 0u;
		for (
			csim::TransitVehicle const vehicle
			: csim::transit_line_vehicles(test.line)
		) {
			count += csim::transit_vehicle_data(vehicle).parked ? 0u : 1u;
		}
		return count;
	};

	// -- one at night
	for (u64 tick = 0u; tick < 200u; ++tick) {
		test_move({}, tick);
		CHECK(out() <= 1u);
	}

	// -- all of them in a crowd, but not at once
	u32 most = out();
	u32 previous = out();
	std::optional<u64> sentAt {};
	u64 const apart = csim::transit_line_status(test.line).lap.ticks / 3u;
	csim::TransitDemand const crowd = test_waiting(test, 60u, 0u);
	for (u64 tick = 200u; tick < 500u; ++tick) {
		test_move(crowd, tick);
		if (out() > previous) {
			if (sentAt) { CHECK(tick - *sentAt >= apart / 2u); }
			sentAt = tick;
		}
		previous = out();
		most = std::max(most, previous);
	}
	CHECK(most >= 2u);

	test_transit_destroy(test);
}

TEST_CASE("transit [trams keep apart on the same route]") {
	// arrange
	TestTransit const test = test_transit_create(6u);
	csim::TransitDemand const crowd = test_waiting(test, 60u, 5u);

	// act and check
	for (u64 tick = 0u; tick < 400u; ++tick) {
		test_move(crowd, tick);
		for (
			csim::TransitVehicle const a
			: csim::transit_line_vehicles(test.line)
		) {
			for (
				csim::TransitVehicle const b
				: csim::transit_line_vehicles(test.line)
			) {
				csim::TransitVehicleData const & from = (
					csim::transit_vehicle_data(a)
				);
				csim::TransitVehicleData const & to = (
					csim::transit_vehicle_data(b)
				);
				if (a == b || from.parked || to.parked) { continue; }
				u32 const apart = static_cast<u32>(
					std::abs(
						static_cast<i32>(csim::vehicle_data(from.vehicle).cursor)
						- static_cast<i32>(csim::vehicle_data(to.vehicle).cursor)
					)
				);
				CHECK(apart >= 8u);
			}
		}
	}

	test_transit_destroy(test);
}

TEST_CASE("transit [each tram sent out posts how long its lap should take]") {
	// arrange
	csim::CommsChannel const channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "trams" }
		)
	);
	TestTransit const test = test_transit_create(1u, channel);

	// act
	for (u64 tick = 0u; tick < 400u; ++tick) {
		test_move(test_waiting(test, 1u, 1u), tick);
		csim::comms_commit();
	}

	// check
	// -- the first is a guess, later ones what it really took
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(channel)
	);
	REQUIRE(messages.size() >= 3u);
	csim::CommunicationContent const & content = (
		messages[messages.size() - 1u].content
	);
	CHECK(content.kind == csim::CommunicationKind::TransitLap);
	CHECK(content.lap.line == test.line);
	CHECK(content.lap.time == csim::transit_line_status(test.line).lap);
	u64 const really = (
		messages[2].timestamp.tick - messages[1].timestamp.tick
	);
	CHECK(content.lap.time.ticks >= really - 3u);
	CHECK(content.lap.time.ticks <= really + 3u);

	test_transit_destroy(test);
	csim::comms_channel_destroy(channel);
}

TEST_CASE("transit [a vehicle waits for people to leave a crosswalk]") {
	// arrange
	// -- someone stands on it
	TestTransit const test = test_transit_create();
	entt::registry registry;
	entt::entity const walker = test_spawn(registry, test.zone, { 150, 12 });

	// act
	for (u64 tick = 0u; tick < 60u; ++tick) { test_move({}, tick); }

	// check
	// -- stopped short of it, with the crosswalk let to it on and off
	i32v2 const stopped = (
		csim::transit_line_car_position(test.line, test_moving(test).cursor, 0u)
	);
	CHECK(stopped.x + csim::skTransitCarSize - 1 < 150);
	CHECK(stopped.x > 100);

	// -- and on its way once it is clear
	csim::character_place(
		registry,
		walker,
		{ .zone = test.zone, .position = { 150, 20 } }
	);
	for (u64 tick = 60u; tick < 80u; ++tick) { test_move({}, tick); }
	i32v2 const after = (
		csim::transit_line_car_position(test.line, test_moving(test).cursor, 0u)
	);
	CHECK(after.x > 160);
	CHECK_FALSE(csim::crosswalk_locked(test.crosswalk));

	csim::character_destroy(registry, walker);
	test_transit_destroy(test);
}

// -----------------------------------------------------------------------------
// -- crosswalk
// -----------------------------------------------------------------------------

TEST_CASE("crosswalk [closed to people while locked, then open a while]") {
	// arrange
	TestTransit const test = test_transit_create();
	csim::ZonePosition const beside { test.zone, { 149, 12 } };
	csim::ZonePosition const on { test.zone, { 150, 12 } };
	csim::ZonePosition const further { test.zone, { 151, 12 } };
	CHECK_FALSE(csim::crosswalk_step_waits(beside, on));

	// -- nobody may enter, but anyone on it may leave
	CHECK(csim::crosswalk_lock(test.crosswalk, 7u, { 10u }));
	CHECK(csim::crosswalk_step_waits(beside, on));
	CHECK_FALSE(csim::crosswalk_step_waits(on, further));
	CHECK_FALSE(csim::crosswalk_step_waits(on, beside));

	// -- not for another vehicle meanwhile, nor right after
	CHECK_FALSE(csim::crosswalk_lock(test.crosswalk, 8u, { 11u }));
	csim::crosswalk_unlock(test.crosswalk, 7u, { 12u });
	CHECK_FALSE(csim::crosswalk_step_waits(beside, on));
	CHECK_FALSE(csim::crosswalk_lock(test.crosswalk, 8u, { 13u }));
	CHECK(csim::crosswalk_lock(test.crosswalk, 8u, { 30u }));

	test_transit_destroy(test);
}

// -----------------------------------------------------------------------------
// -- trips
// -----------------------------------------------------------------------------

TEST_CASE("transit trip [far is ridden, near is walked]") {
	// arrange
	TestTransit const test = test_transit_create();
	auto const plan = [&](i32v2 const from) {
		return csim::transit_trip_plan(
			csim::TransitTripPlanInfo {
				.from = { .zone = test.zone, .position = from },
				.to = test.goal,
				.speed = csim::skCharacterWalkSpeed,
				.riding = std::nullopt,
			}
		);
	};

	// check
	csim::TransitTrip const far = plan({ 22, 24 });
	REQUIRE(far.rides.size() == 1u);
	CHECK(far.rides[0].boardCall == 0u);
	CHECK(far.rides[0].alightCall == 1u);
	CHECK(plan({ 250, 24 }).rides.empty());

	// -- already aboard, there is only where to get off
	csim::TransitTrip const riding = (
		csim::transit_trip_plan(
			csim::TransitTripPlanInfo {
				.from = { .zone = test_moving(test).inside, .position = { 0, 0 } },
				.to = test.goal,
				.speed = csim::skCharacterWalkSpeed,
				.riding = csim::transit_line_vehicles(test.line)[0],
			}
		)
	);
	REQUIRE(riding.rides.size() == 1u);
	CHECK(riding.rides[0].alightCall == 1u);

	test_transit_destroy(test);
}

// sends everyone towards the goal for a tick, then runs the bus
static
auto test_trip_tick(
	TestTransit const & test,
	entt::registry & registry,
	std::vector<entt::entity> const & characters,
	u64 const tick
) -> void
{
	for (entt::entity const character : characters) {
		(void)csim::character_transit_direct(
			registry,
			character,
			test.goal,
			{ tick }
		);
	}
	csim::TransitDemand const demand = (
		csim::characters_transit_demand(registry)
	);
	csim::transit_lines_run(
		csim::TransitLinesRunInfo {
			.timestamp = { tick },
			.demand = demand,
			.worker = 0u,
		}
	);
	csim::traffic_drive(csim::TrafficDriveInfo { .timestamp = { tick } });
	csim::characters_transit_board(
		csim::CharactersTransitBoardInfo {
			.registry = registry,
			.timestamp = { tick },
			.worldSeed = 1u,
		}
	);
}

TEST_CASE("transit trip [people wait, ride, and get off]") {
	// arrange
	// -- one more than there are seats
	TestTransit const test = test_transit_create();
	csim::characters_transit_stats_clear();
	entt::registry registry;
	std::vector<entt::entity> const people {
		test_spawn(registry, test.zone, { 22, 17 }),
		test_spawn(registry, test.zone, { 24, 17 }),
		test_spawn(registry, test.zone, { 26, 17 }),
	};

	// -- two get on
	u64 tick = 1u;
	auto const aboard = [&]() {
		return std::ranges::count_if(
			people,
			[&](entt::entity const character) {
				csim::Zone const zone = test_zone_of(registry, character);
				return csim::transit_vehicle_of_zone(zone).has_value();
			}
		);
	};
	while (aboard() == 0 && tick < 200u) {
		auto const before = aboard();
		test_trip_tick(test, registry, people, tick);
		if (aboard() != before) {
			CHECK(test_bus(test).call.has_value());
			CHECK(
				test_moving(test).cursor == test_moving(test).previousCursor
			);
		}
		tick += 1u;
	}
	CHECK(aboard() == 2);
	CHECK(csim::characters_transit_stats().leftBehind > 0u);
	CHECK(csim::character_transit_idle(registry, people[2]));

	// -- and off at the other end
	while (aboard() > 0 && tick < 400u) {
		auto const before = aboard();
		test_trip_tick(test, registry, people, tick);
		if (aboard() != before) {
			CHECK(test_bus(test).call.has_value());
			CHECK(
				test_moving(test).cursor == test_moving(test).previousCursor
			);
		}
		tick += 1u;
	}
	REQUIRE(aboard() == 0);
	csim::ZonePosition const arrived = (
		registry.get<csim::CharacterComponentPosition>(people[0]).value
	);
	CHECK(csim::zone_region_contains(test.east, arrived));

	for (entt::entity const character : people) {
		csim::character_destroy(registry, character);
	}
	test_transit_destroy(test);
}

TEST_CASE("transit trip [people give up waiting and walk]") {
	// arrange
	// -- a bus that is held up
	TestTransit const test = test_transit_create();
	csim::characters_transit_stats_clear();
	entt::registry registry;
	entt::entity const person = test_spawn(registry, test.zone, { 22, 17 });
	u64 const patience = (
		csim::transit_line_headway(test.line).ticks * 3u / 2u
	);

	// act and check
	CHECK_FALSE(
		csim::character_transit_direct(registry, person, test.goal, { 1u })
		.has_value()
	);
	CHECK_FALSE(
		csim::character_transit_direct(
			registry,
			person,
			test.goal,
			{ patience }
		).has_value()
	);
	std::optional<csim::ZoneRegion> const walksTo = (
		csim::character_transit_direct(
			registry,
			person,
			test.goal,
			{ patience + 2u }
		)
	);
	REQUIRE(walksTo.has_value());
	CHECK(*walksTo == test.goal);
	CHECK(csim::characters_transit_stats().gaveUp == 1u);

	csim::character_destroy(registry, person);
	test_transit_destroy(test);
}

// -----------------------------------------------------------------------------
// -- drawing
// -----------------------------------------------------------------------------

TEST_CASE("transit [people aboard are drawn inside, whichever way it heads]") {
	// arrange
	TestTransit const test = test_transit_create();
	csim::TransitVehicle const bus = csim::transit_line_vehicles(test.line)[0];

	// act and check
	for (u64 tick = 0u; tick < 150u; ++tick) {
		test_move({}, tick);
		for (f32 const fraction : { 0.0f, 0.4f, 1.0f }) {
			for (i32 const x : { 0, 3, 4, 7 }) {
				u32 const car = x < 4 ? 1u : 0u;
				csim::RenderTransitCar const place = (
					csim::render_transit_car(bus, car, fraction)
				);
				f32v2 const at = (
					csim::render_transit_inside(bus, { x, 3 }, fraction)
				);
				CHECK(std::abs(at.x + 0.5f - place.middle.x) < 2.2f);
				CHECK(std::abs(at.y + 0.5f - place.middle.y) < 2.2f);
			}
		}
	}

	test_transit_destroy(test);
}

// -----------------------------------------------------------------------------
// -- town
// -----------------------------------------------------------------------------

TEST_CASE("transit [a town rides, off the road, with nothing stuck]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::MediumTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		)
	);
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		)
	);

	// act
	u32 onRoad = 0u;
	u32 mostBlocked = 0u;
	u32 mostStalled = 0u;
	std::vector<u32> stalled(64u, 0u);
	for (u64 tick = 0u; tick < 1200u; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);

		// -- people
		auto const view = registry.view<
			csim::CharacterComponentPosition const,
			csim::CharacterComponentMovement const
		>();
		for (auto const [character, position, movement] : view.each()) {
			csim::Tile const tile = (
				csim::zone_tile(position.value.zone, position.value.position)
			);
			onRoad += csim::tile_road(tile) ? 1u : 0u;
			mostBlocked = std::max(mostBlocked, movement.blockedTicks);
		}

		// -- vehicles
		usize index = 0u;
		for (csim::TransitLine const line : csim::transit_lines()) {
			for (
				csim::TransitVehicle const vehicle
				: csim::transit_line_vehicles(line)
			) {
				csim::TransitVehicleData const & data = (
					csim::transit_vehicle_data(vehicle)
				);
				csim::VehicleData const & moving = csim::vehicle_data(data.vehicle);
				bool const still = (
					!data.parked && moving.cursor == moving.previousCursor
				);
				stalled[index] = still ? stalled[index] + 1u : 0u;
				mostStalled = std::max(mostStalled, stalled[index]);
				index += 1u;
			}
		}
	}

	// check
	CHECK(csim::characters_transit_stats().boarded > 0u);
	CHECK(onRoad == 0u);
	CHECK(mostBlocked < 60u);
	CHECK(mostStalled < 60u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(csim::transit_lines().empty());
	CHECK(csim::crosswalks().empty());
}
