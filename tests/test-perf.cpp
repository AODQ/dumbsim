#include <core/core-enum.hpp>
#include <scenario/scenario.hpp>
#include <sim/calendar.hpp>
#include <sim/character.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

// -----------------------------------------------------------------------------
// -- perf
// -----------------------------------------------------------------------------
// runs a scenario headless and prints where the time goes. skipped by default
// as it is slow, run it with
//   crime-sim-tests --no-skip -tc="perf*"
// and tune it with CSIM_PERF_KIND (small, medium, large, huge, city or
// metropolis),
// CSIM_PERF_TICKS, CSIM_PERF_HOUR (the hour to start at) and
// CSIM_PERF_THREADS (0 for every core, 1 to run in series)

static
auto test_perf_env(char const * const name, u64 const fallback) -> u64
{
	char const * const value = std::getenv(name);
	return value == nullptr ? fallback : std::strtoull(value, nullptr, 10);
}

static
auto test_perf_kind() -> csim::ScenarioKind
{
	char const * const value = std::getenv("CSIM_PERF_KIND");
	std::string const kind = value == nullptr ? "medium" : value;
	if (kind == "small") { return csim::ScenarioKind::SmallTown; }
	if (kind == "large") { return csim::ScenarioKind::LargeTown; }
	if (kind == "huge") { return csim::ScenarioKind::HugeTown; }
	if (kind == "city") { return csim::ScenarioKind::City; }
	if (kind == "metropolis") { return csim::ScenarioKind::Metropolis; }
	return csim::ScenarioKind::MediumTown;
}

struct TestPerfSystem {
	std::string name;
	f64 milliseconds;
	u64 runs;
};

TEST_CASE("perf: run the game" * doctest::skip())
{
	u32 const ticks = static_cast<u32>(test_perf_env("CSIM_PERF_TICKS", 600u));
	u64 const hour = test_perf_env("CSIM_PERF_HOUR", 5u);
	u32 const threads = static_cast<u32>(test_perf_env("CSIM_PERF_THREADS", 0u));
	u32 const workers = (
		threads == 0u
		? std::max(1u, std::thread::hardware_concurrency())
		: threads
	);

	// -- setup, timed as it is the cost of starting a game
	auto const setupStart = std::chrono::steady_clock::now();
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = test_perf_kind(),
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo {
			.workerCount = workers,
			.minChunkSize = workers == 1u ? 16u : 1u,
		}
	);
	std::chrono::duration<f64, std::milli> const setup = (
		std::chrono::steady_clock::now() - setupStart
	);

	// -- run, every tick timed
	csim::CalendarTimestamp timestamp = (
		csim::CalendarTimestamp {} + csim::calendar_hours(hour)
	);
	std::vector<f64> tickMilliseconds;
	csim::schedule_time_reset(schedule);
	for (u32 tick = 0u; tick < ticks; ++tick) {
		auto const start = std::chrono::steady_clock::now();
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = timestamp,
				.runInParallel = workers > 1u,
			}
		);
		std::chrono::duration<f64, std::milli> const elapsed = (
			std::chrono::steady_clock::now() - start
		);
		tickMilliseconds.push_back(elapsed.count());
		timestamp = timestamp + csim::CalendarDuration { 1u };
	}

	// -- report
	std::vector<TestPerfSystem> systems;
	for (u32 index = 0u; index < csim::schedule_system_count(schedule); ++index) {
		csim::ScheduleSystemTime const time = (
			csim::schedule_system_time(schedule, index)
		);
		systems.push_back(
			TestPerfSystem {
				.name = std::string { csim::schedule_system_name(schedule, index) },
				.milliseconds = static_cast<f64>(time.nanoseconds) * 1.0e-6,
				.runs = time.runCount,
			}
		);
	}
	std::ranges::sort(
		systems, [](TestPerfSystem const & a, TestPerfSystem const & b) {
			return a.milliseconds > b.milliseconds;
		}
	);
	std::vector<f64> sorted = tickMilliseconds;
	std::ranges::sort(sorted);
	f64 total = 0.0;
	for (f64 const value : sorted) { total += value; }
	auto const percentile = [&](f64 const fraction) -> f64 {
		return sorted[static_cast<usize>(
			fraction * static_cast<f64>(sorted.size() - 1u)
		)];
	};
	u64 const characters = registry.view<csim::CharacterComponentMovement>().size();
	std::printf(
		"\nperf: %llu characters, %u workers, %u ticks from hour %llu\n"
		"setup %.1f ms\n"
		"tick mean %.3f ms, p50 %.3f, p95 %.3f, p99 %.3f, max %.3f\n"
		"%.1f ticks/s, %.1fx real time at 1 tick per second\n"
		"%-44s %10s %10s\n",
		static_cast<unsigned long long>(characters), workers, ticks,
		static_cast<unsigned long long>(hour), setup.count(),
		total / static_cast<f64>(ticks), percentile(0.5), percentile(0.95),
		percentile(0.99), sorted.back(),
		1000.0 / (total / static_cast<f64>(ticks)),
		1000.0 / (total / static_cast<f64>(ticks)),
		"system", "ms/tick", "share"
	);
	f64 sum = 0.0;
	for (TestPerfSystem const & system : systems) { sum += system.milliseconds; }
	for (usize index = 0u; index < systems.size() && index < 25u; ++index) {
		TestPerfSystem const & system = systems[index];
		std::printf(
			"%-44s %10.4f %9.1f%%\n",
			system.name.c_str(),
			system.milliseconds / static_cast<f64>(ticks),
			100.0 * system.milliseconds / sum
		);
	}
	std::printf("\n");

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(characters > 0u);
}
