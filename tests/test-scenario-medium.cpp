#include <scenario/scenario.hpp>
#include <sim/character-household.hpp>
#include <sim/character-name.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/household.hpp>
#include <sim/path.hpp>
#include <sim/transit.hpp>
#include <sim/match.hpp>
#include <sim/venue.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

struct TestMedium {
	entt::registry registry;
	csim::Schedule schedule;
	csim::Scenario scenario;
};

static
auto test_medium_create(
	TestMedium & town,
	csim::ScenarioKind const kind = csim::ScenarioKind::MediumTown
) -> void
{
	town.schedule = csim::schedule_create();
	town.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = kind,
			.registry = town.registry,
			.schedule = town.schedule,
			.worldSeed = 1u,
		}
	);
}

static
auto test_medium_destroy(TestMedium & town) -> void
{
	csim::scenario_destroy(town.scenario);
	csim::schedule_destroy(town.schedule);
}

// returns a tile of the region that can be stood on
static
auto test_free_tile(csim::ZoneRegion const region) -> csim::ZonePosition
{
	csim::SampleStream stream { .state = 1u };
	std::optional<csim::ZonePosition> const tile = (
		csim::zone_region_free_tile_pick(region, stream)
	);
	REQUIRE(tile.has_value());
	return *tile;
}

TEST_CASE("scenario medium town [five hundred people, upstairs if crowded]") {
	// arrange
	TestMedium town;
	test_medium_create(town);

	// check
	CHECK(csim::scenario_characters(town.scenario).size() == 500u);
	for (csim::Household const household : csim::households()) {
		usize const count = csim::household_members(household).size();
		CHECK(count >= 1u);
		CHECK(count <= 8u);
		i32 const bedLevel = (
			csim::zone_level(
				csim::zone_region_zone(csim::household_bed_area(household))
			)
		);
		CHECK(bedLevel == (count >= 3u ? 1 : 0));
	}

	test_medium_destroy(town);
}

// checks that every home, workplace and venue can be walked to
static
auto test_places_reachable(csim::ScenarioKind const kind) -> void
{
	// arrange
	TestMedium town;
	test_medium_create(town, kind);
	csim::PathScratch const scratch = csim::path_scratch_create();
	csim::ZonePosition const from = (
		test_free_tile(csim::venue_info(csim::venues()[0]).region)
	);
	auto const reachable = [&](csim::ZoneRegion const region) {
		return !csim::world_path_find(
			csim::WorldPathFindInfo {
				.src = from,
				.dst = test_free_tile(region),
				.scratch = scratch,
			}
		).empty();
	};

	// check
	// -- a few of the homes, as the larger towns have very many
	usize const stride = csim::households().size() / 100u + 1u;
	for (usize index = 0u; index < csim::households().size(); index += stride) {
		csim::Household const household = csim::households()[index];
		CHECK(reachable(csim::household_home_area(household)));
		CHECK(reachable(csim::household_bed_area(household)));
	}
	for (usize index = 1u; index < csim::venues().size(); ++index) {
		CHECK(reachable(csim::venue_info(csim::venues()[index]).region));
	}
	for (csim::TransitLine const line : csim::transit_lines()) {
		for (csim::TransitCall const & call : csim::transit_line_info(line).calls) {
			CHECK(reachable(call.platform));
		}
	}
	for (csim::Workplace const workplace : csim::workplaces()) {
		for (
			csim::WorldSiteArea const & area
			: csim::world_site_areas(csim::workplace_site(workplace))
		) {
			CHECK(reachable(area.region));
		}
	}

	csim::path_scratch_destroy(scratch);
	test_medium_destroy(town);
}

TEST_CASE("scenario medium town [every place can be walked to]") {
	test_places_reachable(csim::ScenarioKind::MediumTown);
}

TEST_CASE("scenario large town [every place can be walked to]") {
	test_places_reachable(csim::ScenarioKind::LargeTown);
}

TEST_CASE("scenario huge town [every place can be walked to]") {
	test_places_reachable(csim::ScenarioKind::HugeTown);
}

TEST_CASE("scenario city [every place can be walked to]") {
	test_places_reachable(csim::ScenarioKind::City);
}

TEST_CASE("scenario city [built from a plan, as many people as it was made for]") {
	// arrange
	TestMedium town;
	test_medium_create(town, csim::ScenarioKind::City);

	// check
	std::optional<csim::CityPlan> const plan = (
		csim::scenario_city_plan(town.scenario)
	);
	REQUIRE(plan.has_value());
	usize const people = csim::scenario_characters(town.scenario).size();
	CHECK(people > 1500u);
	CHECK(people <= 2500u);
	CHECK(csim::transit_lines().size() >= 2u);
	CHECK(csim::match_fields().size() >= 1u);
	CHECK(csim::workplaces().size() > 40u);

	test_medium_destroy(town);
}

TEST_CASE("scenario large town [two thousand people, half in apartments]") {
	// arrange
	TestMedium town;
	test_medium_create(town, csim::ScenarioKind::LargeTown);

	// check
	CHECK(csim::scenario_characters(town.scenario).size() == 2000u);
	usize inApartments = 0u;
	for (csim::Household const household : csim::households()) {
		csim::ZoneRegion const home = csim::household_home_area(household);
		if (csim::zone_level(csim::zone_region_zone(home)) == 0) { continue; }
		usize const count = csim::household_members(household).size();
		CHECK(count <= 2u);
		inApartments += count;
	}
	CHECK(inApartments == 1000u);

	// -- no two people share a name
	std::vector<std::string> names {};
	for (
		entt::entity const character
		: csim::scenario_characters(town.scenario)
	) {
		names.emplace_back(
			csim::character_name_text(
				town.registry.get<csim::CharacterComponentName>(character).value
			)
		);
	}
	std::ranges::sort(names);
	CHECK(std::ranges::adjacent_find(names) == names.end());

	test_medium_destroy(town);
}

TEST_CASE("scenario medium town [matches on any number of workers]") {
	std::vector<u64> hashes {};
	for (u32 const workerCount : { 1u, 8u }) {
		// arrange
		TestMedium town;
		test_medium_create(town);
		csim::Executor const executor = csim::executor_create(
			csim::ExecutorCreateInfo {
				.workerCount = workerCount,
				.minChunkSize = 1u,
			}
		);

		// act
		for (u64 tick = 0u; tick < 200u; ++tick) {
			csim::schedule_run(
				csim::ScheduleRunInfo {
					.schedule = town.schedule,
					.executor = executor,
					.registry = town.registry,
					.timestamp = { tick },
					.runInParallel = workerCount > 1u,
				}
			);
		}
		hashes.emplace_back(csim::characters_state_hash(town.registry));
		csim::executor_destroy(executor);
		test_medium_destroy(town);
	}

	// check
	CHECK(hashes[0] == hashes[1]);
}
