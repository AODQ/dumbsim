#pragma once

#include <sim/sampler.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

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

	struct CharacterComponentName {
		CharacterName value;
	};

	// returns a random name
	[[nodiscard]]
	auto character_name_sample(SampleStream & stream) -> CharacterName;

	// returns the name, or one like it when it is already taken, keeping the
	//   family name where possible
	[[nodiscard]]
	auto character_name_unique(
		CharacterName const name,
		srat::slice<CharacterName const> const taken
	) -> CharacterName;

	// returns the name as shown, such as "Wren Ashdown"
	[[nodiscard]]
	auto character_name_text(CharacterName const name) -> std::string;
}
