#pragma once

#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

#include <bit>
#include <string_view>

// -----------------------------------------------------------------------------
// -- character traits
// -----------------------------------------------------------------------------
// what there is to tell people by, three bits for each, where zero is unknown

namespace csim
{
	// in the order they are noticed
	enum struct CharacterTrait : u8 {
		// -- from far away
		Height,
		Weight,
		Posture,
		Age,
		Skin,
		// -- from the front
		Hat,
		HairColor,
		Top,
		Bottom,
		HairLength,
		Style,
		// -- close up
		Scar,
		Glasses,
		Beard,
		FaceShape,
		Nose,
		Eyes,
		// -- by ear
		Pitch,
		Accent,
	};

	static constexpr u32 skCharacterTraitCount = 19u;

	enum struct CharacterTraitGroup : u8 {
		Body,
		Clothes,
		Face,
		Voice,
	};

	[[nodiscard]] constexpr
	auto character_trait_group(
		CharacterTrait const trait
	) -> CharacterTraitGroup
	{
		if (trait <= CharacterTrait::Skin) { return CharacterTraitGroup::Body; }
		if (trait <= CharacterTrait::Style) {
			return CharacterTraitGroup::Clothes;
		}
		if (trait <= CharacterTrait::Eyes) { return CharacterTraitGroup::Face; }
		return CharacterTraitGroup::Voice;
	}

	struct CharacterTraits {
		u64 bits { 0u };

		// returns 0 when unknown
		[[nodiscard]] constexpr
		auto get(CharacterTrait const trait) const -> u32
		{
			return static_cast<u32>(bits >> shift(trait)) & 7u;
		}

		constexpr
		auto set(CharacterTrait const trait, u32 const value) -> void
		{
			bits &= ~(u64 { 7u } << shift(trait));
			bits |= u64 { value & 7u } << shift(trait);
		}

		// returns every bit of the traits that are known
		[[nodiscard]] constexpr
		auto known() const -> u64
		{
			// first bit of every trait
			u64 const firsts = 0x1249249249249249u;
			return ((bits | bits >> 1u | bits >> 2u) & firsts) * 7u;
		}

		[[nodiscard]] constexpr
		auto count() const -> u32
		{
			return static_cast<u32>(std::popcount(known())) / 3u;
		}

		// returns how many traits are known of both
		[[nodiscard]] constexpr
		auto shared(CharacterTraits const & other) const -> u32
		{
			u64 const both = known() & other.known();
			return static_cast<u32>(std::popcount(both)) / 3u;
		}

		// returns true unless a trait known of both differs
		[[nodiscard]] constexpr
		auto agrees(CharacterTraits const & other) const -> bool
		{
			return ((bits ^ other.bits) & known() & other.known()) == 0u;
		}

		// takes on what is known of the other
		constexpr
		auto learn(CharacterTraits const & other) -> void
		{
			u64 const news = other.known();
			bits = (bits & ~news) | (other.bits & news);
		}

		// returns the traits within the bits only
		[[nodiscard]] constexpr
		auto within(u64 const mask) const -> CharacterTraits
		{
			return { bits & mask };
		}

		auto operator<=>(CharacterTraits const &) const = default;

	private:
		[[nodiscard]] static constexpr
		auto shift(CharacterTrait const trait) -> u32
		{
			return static_cast<u32>(trait) * 3u;
		}
	};

	// returns every bit of the traits of the group
	[[nodiscard]] constexpr
	auto character_trait_group_bits(CharacterTraitGroup const group) -> u64
	{
		u64 bits = 0u;
		for (u32 index = 0u; index < skCharacterTraitCount; ++index) {
			auto const trait = static_cast<CharacterTrait>(index);
			if (character_trait_group(trait) != group) { continue; }
			bits |= u64 { 7u } << (index * 3u);
		}
		return bits;
	}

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

	// returns how many values the trait has
	[[nodiscard]]
	auto character_trait_value_count(CharacterTrait const trait) -> u32;
}
