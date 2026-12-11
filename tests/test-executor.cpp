#include <sim/executor.hpp>

#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <vector>

static
auto test_executor_create(
	u32 const workerCount,
	u32 const minChunkSize
) -> csim::Executor
{
	return csim::executor_create(
		csim::ExecutorCreateInfo {
			.workerCount = workerCount,
			.minChunkSize = minChunkSize,
		}
	);
}

// returns true if every index in [0, count) was visited exactly once
static
auto test_parallel_for_covers(
	csim::Executor const executor,
	u32 const count
) -> bool
{
	std::vector<std::atomic<u32>> visits(count);
	csim::executor_parallel_for(
		executor,
		count,
		[&visits](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				visits[index].fetch_add(1u);
			}
		}
	);
	for (std::atomic<u32> const & visit : visits) {
		if (visit.load() != 1u) { return false; }
	}
	return true;
}

// -----------------------------------------------------------------------------
// -- workers
// -----------------------------------------------------------------------------

TEST_CASE("executor [single worker runs on the calling thread]") {
	// arrange
	csim::Executor const executor = test_executor_create(1u, 1u);

	// check
	CHECK(csim::executor_worker_count(executor) == 1u);
	CHECK(csim::executor_worker_index(executor) == 0u);

	csim::executor_destroy(executor);
}

TEST_CASE("executor [worker indices stay within the worker count]") {
	// arrange
	csim::Executor const executor = test_executor_create(4u, 1u);
	std::atomic<bool> inRange = true;

	// act
	csim::executor_parallel_for(
		executor,
		256u,
		[&inRange, executor](u32 const, u32 const, u32 const worker) {
			bool const valid = (
				worker < 4u && worker == csim::executor_worker_index(executor)
			);
			if (!valid) { inRange.store(false); }
		}
	);

	// check
	CHECK(inRange.load());

	csim::executor_destroy(executor);
}

// -----------------------------------------------------------------------------
// -- parallel for
// -----------------------------------------------------------------------------

TEST_CASE("executor [parallel for visits every index once]") {
	// arrange
	csim::Executor const serial = test_executor_create(1u, 1u);
	csim::Executor const parallel = test_executor_create(4u, 1u);

	// check
	CHECK(test_parallel_for_covers(serial, 1000u));
	CHECK(test_parallel_for_covers(parallel, 1000u));
	CHECK(test_parallel_for_covers(parallel, 1u));
	CHECK(test_parallel_for_covers(parallel, 0u));

	csim::executor_destroy(serial);
	csim::executor_destroy(parallel);
}

TEST_CASE("executor [small ranges run as a single range]") {
	// arrange
	csim::Executor const executor = test_executor_create(4u, 64u);
	std::atomic<u32> calls = 0u;

	// act
	csim::executor_parallel_for(
		executor,
		64u,
		[&calls](u32 const begin, u32 const end, u32 const) {
			CHECK(begin == 0u);
			CHECK(end == 64u);
			calls.fetch_add(1u);
		}
	);

	// check
	CHECK(calls.load() == 1u);

	csim::executor_destroy(executor);
}

// -----------------------------------------------------------------------------
// -- graph
// -----------------------------------------------------------------------------

TEST_CASE("executor [graph runs every task after its dependencies]") {
	// arrange
	// 0 -> 1 -> 3
	// 0 -> 2 -> 3
	// 4 is independent
	std::array<std::vector<u32>, 5> const dependencies {{
		{}, { 0u }, { 0u }, { 1u, 2u }, {},
	}};
	csim::Executor const executor = test_executor_create(4u, 1u);

	for (u32 run = 0u; run < 50u; ++run) {
		// act
		std::atomic<u32> clock = 0u;
		std::array<std::atomic<u32>, 5> finished {};
		csim::executor_run_graph(
			executor,
			csim::ExecutorGraphRunInfo {
				.taskCount = 5u,
				.dependencies = [&dependencies](u32 const task) {
					std::vector<u32> const & list = dependencies[task];
					return srat::slice<u32 const> { list.data(), list.size() };
				},
				.run = [&clock, &finished](u32 const task) {
					finished[task].store(clock.fetch_add(1u) + 1u);
				},
			}
		);

		// check
		for (u32 task = 0u; task < 5u; ++task) {
			REQUIRE(finished[task].load() != 0u);
			for (u32 const dependency : dependencies[task]) {
				CHECK(finished[dependency].load() < finished[task].load());
			}
		}
	}

	csim::executor_destroy(executor);
}

TEST_CASE("executor [single worker runs the graph in index order]") {
	// arrange
	csim::Executor const executor = test_executor_create(1u, 1u);
	std::vector<u32> order;

	// act
	csim::executor_run_graph(
		executor,
		csim::ExecutorGraphRunInfo {
			.taskCount = 4u,
			.dependencies = [](u32 const) {
				return srat::slice<u32 const> {};
			},
			.run = [&order](u32 const task) { order.emplace_back(task); },
		}
	);

	// check
	CHECK(order == std::vector<u32> { 0u, 1u, 2u, 3u });

	csim::executor_destroy(executor);
}

TEST_CASE("executor [parallel for inside a graph task]") {
	// arrange
	csim::Executor const executor = test_executor_create(4u, 1u);
	std::atomic<bool> covered = true;

	// act
	csim::executor_run_graph(
		executor,
		csim::ExecutorGraphRunInfo {
			.taskCount = 3u,
			.dependencies = [](u32 const) {
				return srat::slice<u32 const> {};
			},
			.run = [&covered, executor](u32 const) {
				if (!test_parallel_for_covers(executor, 500u)) {
					covered.store(false);
				}
			},
		}
	);

	// check
	CHECK(covered.load());

	csim::executor_destroy(executor);
}
