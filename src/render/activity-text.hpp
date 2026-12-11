#pragma once

#include <sim/character-activity.hpp>

#include <string_view>

// -----------------------------------------------------------------------------
// -- activity text
// -----------------------------------------------------------------------------
// what a character's activity looks like on screen

namespace csim
{
	// returns a short line describing the activity, empty when idle
	[[nodiscard]]
	auto render_activity_text(
		CharacterActivityKind const kind
	) -> std::string_view;
}
