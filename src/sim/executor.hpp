#pragma once

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <functional>
#include <source_location>

// -----------------------------------------------------------------------------
// -- executor
// -----------------------------------------------------------------------------
// an executor runs work across a pool of worker threads

namespace csim
{
	struct Executor { u64 id; };

	struct ExecutorCreateInfo {
		u32 workerCount;
		// parallel ranges with fewer items than this run on a single worker
		u32 minChunkSize;
	};

	[[nodiscard]]
	auto executor_create(
		ExecutorCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Executor;
	
	auto executor_destroy(Executor const executor) -> void;

	[[nodiscard]]
	auto executor_worker_count(Executor const executor) -> u32;

	// returns the index of the calling worker, in [0, worker count)
	[[nodiscard]]
	auto executor_worker_index(Executor const executor) -> u32;

	using ExecutorRangeFn = // (
		std::function<
			void(u32 const begin, u32 const end, u32 const worker)
		>
	; // )

	// runs `fn` over [0, count) split across workers, returns once all ranges
	// are done
	auto executor_parallel_for(
		Executor const executor,
		u32 const count,
		ExecutorRangeFn const & fn
	) -> void;

	struct ExecutorGraphRunInfo {
		u32 taskCount;
		// returns the earlier tasks a task must wait for
		std::function<srat::slice<u32 const>(u32 const task)> dependencies;
		std::function<void(u32 const task)> run;
	};

	// runs every task once, each after all of its dependencies, returns once
	// every task is done
	auto executor_run_graph(
		Executor const executor,
		ExecutorGraphRunInfo const & runInfo
	) -> void;
}
