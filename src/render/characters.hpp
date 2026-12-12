#pragma once

#include <render/cells.hpp>

#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- characters
// -----------------------------------------------------------------------------
// visual of characters, moving smoothly over the cells

namespace csim
{
	// where a character appears to be
	struct RenderCharacterPlace {
		Zone zone;
		// in world tiles
		f32v2 world;
	};

	// returns where the character is partway through its last tick, from 0 at
	//   the start to 1 at the end
	[[nodiscard]]
	auto render_character_place(
		entt::registry const & registry,
		entt::entity const character,
		f32 const tickFraction
	) -> RenderCharacterPlace;

	// returns the direction the character appears to face partway through its
	//   last tick, of any length, or zero when it faces nothing
	[[nodiscard]]
	auto render_character_facing(
		entt::registry const & registry,
		entt::entity const character,
		f32 const tickFraction
	) -> f32v2;

	// returns a bright color unique to the character, the same every frame
	[[nodiscard]]
	auto render_character_color(entt::entity const character) -> ColorRgba8;

	// returns the angle turned part of the way to another, the short way
	//   round, in radians
	[[nodiscard]]
	auto render_angle_turn(
		f32 const from,
		f32 const to,
		f32 const fraction
	) -> f32;

	struct RenderCharacter {
		entt::entity entity;
		// top left corner within the grid, in cells
		f32v2 cell;
		char32_t glyph;
		ColorRgba8 foreground;
		ColorRgba8 background;
	};

	struct RenderCharactersComposeInfo {
		RenderCellGrid const & grid;
		srat::slice<Zone const> zones;
		// level of the floor being viewed
		i32 level;
		entt::registry const & registry;
		// how far through the last tick to show, from 0 to 1
		f32 tickFraction;
	};

	// returns every character that can be seen from the viewed floor
	[[nodiscard]]
	auto render_characters_compose(
		RenderCharactersComposeInfo const & composeInfo
	) -> std::vector<RenderCharacter>;
}
