#pragma once

#include <srat/core-types.hpp>

#include <compare>

#include <string>

// -----------------------------------------------------------------------------
// -- character name
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharacterName {
		u16 given;
		u16 family;

		auto operator<=>(CharacterName const &) const = default;
	};

	// how many given and family names there are to pick from
	[[nodiscard]]
	auto character_name_given_count() -> u32;

	[[nodiscard]]
	auto character_name_family_count() -> u32;

	// returns the name as shown, such as "Wren Ashdown"
	[[nodiscard]]
	auto character_name_text(CharacterName const name) -> std::string;
}
