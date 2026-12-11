#include <sim/schedule.hpp>

#include <srat/core-handle.hpp>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplScheduleSystem {
	std::string name;
	std::vector<csim::ScheduleSection> sections;
	csim::ScheduleSystemFn fn;
	// earlier systems whose sections conflict with this one's
	std::vector<u32> dependencies;
	csim::ScheduleSystemTime time;
};

struct ImplScheduleData {
	std::vector<ImplScheduleSystem> systems;
};

static constexpr u32 skImplScheduleMaxCount = 64u;

using ImplSchedulePool = // (
	srat::HandlePool<csim::Schedule, ImplScheduleData>
; // )

static
auto impl_schedule_pool() -> ImplSchedulePool &
{
	static ImplSchedulePool sPool = (
		ImplSchedulePool::create(skImplScheduleMaxCount, "schedule")
	);
	return sPool;
}

static
auto impl_schedule_data(csim::Schedule const schedule) -> ImplScheduleData &
{
	ImplScheduleData * const data = impl_schedule_pool().get(schedule);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- schedule section
// -----------------------------------------------------------------------------

auto csim::schedule_section_access_conflicts(
	ScheduleSectionAccess const a,
	ScheduleSectionAccess const b
) -> bool
{
	// -- writes conflict with everything
	if (a == ScheduleSectionAccess::Write) { return true; }
	if (b == ScheduleSectionAccess::Write) { return true; }

	// -- reads share with reads
	if (a == ScheduleSectionAccess::Read && b == ScheduleSectionAccess::Read) {
		return false;
	}

	// -- appends share with appends
	if (
		a == ScheduleSectionAccess::Append
		&& b == ScheduleSectionAccess::Append
	) {
		return false;
	}

	// -- everything else conflicts, e.g. read vs append
	return true;
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

auto csim::schedule_create(std::source_location const loc) -> Schedule
{
	return impl_schedule_pool().allocate(ImplScheduleData {}, loc);
}

auto csim::schedule_destroy(Schedule const schedule) -> void
{
	impl_schedule_pool().free(schedule);
}

// -----------------------------------------------------------------------------
// -- systems
// -----------------------------------------------------------------------------

// returns true if any section shared by the two systems has conflicting access
static
auto impl_schedule_systems_conflict(
	ImplScheduleSystem const & a,
	ImplScheduleSystem const & b
) -> bool
{
	for (csim::ScheduleSection const & sectionA : a.sections) {
		for (csim::ScheduleSection const & sectionB : b.sections) {
			if (sectionA.id != sectionB.id) { continue; }
			bool const conflicts = (
				csim::schedule_section_access_conflicts(
					sectionA.access,
					sectionB.access
				)
			);
			if (conflicts) { return true; }
		}
	}
	return false;
}

auto csim::schedule_system_add(
	Schedule const schedule,
	ScheduleSystemCreateInfo const & createInfo
) -> u32
{
	ImplScheduleData & data = impl_schedule_data(schedule);

	ImplScheduleSystem system {
		.name = createInfo.name,
		.sections = std::vector<ScheduleSection>(
			createInfo.sections.begin(),
			createInfo.sections.end()
		),
		.fn = createInfo.fn,
		.dependencies = {},
		.time = {},
	};

	// -- depend on every earlier conflicting system
	for (u32 index = 0u; index < data.systems.size(); ++index) {
		if (impl_schedule_systems_conflict(data.systems[index], system)) {
			system.dependencies.emplace_back(index);
		}
	}

	data.systems.emplace_back(std::move(system));
	return static_cast<u32>(data.systems.size() - 1u);
}

auto csim::schedule_system_count(Schedule const schedule) -> u32
{
	return static_cast<u32>(impl_schedule_data(schedule).systems.size());
}

auto csim::schedule_system_name(
	Schedule const schedule,
	u32 const systemIndex
) -> std::string_view
{
	ImplScheduleData const & data = impl_schedule_data(schedule);
	SRAT_ASSERT(systemIndex < data.systems.size());
	return data.systems[systemIndex].name;
}

auto csim::schedule_system_sections(
	Schedule const schedule,
	u32 const systemIndex
) -> srat::slice<ScheduleSection const>
{
	ImplScheduleData const & data = impl_schedule_data(schedule);
	SRAT_ASSERT(systemIndex < data.systems.size());
	std::vector<ScheduleSection> const & sections = (
		data.systems[systemIndex].sections
	);
	if (sections.empty()) { return {}; }
	return { sections.data(), sections.size() };
}

auto csim::schedule_system_dependencies(
	Schedule const schedule,
	u32 const systemIndex
) -> srat::slice<u32 const>
{
	ImplScheduleData const & data = impl_schedule_data(schedule);
	SRAT_ASSERT(systemIndex < data.systems.size());
	std::vector<u32> const & dependencies = (
		data.systems[systemIndex].dependencies
	);
	if (dependencies.empty()) { return {}; }
	return { dependencies.data(), dependencies.size() };
}

// -----------------------------------------------------------------------------
// -- run
// -----------------------------------------------------------------------------

// runs the system and adds its run time
static
auto impl_schedule_system_run(
	ImplScheduleSystem & system,
	csim::ScheduleSystemContext const & context
) -> void
{
	auto const start = std::chrono::steady_clock::now();
	system.fn(context);
	std::chrono::nanoseconds const elapsed = (
		std::chrono::steady_clock::now() - start
	);
	system.time.nanoseconds += static_cast<u64>(elapsed.count());
	system.time.runCount += 1u;
}

auto csim::schedule_run(ScheduleRunInfo const & runInfo) -> void
{
	ImplScheduleData & data = impl_schedule_data(runInfo.schedule);
	ScheduleSystemContext const context {
		.registry = runInfo.registry,
		.timestamp = runInfo.timestamp,
		.executor = runInfo.executor,
	};

	// -- run systems in order on the calling thread
	if (!runInfo.runInParallel) {
		for (ImplScheduleSystem & system : data.systems) {
			impl_schedule_system_run(system, context);
		}
		return;
	}

	// -- run systems with no conflicts at the same time
	executor_run_graph(
		runInfo.executor,
		ExecutorGraphRunInfo {
			.taskCount = static_cast<u32>(data.systems.size()),
			.dependencies = [&runInfo](u32 const task) {
				return schedule_system_dependencies(runInfo.schedule, task);
			},
			.run = [&data, &context](u32 const task) {
				impl_schedule_system_run(data.systems[task], context);
			},
		}
	);
}

auto csim::schedule_system_time(
	Schedule const schedule,
	u32 const systemIndex
) -> ScheduleSystemTime
{
	return impl_schedule_data(schedule).systems[systemIndex].time;
}

auto csim::schedule_time_reset(Schedule const schedule) -> void
{
	for (ImplScheduleSystem & system : impl_schedule_data(schedule).systems) {
		system.time = {};
	}
}
