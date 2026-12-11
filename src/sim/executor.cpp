#include <sim/executor.hpp>

#include <srat/core-handle.hpp>
#include <srat/core-math.hpp>

#include <taskflow/taskflow.hpp>

#include <memory>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplExecutorData {
	// null when the executor has a single worker, work then runs on the
	// calling thread
	std::shared_ptr<tf::Executor> pool;
	u32 workerCount;
	u32 minChunkSize;
};

static constexpr u32 skImplExecutorMaxCount = 64u;

using ImplExecutorPool = // (
	srat::HandlePool<csim::Executor, ImplExecutorData>
; // )

static
auto impl_executor_pool() -> ImplExecutorPool &
{
	static ImplExecutorPool sPool = (
		ImplExecutorPool::create(skImplExecutorMaxCount, "executor")
	);
	return sPool;
}

static
auto impl_executor_data(csim::Executor const executor) -> ImplExecutorData &
{
	ImplExecutorData * const data = impl_executor_pool().get(executor);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// runs the taskflow on the pool and returns once it is done
static
auto impl_executor_run_and_wait(
	tf::Executor & pool,
	tf::Taskflow & taskflow
) -> void
{
	// -- worker threads corun
	// a worker that blocked would hold up its own thread
	if (pool.this_worker_id() >= 0) {
		pool.corun(taskflow);
		return;
	}

	// -- non-worker threads run and block
	pool.run(taskflow).wait();
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

auto csim::executor_create(
	ExecutorCreateInfo const & createInfo,
	std::source_location const loc
) -> Executor
{
	SRAT_ASSERT(createInfo.workerCount > 0u);
	SRAT_ASSERT(createInfo.minChunkSize > 0u);
	bool const isSerial = createInfo.workerCount == 1u;
	return impl_executor_pool().allocate(
		ImplExecutorData {
			.pool = (
				isSerial
				? nullptr
				: std::make_shared<tf::Executor>(createInfo.workerCount)
			),
			.workerCount = createInfo.workerCount,
			.minChunkSize = createInfo.minChunkSize,
		},
		loc
	);
}

auto csim::executor_destroy(Executor const executor) -> void
{
	impl_executor_pool().free(executor);
}

// -----------------------------------------------------------------------------
// -- workers
// -----------------------------------------------------------------------------

auto csim::executor_worker_count(Executor const executor) -> u32
{
	return impl_executor_data(executor).workerCount;
}

auto csim::executor_worker_index(Executor const executor) -> u32
{
	ImplExecutorData const & data = impl_executor_data(executor);
	if (data.pool == nullptr) { return 0u; }
	// -- fetch unique or shared index
	// the calling thread outside the pool can share index 0, as it only runs
	// work while no worker does
	int const id = data.pool->this_worker_id();
	return id < 0 ? 0u : static_cast<u32>(id);
}

// -----------------------------------------------------------------------------
// -- work
// -----------------------------------------------------------------------------

auto csim::executor_parallel_for(
	Executor const executor,
	u32 const count,
	ExecutorRangeFn const & fn
) -> void
{
	if (count == 0u) { return; }
	ImplExecutorData & data = impl_executor_data(executor);

	// -- run small ranges inline
	if (data.pool == nullptr || count <= data.minChunkSize) {
		fn(0u, count, executor_worker_index(executor));
		return;
	}

	// -- split into chunks
	// about four chunks per worker, so uneven chunks still balance out
	u32 const chunkTarget = data.workerCount * 4u;
	u32 const chunkSize = (
		u32_max(
			data.minChunkSize,
			(count + chunkTarget - 1u) / chunkTarget
		)
	);
	u32 const chunkCount = (count + chunkSize - 1u) / chunkSize;
	tf::Taskflow chunks;
	for (u32 chunk = 0u; chunk < chunkCount; ++chunk) {
		chunks.emplace([executor, &fn, chunk, chunkSize, count]() {
			u32 const begin = chunk * chunkSize;
			u32 const end = u32_min(count, begin + chunkSize);
			fn(begin, end, executor_worker_index(executor));
		});
	}

	return impl_executor_run_and_wait(*data.pool, chunks);
}

auto csim::executor_run_graph(
	Executor const executor,
	ExecutorGraphRunInfo const & runInfo
) -> void
{
	ImplExecutorData & data = impl_executor_data(executor);

	// -- for non-pool, dispatch tasks in order
	// already sorted by dependency so can sequentially dispatch
	if (data.pool == nullptr) {
		for (u32 task = 0u; task < runInfo.taskCount; ++task) {
			runInfo.run(task);
		}
		return;
	}

	// -- for pool, dispatch tasks in parallel
	// build the taskflow graph with dependencies
	tf::Taskflow graph;
	std::vector<tf::Task> tasks;
	tasks.reserve(runInfo.taskCount);

	// -- create tasks
	for (u32 task = 0u; task < runInfo.taskCount; ++task) {
		tasks.emplace_back(graph.emplace([&runInfo, task]() {
			runInfo.run(task);
		}));
	}

	// -- add dependencies
	for (u32 task = 0u; task < runInfo.taskCount; ++task) {
		for (u32 const dependency : runInfo.dependencies(task)) {
			SRAT_ASSERT(dependency < task);
			tasks[dependency].precede(tasks[task]);
		}
	}

	// -- run graph in parallel
	return impl_executor_run_and_wait(*data.pool, graph);
}
