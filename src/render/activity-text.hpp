#pragma once

#include <sim/character-activity.hpp>

#include <entt/entt.hpp>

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

	// returns a short line for what the character is doing, from its activity
	//   or else from the step of a crime it is on, empty when nothing
	[[nodiscard]]
	auto render_character_text(
		entt::registry const & registry,
		entt::entity const character
	) -> std::string_view;
}
