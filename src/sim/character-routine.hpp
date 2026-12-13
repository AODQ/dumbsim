#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>
#include <sim/workplace.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character routine
// -----------------------------------------------------------------------------
// characters going to work and to sleep

namespace csim
{
	enum struct JobRole : u8 {
		Worker,
		// opens up, and locks up after
		Manager,
		Clerk,
		Bartender,
		// drives a transit line's vehicles
		TramDriver,
		// takes orders out from a parcel depot
		Courier,
		// works cases out of the police station
		Officer,
		// keeps the town's records at city hall
		CityAdmin,
	};

	struct CharacterComponentJob {
		Workplace workplace;
		// the area of the workplace the character works in
		ZoneRegion desks;
		WorkShift shift;
		JobRole role { JobRole::Worker };
	};

	struct CharactersRoutineInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
	};

	// keeps every worker's agenda filled with the coming week of work and
	//   sleep
	auto characters_routine_plan(
		CharactersRoutineInfo const & routineInfo
	) -> void;

	// starts and ends work and sleep as the agenda calls for them
	auto characters_routine_attend(
		CharactersRoutineInfo const & routineInfo
	) -> void;

	// returns true if the character's shift at work is on now, including one
	//   that started the day before
	[[nodiscard]]
	auto character_on_shift(
		entt::registry const & registry,
		entt::entity const character,
		CalendarTimestamp const now
	) -> bool;

	// adds the routine systems to the schedule
	auto characters_routine_schedule_add(Schedule const schedule) -> void;
}
