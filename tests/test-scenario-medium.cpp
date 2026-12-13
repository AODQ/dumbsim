#include <scenario/scenario.hpp>
#include <sim/character-household.hpp>
#include <sim/character-name.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/household.hpp>
#include <sim/path.hpp>
#include <sim/transit.hpp>
#include <sim/match.hpp>
#include <sim/police.hpp>
#include <sim/venue.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <unordered_map>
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
	csim::ScenarioKind const kind = csim::ScenarioKind::MediumTown,
	u32 const populationPercent = 100u
) -> void
{
	town.schedule = csim::schedule_create();
	town.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = kind,
			.registry = town.registry,
			.schedule = town.schedule,
			.worldSeed = 1u,
			.populationPercent = populationPercent,
		}
	);
}

// returns how many homes there are, and how many of them nobody lives in
static
auto test_homes_count() -> std::pair<usize, usize>
{
	std::vector<csim::WorldSite> lived {};
	for (csim::Household const household : csim::households()) {
		lived.emplace_back(csim::household_home(household));
	}
	usize homes = 0u;
	usize empty = 0u;
	for (csim::WorldSite const site : csim::world_sites()) {
		if (csim::world_site_kind(site) != csim::WorldSiteKind::Home) {
			continue;
		}
		homes += 1u;
		empty += std::ranges::contains(lived, site) ? 0u : 1u;
	}
	return { homes, empty };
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
		for (
			csim::TransitCall const & call : csim::transit_line_info(line).calls
		) {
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

// returns every tile that can be walked to from the start, by zone
static
auto test_flood(
	csim::ZonePosition const start
) -> std::unordered_map<u64, std::vector<bool>>
{
	std::unordered_map<u64, std::vector<bool>> reached {};
	auto const mark = [&](csim::ZonePosition const & at) {
		std::vector<bool> & tiles = reached[at.zone.id];
		u32v2 const dim = csim::zone_dim(at.zone);
		if (tiles.empty()) {
			tiles.assign(static_cast<usize>(dim.x) * dim.y, false);
		}
		usize const index = static_cast<usize>(
			at.position.y
		) * dim.x + static_cast<usize>(at.position.x);
		if (tiles[index]) { return false; }
		tiles[index] = true;
		return true;
	};
	std::vector<csim::ZonePosition> open { start };
	mark(start);
	while (!open.empty()) {
		csim::ZonePosition const at = open.back();
		open.pop_back();
		for (
			i32v2 const step : {
				i32v2 { 1, 0 },
				i32v2 { -1, 0 },
				i32v2 { 0, 1 },
				i32v2 { 0, -1 }
			}
		) {
			csim::ZonePosition const next { at.zone, at.position + step };
			if (!csim::zone_contains(next.zone, next.position)) { continue; }
			if (
				!csim::tile_passable(csim::zone_tile(next.zone, next.position))
			) { continue; }
			if (mark(next)) { open.emplace_back(next); }
		}
		for (csim::ZoneLink const & link : csim::zone_links(at.zone)) {
			if (
				link.position != at.position
				|| !csim::zone_link_passable(link)
			) { continue; }
			csim::ZonePosition const next { link.target, link.targetPosition };
			if (mark(next)) { open.emplace_back(next); }
		}
	}
	return reached;
}

TEST_CASE(
	"scenario city [a police station with officers, its steps walkable]"
) {
	// arrange
	TestMedium town;
	test_medium_create(town, csim::ScenarioKind::City);

	// check
	csim::PoliceStationCreateInfo const * const station = csim::police_station();
	REQUIRE(station);
	// -- a pair for every hundred or so living there: more than a small
	//   town's four, never more than the most
	CHECK(csim::police_pairs().size() > 4u);
	CHECK(csim::police_pairs().size() <= 32u);
	std::unordered_map<u64, std::vector<bool>> const reached = test_flood(
		test_free_tile(station->release)
	);
	csim::Zone const zone = csim::zone_region_zone(station->desks);
	REQUIRE(reached.contains(zone.id));
	i32bbox2 const desks = csim::zone_region_bounds(station->desks);
	i32bbox2 const cell = csim::zone_region_bounds(station->cell);
	u32v2 const dim = csim::zone_dim(zone);
	auto const walked = [&](i32v2 const at) {
		usize const index = (
			static_cast<usize>(at.y) * dim.x + static_cast<usize>(at.x)
		);
		return reached.at(zone.id)[index];
	};
	CHECK(walked(test_free_tile(station->desks).position));
	CHECK_FALSE(walked(cell.min));
	bool const apart = (
		desks.max.x < cell.min.x || cell.max.x < desks.min.x
		|| desks.max.y < cell.min.y || cell.max.y < desks.min.y
	);
	CHECK(apart);

	test_medium_destroy(town);
}

TEST_CASE(
	"scenario city [every area of every site can be walked to, on any seed]"
) {
	for (u64 const seed : { 2u, 3u, 4u }) {
		// arrange
		TestMedium town;
		town.schedule = csim::schedule_create();
		town.scenario = csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::City,
				.registry = town.registry,
				.schedule = town.schedule,
				.worldSeed = seed,
			}
		);
		std::unordered_map<u64, std::vector<bool>> const reached = test_flood(
			test_free_tile(csim::venue_info(csim::venues()[0]).region)
		);

		// check
		auto const walkable = [&](csim::ZoneRegion const region) {
			csim::Zone const zone = csim::zone_region_zone(region);
			auto const found = reached.find(zone.id);
			if (found == reached.end()) { return false; }
			u32v2 const dim = csim::zone_dim(zone);
			i32bbox2 const bounds = csim::zone_region_bounds(region);
			for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
				for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
					usize const index = (
						static_cast<usize>(y) * dim.x + static_cast<usize>(x)
					);
					if (found->second[index]) { return true; }
				}
			}
			return false;
		};
		for (csim::WorldSite const site : csim::world_sites()) {
			if (
				csim::world_site_kind(site) == csim::WorldSiteKind::Vehicle
			) { continue; }
			for (csim::WorldSiteArea const & area : csim::world_site_areas(site)) {
				INFO(csim::world_site_name(site), " seed ", seed);
				CHECK(walkable(area.region));
			}
		}

		test_medium_destroy(town);
	}
}

TEST_CASE(
	"scenario city [built from a plan, as many people as it was made for]"
) {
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

TEST_CASE("scenario population [a fifth as many, the homes spread out]") {
	for (
		csim::ScenarioKind const kind : {
			csim::ScenarioKind::SmallTown,
			csim::ScenarioKind::MediumTown,
		}
	) {
		CAPTURE(kind);

		// -- full
		TestMedium full;
		test_medium_create(full, kind);
		usize const people = csim::scenario_characters(full.scenario).size();
		auto const [fullHomes, fullEmpty] = test_homes_count();
		test_medium_destroy(full);

		// -- a fifth
		TestMedium sparse;
		test_medium_create(sparse, kind, 20u);
		usize const few = csim::scenario_characters(sparse.scenario).size();
		auto const [homes, empty] = test_homes_count();
		test_medium_destroy(sparse);

		// check
		CHECK(fullEmpty == 0u);
		CHECK(few > 0u);
		CHECK(few * 3u < people);
		CHECK(few * 8u > people);
		// about as many houses, most of them empty
		CHECK(homes * 10u >= fullHomes * 8u);
		CHECK(empty * 2u > homes);
	}
}
