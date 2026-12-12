#include <scenario/scenario.hpp>
#include <sim/character-name.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/household.hpp>
#include <sim/path.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

TEST_CASE("scenario town [a hundred households of one to four]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();

	// act
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// check
	srat::slice<csim::Household const> const live = csim::households();
	CHECK(live.size() == 100u);
	usize residents = 0u;
	bool anySingle = false;
	bool anyFull = false;
	for (csim::Household const household : live) {
		usize const count = csim::household_members(household).size();
		CHECK(count >= 1u);
		CHECK(count <= 4u);
		anySingle = anySingle || count == 1u;
		anyFull = anyFull || count == 4u;
		residents += count;
	}
	CHECK(anySingle);
	CHECK(anyFull);
	CHECK(csim::scenario_characters(scenario).size() == residents);

	// -- no two people share a name
	std::vector<std::string> names {};
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		names.emplace_back(
			csim::character_name_text(
				registry.get<csim::CharacterComponentName>(character).value
			)
		);
	}
	std::ranges::sort(names);
	CHECK(std::ranges::adjacent_find(names) == names.end());

	// -- everyone works at one of four offices or as an athlete, a few at night,
	//   or at a store or tavern
	usize offices = 0u;
	for (csim::Workplace const workplace : csim::workplaces()) {
		bool const office = (
			csim::workplace_kind(workplace) == csim::WorkplaceKind::Office
		);
		offices += office ? 1u : 0u;
	}
	CHECK(offices == 5u);
	usize nightWorkers = 0u;
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		auto const * const job = (
			registry.try_get<csim::CharacterComponentJob>(character)
		);
		REQUIRE(job != nullptr);
		bool const night = job->shift.start == csim::calendar_hours(21u);
		nightWorkers += night ? 1u : 0u;
	}
	f64 const nightShare = (
		static_cast<f64>(nightWorkers) / static_cast<f64>(residents)
	);
	CHECK(nightShare > 0.03);
	CHECK(nightShare < 0.2);

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(csim::households().empty());
	CHECK(csim::workplaces().empty());
}

// -----------------------------------------------------------------------------
// -- offices
// -----------------------------------------------------------------------------

// a town with its schedule, run on several workers
struct TestTown {
	entt::registry registry;
	csim::Schedule schedule;
	csim::Scenario scenario;
	csim::Executor executor;
};

static
auto test_town_create(TestTown & town) -> void
{
	town.schedule = csim::schedule_create();
	town.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = town.registry,
			.schedule = town.schedule,
			.worldSeed = 1u,
		}
	);
	town.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		)
	);
}

static
auto test_town_destroy(TestTown & town) -> void
{
	csim::executor_destroy(town.executor);
	csim::scenario_destroy(town.scenario);
	csim::schedule_destroy(town.schedule);
}

TEST_CASE("scenario town [offices keep desks on the floors above]") {
	// arrange
	TestTown town;
	test_town_create(town);

	// check
	// -- the ground and two floors over each of the four offices
	CHECK(csim::scenario_zones(town.scenario).size() == 9u);
	for (csim::Workplace const workplace : csim::workplaces()) {
		if (csim::workplace_name(workplace) == "athletics") { continue; }
		bool const office = (
			csim::workplace_kind(workplace) == csim::WorkplaceKind::Office
		);
		if (!office) { continue; }
		std::vector<usize> perArea {};
		for (
			csim::WorldSiteArea const & area
			: csim::world_site_areas(csim::workplace_site(workplace))
		) {
			if (area.role != csim::WorldSiteAreaRole::Desks) { continue; }
			CHECK(csim::zone_level(csim::zone_region_zone(area.region)) >= 1);

			// -- workers spread evenly over the desks
			usize count = 0u;
			for (
				entt::entity const worker
				: csim::workplace_workers(workplace)
			) {
				auto const & job = (
					town.registry.get<csim::CharacterComponentJob>(worker)
				);
				count += job.desks == area.region ? 1u : 0u;
			}
			perArea.emplace_back(count);
		}
		REQUIRE(perArea.size() == 4u);
		auto const [fewest, most] = std::ranges::minmax(perArea);
		CHECK(most - fewest <= 1u);
	}

	test_town_destroy(town);
}

TEST_CASE("scenario town [the way to a desk upstairs climbs the stairs]") {
	// arrange
	TestTown town;
	test_town_create(town);
	csim::Workplace const workplace = csim::workplaces()[0];
	csim::ZoneRegion const desks = (
		town.registry.get<csim::CharacterComponentJob>(
			csim::workplace_workers(workplace)[0]
		).desks
	);
	i32bbox2 const bounds = csim::zone_region_bounds(desks);
	csim::PathScratch const scratch = csim::path_scratch_create();

	// act
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = {
				.zone = csim::scenario_zone(town.scenario),
				.position = { 1, 95 },
			},
			.dst = {
				.zone = csim::zone_region_zone(desks),
				.position = bounds.min,
			},
			.scratch = scratch,
		}
	);

	// check
	// -- every floor from the street up to the desk's is passed through
	REQUIRE_FALSE(steps.empty());
	i32 highest = 0;
	for (csim::ZonePosition const & step : steps) {
		highest = std::max(highest, csim::zone_level(step.zone));
	}
	CHECK(highest == csim::zone_level(csim::zone_region_zone(desks)));
	CHECK(steps.back().zone.id == csim::zone_region_zone(desks).id);

	csim::path_scratch_destroy(scratch);
	test_town_destroy(town);
}

TEST_CASE("scenario town [the clock can be set ahead]") {
	// arrange
	TestTown town;
	test_town_create(town);

	// act
	// -- a morning, then the same time a few days later
	u64 tick = 0u;
	for (u32 jump = 0u; jump < 8u; ++jump) {
		for (u32 step = 0u; step < 300u; ++step) {
			csim::schedule_run(
				csim::ScheduleRunInfo {
					.schedule = town.schedule,
					.executor = town.executor,
					.registry = town.registry,
					.timestamp = { tick },
				}
			);
			tick += 1u;
		}
		tick += csim::skCalendarTicksPerDay;
	}

	// check
	CHECK(!csim::scenario_characters(town.scenario).empty());
	test_town_destroy(town);
}

TEST_CASE("scenario town [day workers are at their desks all morning]") {
	// arrange
	TestTown town;
	test_town_create(town);

	// act
	csim::CalendarTimestamp const late = (
		csim::calendar_timestamp_at(1u, 10u, 45u)
	);
	for (u64 tick = 0u; tick < late.tick; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = town.schedule,
				.executor = town.executor,
				.registry = town.registry,
				.timestamp = { tick },
			}
		);
	}

	// check
	usize dayWorkers = 0u;
	usize atDesk = 0u;
	for (entt::entity const worker : csim::scenario_characters(town.scenario)) {
		auto const & job = town.registry.get<csim::CharacterComponentJob>(worker);
		bool const now = (
			job.shift.start >= csim::calendar_hours(6u)
			&& job.shift.start <= csim::calendar_hours(10u)
		);
		if (!now) { continue; }
		dayWorkers += 1u;
		csim::ZonePosition const position = (
			town.registry.get<csim::CharacterComponentPosition>(worker).value
		);
		atDesk += csim::zone_region_contains(job.desks, position) ? 1u : 0u;
	}
	REQUIRE(dayWorkers > 0u);
	CHECK(atDesk * 10u >= dayWorkers * 8u);

	test_town_destroy(town);
}
