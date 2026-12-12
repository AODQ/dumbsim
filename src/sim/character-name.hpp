#pragma once

#include <api/character-name.hpp>
#include <sim/sampler.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <string>

// -----------------------------------------------------------------------------
// -- character name
// -----------------------------------------------------------------------------

namespace csim
{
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
}
