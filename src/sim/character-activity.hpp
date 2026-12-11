#pragma once

#include <sim/calendar.hpp>

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- character activity
// -----------------------------------------------------------------------------
// what a character is busy doing in place

namespace csim
{
	enum struct CharacterActivityKind : u8 {
		Idle,
		Eating,
		Shopping,
		Working,
		Sleeping,
		// from drinking, wherever it happens to be
		PassedOut,
		Robbing,
	};

	// returns true if it can't see, hear or do anything
	[[nodiscard]] constexpr
	auto character_activity_unconscious(
		CharacterActivityKind const kind
	) -> bool
	{
		return (
			kind == CharacterActivityKind::Sleeping
			|| kind == CharacterActivityKind::PassedOut
		);
	}

	struct CharacterComponentActivity {
		CharacterActivityKind kind;
		// when the activity is done, unused while idle
		CalendarTimestamp until;
	};
}
