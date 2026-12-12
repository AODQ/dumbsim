#pragma once

#include <sim/character-action.hpp>

#include <entt/entt.hpp>

#include <string>
#include <string_view>

// -----------------------------------------------------------------------------
// -- activity text
// -----------------------------------------------------------------------------
// what a character's actions look like on screen

namespace csim
{
	// returns a short line describing the action
	[[nodiscard]]
	auto render_action_text(CharacterActionKind const kind) -> std::string_view;

	// returns a line for each thing the character is doing, the main one
	//   first, separated by new lines, empty when nothing
	[[nodiscard]]
	auto render_character_actions_text(
		entt::registry const & registry,
		entt::entity const character
	) -> std::string;
}
