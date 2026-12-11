#pragma once

#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- cells
// -----------------------------------------------------------------------------
// visual of the world as a grid of glyph cells

namespace csim
{
	struct RenderCell {
		char32_t glyph;
		ColorRgba8 foreground;
		ColorRgba8 background;
	};

	// a grid of cells, one per tile
	struct RenderCellGrid {
		// world position of the first cell
		i32v2 worldOrigin;
		u32v2 dim;
		// row-major
		std::vector<RenderCell> cells;
		// level of the floor seen in each cell, INT32_MIN where there is none
		std::vector<i32> levels;
	};

	// returns the render cell that represents the tile
	[[nodiscard]]
	auto render_cell_for_tile(Tile const & tile) -> RenderCell;

	// returns the color as seen from a number of floors above it
	[[nodiscard]]
	auto render_cell_fade(
		ColorRgba8 const color,
		i32 const depth
	) -> ColorRgba8;

	struct RenderCellGridComposeInfo {
		srat::slice<Zone const> zones;
		// level of the floor being viewed
		i32 level;
	};

	// fills the grid with the viewed floor, over faded floors below it
	// the grid spans every zone, so it keeps its size on every floor
	auto render_cell_grid_compose(
		RenderCellGrid & grid,
		RenderCellGridComposeInfo const & composeInfo
	) -> void;

	// returns the cell at the position
	// should not be called for positions outside of the grid
	[[nodiscard]]
	auto render_cell_grid_at(
		RenderCellGrid const & grid,
		i32v2 const position
	) -> RenderCell;
}
