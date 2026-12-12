#pragma once

#include <sim/zone.hpp>

#include <viewport/viewport.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- play
// -----------------------------------------------------------------------------
// turns the simulation into what the viewport draws, in meters with y up

namespace csim
{
	// height of a floor, in meters
	static constexpr f32 skPlayLevelHeight = 2.6f;

	// returns where and how the character is drawn
	[[nodiscard]]
	auto play_actor_compose(
		entt::registry const & registry,
		entt::entity const character,
		f32 const tickFraction
	) -> ViewportActor;

	// returns boxes for the tiles of the zones, which should not move
	[[nodiscard]]
	auto play_boxes_compose(
		srat::slice<Zone const> const zones
	) -> std::vector<ViewportBox>;

	// returns a box for each car of each vehicle out on a line
	[[nodiscard]]
	auto play_bodies_compose(
		f32 const tickFraction
	) -> std::vector<ViewportBody>;

	// returns one actor per character, partway through its last tick from 0
	//   at the start to 1 at the end
	[[nodiscard]]
	auto play_actors_compose(
		entt::registry const & registry,
		f32 const tickFraction
	) -> std::vector<ViewportActor>;
}
