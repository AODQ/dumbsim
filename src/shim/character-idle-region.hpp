#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- shim character idle region
// -----------------------------------------------------------------------------
// REVIEW SHIM replaced by residences and the plan layers

namespace csim::shim
{
	// REVIEW the region a character waits in when its agenda is empty
	struct CharacterComponentIdleRegion {
		ZoneRegion region;
	};

	struct CharactersIdleReturnInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// REVIEW sends every character without an agenda entry in progress to
	// REVIEW its idle region
	auto characters_idle_return(
		CharactersIdleReturnInfo const & returnInfo
	) -> void;

	// REVIEW adds the idle systems to the schedule, after the agenda systems
	auto characters_idle_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
