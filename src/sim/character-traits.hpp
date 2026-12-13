#pragma once

#include <api/character-traits.hpp>
#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

#include <string>
#include <string_view>

// -----------------------------------------------------------------------------
// -- character traits sampling
// -----------------------------------------------------------------------------
// the plain types are part of the core logic interface

namespace csim
{
	// returns random traits, common ones more often
	[[nodiscard]]
	auto character_traits_sample(SampleStream & stream) -> CharacterTraits;

	// makes the traits more like those of the family
	[[nodiscard]]
	auto character_traits_relate(
		CharacterTraits const & traits,
		CharacterTraits const & family,
		SampleStream & stream
	) -> CharacterTraits;

	// returns what the value is called, such as "tall"
	[[nodiscard]]
	auto character_trait_value_name(
		CharacterTrait const trait,
		u32 const value
	) -> std::string_view;

	// returns the value as said of someone, such as "red hair" or "a blue
	//   top"
	[[nodiscard]]
	auto character_trait_phrase(
		CharacterTrait const trait,
		u32 const value
	) -> std::string;

	// returns how many values the trait has
	[[nodiscard]]
	auto character_trait_value_count(CharacterTrait const trait) -> u32;
}
