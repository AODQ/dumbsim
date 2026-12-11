#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character facing
// -----------------------------------------------------------------------------
// the way a character is turned

namespace csim
{
	struct CharacterComponentFacing {
		// towards what the character faces, at any angle and any length
		// zero when the character hasn't faced anything yet
		i32v2 direction;
	};

	struct CharactersFaceInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
	};

	// turns every character towards what it is paying attention to
	auto characters_face(CharactersFaceInfo const & faceInfo) -> void;

	// adds the facing system to the schedule
	auto characters_facing_schedule_add(Schedule const schedule) -> void;
}
