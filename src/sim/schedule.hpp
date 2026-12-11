#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/core/type_info.hpp>
#include <entt/entity/registry.hpp>

#include <functional>
#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- schedule section
// -----------------------------------------------------------------------------
// a section is a piece of simulation state, such as a component pool, that a
// system declares it reads, writes or appends to.
//
// systems whose sections conflict never run at the same time

namespace csim
{
	enum struct ScheduleSectionAccess : u8 {
		// reads from the section alongside other reads
		Read,
		// writes into the section with exclusive access
		Write,
		// appends into per-worker buffers, safe alongside other appends
		Append,
	};

	using ScheduleSectionId = entt::id_type;
	struct ScheduleSection {
		ScheduleSectionId id;
		std::string_view name;
		ScheduleSectionAccess access;
	};

	template <typename T>
	[[nodiscard]] inline
	auto schedule_section_read() -> ScheduleSection
	{
		return ScheduleSection {
			.id = entt::type_hash<T>::value(),
			.name = entt::type_name<T>::value(),
			.access = ScheduleSectionAccess::Read,
		};
	}

	template <typename T>
	[[nodiscard]] inline
	auto schedule_section_write() -> ScheduleSection
	{
		return ScheduleSection {
			.id = entt::type_hash<T>::value(),
			.name = entt::type_name<T>::value(),
			.access = ScheduleSectionAccess::Write,
		};
	}

	template <typename T>
	[[nodiscard]] inline
	auto schedule_section_append() -> ScheduleSection 
	{
		return ScheduleSection {
			.id = entt::type_hash<T>::value(),
			.name = entt::type_name<T>::value(),
			.access = ScheduleSectionAccess::Append,
		};
	}

	// returns true if the two accesses to the same section can't run at once
	[[nodiscard]]
	auto schedule_section_access_conflicts(
		ScheduleSectionAccess const a,
		ScheduleSectionAccess const b
	) -> bool;
}

// -----------------------------------------------------------------------------
// -- schedule
// -----------------------------------------------------------------------------

// a schedule is an ordered list of systems, where a system is a function run
// once per tick
//
// systems are dispatched in the order they were added, but aren't gaurunteed
// to end in-order. The scheduler might run as many as it can in parallel,
// only pausing dispatches when there is a memory dependency requiring a
// stall.

namespace csim
{
	struct ScheduleSystemContext {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		Executor executor;
	};

	using ScheduleSystemFn = // (
		std::function<void(ScheduleSystemContext const &)>
	; // )

	struct Schedule { u64 id; };

	struct ScheduleSystemCreateInfo {
		char const * name;
		srat::slice<ScheduleSection const> sections;
		ScheduleSystemFn fn;
	};

	[[nodiscard]]
	auto schedule_create(
		std::source_location loc = std::source_location::current()
	) -> Schedule;

	auto schedule_destroy(Schedule const schedule) -> void;

	// adds a system, returns its index within the schedule
	auto schedule_system_add(
		Schedule const schedule,
		ScheduleSystemCreateInfo const & createInfo
	) -> u32;

	// returns the number of systems in the schedule
	[[nodiscard]]
	auto schedule_system_count(Schedule const schedule) -> u32;

	[[nodiscard]]
	auto schedule_system_name(
		Schedule const schedule,
		u32 const systemIndex
	) -> std::string_view;

	[[nodiscard]]
	auto schedule_system_sections(
		Schedule const schedule,
		u32 const systemIndex
	) -> srat::slice<ScheduleSection const>;

	// returns the indices of earlier systems the system must wait for
	[[nodiscard]]
	auto schedule_system_dependencies(
		Schedule const schedule,
		u32 const systemIndex
	) -> srat::slice<u32 const>;

	struct ScheduleRunInfo {
		Schedule schedule;
		Executor executor;
		entt::registry & registry;
		CalendarTimestamp timestamp;

		bool runInParallel = true;
	};

	// runs every system once, this will block and not return until all systems
	// have completed
	auto schedule_run(ScheduleRunInfo const & runInfo) -> void;

	// time spent in a system since the last reset
	struct ScheduleSystemTime {
		u64 nanoseconds;
		u64 runCount;
	};

	[[nodiscard]]
	auto schedule_system_time(
		Schedule const schedule,
		u32 const systemIndex
	) -> ScheduleSystemTime;

	auto schedule_time_reset(Schedule const schedule) -> void;
}
