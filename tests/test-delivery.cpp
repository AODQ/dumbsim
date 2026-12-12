#include <scenario/scenario.hpp>
#include <sim/character-delivery.hpp>
#include <sim/character-inventory.hpp>
#include <sim/delivery.hpp>
#include <sim/executor.hpp>
#include <sim/household.hpp>
#include <sim/parcel.hpp>
#include <sim/traffic.hpp>
#include <sim/zone.hpp>

#include <doctest/doctest.h>

#include <cstdlib>
#include <vector>

// -----------------------------------------------------------------------------
// -- delivery streets
// -----------------------------------------------------------------------------

// two roads crossing, four tiles wide, on grass
static
auto test_crossroads_create() -> csim::Zone
{
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "crossroads",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 40u, 40u },
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Grass,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	csim::Tile const road {
		.kind = csim::TileKind::Floor,
		.material = csim::TileMaterial::Asphalt,
		.height = csim::TileHeight::Flat,
	};
	for (i32 at = 0; at < 40; ++at) {
		for (i32 across = 18; across < 22; ++across) {
			csim::zone_tile_set(zone, { at, across }, road);
			csim::zone_tile_set(zone, { across, at }, road);
		}
	}
	return zone;
}

TEST_CASE("delivery [vans keep to the roads, step by step]") {
	// arrange
	csim::Zone const zone = test_crossroads_create();
	csim::delivery_streets_create(zone);

	// act
	std::vector<i32v2> const route = (
		csim::delivery_route({ 0, 18 }, { 18, 0 })
	);

	// assert
	REQUIRE_FALSE(route.empty());
	CHECK(route.front() == i32v2 { 0, 18 });
	CHECK(route.back() == i32v2 { 18, 0 });
	CHECK(route.size() == 37u);
	for (usize index = 1u; index < route.size(); ++index) {
		i32v2 const step = route[index] - route[index - 1u];
		CHECK(std::abs(step.x) + std::abs(step.y) == 1);
	}

	// -- and nowhere off them
	CHECK(csim::delivery_route({ 0, 18 }, { 0, 0 }).empty());

	csim::delivery_streets_clear();
	csim::zone_destroy(zone);
}

TEST_CASE("delivery [vans keep clear of one standing in the way]") {
	// arrange
	csim::Zone const zone = test_crossroads_create();
	csim::delivery_streets_create(zone);
	srat::array<i32v2, 1> const standing {{ { 18, 18 } }};

	// act
	std::vector<i32v2> const around = csim::delivery_route(
		{ 0, 18 },
		{ 36, 18 },
		{ standing.ptr(), standing.size() }
	);
	std::vector<i32v2> const boxedIn = csim::delivery_route(
		{ 0, 18 },
		{ 18, 0 },
		{ standing.ptr(), standing.size() }
	);

	// assert
	// the only way past is through the crossing
	CHECK(around.empty());
	CHECK(boxedIn.empty());
	CHECK_FALSE(csim::delivery_route({ 0, 18 }, { 36, 18 }).empty());

	csim::delivery_streets_clear();
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- delivery round
// -----------------------------------------------------------------------------

TEST_CASE("delivery [orders are driven out, and taken in at home]") {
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
	REQUIRE(csim::delivery_depots().size() == 1u);

	// act
	u64 const ticks = csim::calendar_days(2u).ticks;
	for (u64 tick = 0u; tick < ticks; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
				.runInParallel = true,
			}
		);
	}

	// assert
	// -- most of what was ordered got there, without a crash on the way
	csim::DeliveryStats const stats = csim::delivery_stats();
	u64 const dropped = stats.handed + stats.left;
	MESSAGE(
		"ordered ", stats.ordered, ", handed ", stats.handed, ", left ",
		stats.left, ", returned ", stats.returned
	);
	CHECK(stats.ordered > 0u);
	CHECK(dropped * 4u >= stats.ordered * 3u);
	CHECK(stats.left > 0u);
	CHECK(csim::traffic_contacts().empty());

	// -- and whatever was left outside was mostly taken in
	u32 takenIn = 0u;
	for (csim::Household const household : csim::households()) {
		csim::WorldSite const home = csim::household_home(household);
		for (entt::entity const member : csim::household_members(household)) {
			takenIn += (
				registry.get<csim::CharacterComponentInventory>(member)
					.countOf(csim::ItemKind::Package, home.id)
			);
		}
	}
	CHECK(takenIn > 0u);
	CHECK(csim::parcels().size() * 2u <= stats.left);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
