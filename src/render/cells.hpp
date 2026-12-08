#pragma once

#include <sim/zone.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- cells
// -----------------------------------------------------------------------------
// visual of a zone as a grid of glyph cells

namespace csim
{
	struct RenderCell {
		char32_t glyph;
		ColorRgba8 foreground;
		ColorRgba8 background;
	};

	// a grid of cells, one per tile
	struct RenderCellGrid {
		u32v2 dim;
		// row-major
		std::vector<RenderCell> cells;
	};

	// returns the render cell that represents the tile
	[[nodiscard]]
	auto render_cell_for_tile(Tile const & tile) -> RenderCell;

	struct RenderCellGridComposeInfo {
		Zone zone;
		entt::registry const & registry;
	};

	// fills the grid with the render cells of the zone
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
