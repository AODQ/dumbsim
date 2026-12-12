#include <scenario/scenario.hpp>
#include <sim/house.hpp>
#include <sim/household.hpp>

#include <doctest/doctest.h>

// checks that houses can be watched from outside
static
auto test_houses(csim::ScenarioKind const kind) -> void
{
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = kind,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// check
	usize watchable = 0u;
	for (csim::Household const household : csim::households()) {
		csim::WorldSite const home = csim::household_home(household);
		csim::House const * const house = csim::house_of_site(home);
		if (!house) { continue; }
		watchable += 1u;
		csim::HouseOpening const & door = csim::house_door(*house);
		CHECK_FALSE(door.window);
		CHECK(csim::house_door_near(door.outside, 1)->site == home);
		CHECK_FALSE(csim::world_site_contains(home, door.outside));
		CHECK(csim::house_household(home)->id == household.id);
		CHECK(house->peekThrough.window);

		// -- with the door in view
		csim::ZonePosition const lookout {
			.zone = csim::zone_region_zone(house->lookout),
			.position = csim::zone_region_bounds(house->lookout).min,
		};
		CHECK(
			csim::zone_line_of_sight(
				lookout.zone,
				lookout.position,
				door.tile.position
			)
		);
	}
	CHECK(watchable == csim::households().size());

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}

TEST_CASE("house [every house in a small town can be watched]") {
	test_houses(csim::ScenarioKind::SmallTown);
}

TEST_CASE("house [every house in a medium town can be watched]") {
	test_houses(csim::ScenarioKind::MediumTown);
}
