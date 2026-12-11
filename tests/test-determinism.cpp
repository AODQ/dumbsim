#include <core/core-enum.hpp>
#include <scenario/scenario.hpp>
#include <sim/character.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr u32 skTestTickCount = 400u;

// runs the scenario and returns the character state hash after every tick
static
auto test_scenario_run(
	csim::ScenarioKind const kind,
	u32 const workerCount,
	bool const runInParallel
) -> std::vector<u64>
{
	// -- setup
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
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo {
			.workerCount = workerCount,
			.minChunkSize = 1u,
		}
	);

	// -- run
	std::vector<u64> hashes;
	for (u64 tick = 0u; tick < skTestTickCount; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
				.runInParallel = runInParallel,
			}
		);
		hashes.emplace_back(csim::characters_state_hash(registry));
	}

	// -- clean up
	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	return hashes;
}

// returns the first tick where the runs differ, or the tick count if equal
static
auto test_first_divergence(
	std::vector<u64> const & a,
	std::vector<u64> const & b
) -> usize
{
	for (usize tick = 0u; tick < a.size(); ++tick) {
		if (a[tick] != b[tick]) { return tick; }
	}
	return a.size();
}

// -----------------------------------------------------------------------------
// -- determinism
// -----------------------------------------------------------------------------

TEST_CASE("determinism [doorway changes over time]") {
	std::vector<u64> const hashes = (
		test_scenario_run(csim::ScenarioKind::Doorway, 1u, false)
	);
	REQUIRE(hashes.size() == skTestTickCount);
	CHECK(hashes.front() != hashes[skTestTickCount / 2u]);
}

TEST_CASE("determinism [scenarios match across worker counts]") {
	srat::array<csim::ScenarioKind, 3> const kinds {{
		csim::ScenarioKind::Doorway,
		csim::ScenarioKind::Plaza,
		csim::ScenarioKind::SmallTown,
	}};
	for (csim::ScenarioKind const kind : kinds) {
		// -- serial reference
		std::vector<u64> const serial = test_scenario_run(kind, 1u, false);

		// -- every worker count matches it
		for (u32 const workerCount : { 1u, 2u, 4u, 8u }) {
			std::vector<u64> const parallel = (
				test_scenario_run(kind, workerCount, true)
			);
			usize const divergence = test_first_divergence(serial, parallel);
			CHECK_MESSAGE(
				divergence == skTestTickCount,
				"scenario: ", csim::enum_name(kind),
				", workers: ", workerCount,
				", first divergent tick: ", divergence
			);
		}
	}
}

TEST_CASE("determinism [doorway matches when run twice]") {
	std::vector<u64> const first = (
		test_scenario_run(csim::ScenarioKind::Doorway, 4u, true)
	);
	std::vector<u64> const second = (
		test_scenario_run(csim::ScenarioKind::Doorway, 4u, true)
	);
	CHECK(test_first_divergence(first, second) == skTestTickCount);
}
