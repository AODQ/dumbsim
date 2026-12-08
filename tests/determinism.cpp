#include <sim/character.hpp>
#include <sim/scenario.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr u32 skTestTickCount = 400u;

// runs the doorway scenario and returns the character state hash after every
// tick
static
auto test_doorway_run(
	u32 const workerCount,
	bool const runInParallel
) -> std::vector<u64>
{
	// -- setup
	entt::registry registry;
	csim::ScenarioDoorway const scenario = csim::scenario_doorway_create(
		registry,
		csim::ScenarioDoorwayCreateInfo { .worldSeed = 1u, .crowdSize = 48u }
	);
	csim::Schedule const schedule = csim::schedule_create();
	csim::characters_schedule_add(schedule);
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
	csim::schedule_destroy(schedule);
	csim::scenario_doorway_destroy(registry, scenario);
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
	std::vector<u64> const hashes = test_doorway_run(1u, false);
	REQUIRE(hashes.size() == skTestTickCount);
	CHECK(hashes.front() != hashes[skTestTickCount / 2u]);
	CHECK(hashes[skTestTickCount / 2u] != hashes.back());
}

TEST_CASE("determinism [doorway matches across worker counts]") {
	// arrange
	std::vector<u64> const serial = test_doorway_run(1u, false);

	// check
	for (u32 const workerCount : { 1u, 2u, 4u, 8u }) {
		std::vector<u64> const parallel = test_doorway_run(workerCount, true);
		CHECK_MESSAGE(
			test_first_divergence(serial, parallel) == skTestTickCount,
			"workers: ", workerCount,
			", first divergent tick: ", test_first_divergence(serial, parallel)
		);
	}
}

TEST_CASE("determinism [doorway matches when run twice]") {
	std::vector<u64> const first = test_doorway_run(4u, true);
	std::vector<u64> const second = test_doorway_run(4u, true);
	CHECK(test_first_divergence(first, second) == skTestTickCount);
}
