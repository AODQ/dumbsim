#pragma once

#include <sim/character-traits.hpp>
#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- character appearance
// -----------------------------------------------------------------------------
// what others can see and hear of a character

namespace csim
{
	struct CharacterAppearance {
		// -- nobody shares these
		u16 face;
		u16 voice;
		// -- which plenty of people do
		CharacterTraits traits;

		auto operator==(CharacterAppearance const &) const -> bool = default;
	};

	struct CharacterComponentAppearance {
		CharacterAppearance value;
	};

	// returns a random appearance
	[[nodiscard]]
	auto character_appearance_sample(
		SampleStream & stream
	) -> CharacterAppearance;
}
