#pragma once

#include <sim/lore.hpp>
#include <sim/person.hpp>

#include <functional>
#include <string>
#include <string_view>

// -----------------------------------------------------------------------------
// -- lore text
// -----------------------------------------------------------------------------
// what the chronicle looks like on screen

namespace csim
{
	// returns what a person is called on screen
	using RenderLoreName = std::function<std::string(PersonId)>;

	// returns the day as "Y-3 M2 D14", counting years from the world's start
	[[nodiscard]]
	auto render_lore_day_text(LoreDay const day) -> std::string;

	// returns what happened, such as "Bram lied to Wren about Isolde"
	[[nodiscard]]
	auto render_lore_entry_text(
		LoreEntry const & entry,
		RenderLoreName const & name
	) -> std::string;

	// returns what the theme is called, such as "betrayed"
	[[nodiscard]]
	auto render_lore_theme_text(LoreTheme const theme) -> std::string_view;

	// returns the person's past in a line, such as "married to Bram for 3
	//   years; cheated on twice (once without knowing); left once"
	[[nodiscard]]
	auto render_lore_summary_text(
		PersonId const person,
		LoreDay const now,
		RenderLoreName const & name
	) -> std::string;
}
