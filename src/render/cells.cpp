#include <render/cells.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplRenderCellColors {
	ColorRgba8 foreground;
	ColorRgba8 background;
};

static constexpr ColorRgba8 skImplRenderCellStairs { 240, 220, 120, 255 };

// returns the colors of a material
static
auto impl_render_cell_material_colors(
	csim::TileMaterial const material
) -> ImplRenderCellColors
{
	switch (material) {
		case csim::TileMaterial::Asphalt:
			return { { 70, 70, 78, 255 }, { 28, 28, 32, 255 } };
		case csim::TileMaterial::Concrete:
			return { { 125, 125, 125, 255 }, { 52, 52, 56, 255 } };
		case csim::TileMaterial::Wood:
			return { { 140, 110, 80, 255 }, { 42, 34, 26, 255 } };
		case csim::TileMaterial::Brick:
			return { { 190, 110, 90, 255 }, { 90, 50, 40, 255 } };
		case csim::TileMaterial::Crosswalk:
			return { { 210, 210, 210, 255 }, { 58, 58, 64, 255 } };
		case csim::TileMaterial::Grass:
			return { { 90, 140, 80, 255 }, { 30, 52, 30, 255 } };
		case csim::TileMaterial::Glass:
			return { { 150, 200, 230, 255 }, { 40, 60, 80, 255 } };
		case csim::TileMaterial::Lawn:
			return { { 110, 165, 90, 255 }, { 36, 64, 34, 255 } };
		case csim::TileMaterial::Hedge:
			return { { 60, 120, 60, 255 }, { 20, 44, 22, 255 } };
		case csim::TileMaterial::Chainlink:
			return { { 170, 175, 180, 255 }, { 40, 44, 48, 255 } };
		case csim::TileMaterial::Soil:
			return { { 140, 105, 70, 255 }, { 50, 36, 24, 255 } };
		case csim::TileMaterial::Water:
			return { { 90, 150, 220, 255 }, { 20, 40, 80, 255 } };
		case csim::TileMaterial::Parking:
			return { { 85, 85, 92, 255 }, { 34, 34, 38, 255 } };
		case csim::TileMaterial::Plaster:
			return { { 225, 215, 190, 255 }, { 86, 80, 68, 255 } };
		case csim::TileMaterial::Stone:
			return { { 170, 170, 160, 255 }, { 70, 70, 66, 255 } };
		case csim::TileMaterial::Steel:
			return { { 140, 160, 185, 255 }, { 44, 52, 64, 255 } };
		case csim::TileMaterial::Carpet:
			return { { 120, 120, 165, 255 }, { 40, 40, 60, 255 } };
		case csim::TileMaterial::Tiles:
			return { { 190, 200, 195, 255 }, { 58, 64, 62, 255 } };
	}
	return { { 255, 0, 255, 255 }, { 0, 0, 0, 255 } };
}

// returns the glyph of a tile's shape
static
auto impl_render_cell_tile_glyph(csim::Tile const & tile) -> char32_t
{
	switch (tile.kind) {
		case csim::TileKind::Floor: {
			switch (tile.height) {
				case csim::TileHeight::Flat: {
					bool const crosswalk = (
						tile.material == csim::TileMaterial::Crosswalk
					);
					return crosswalk ? U'|' : U'.';
				}
				case csim::TileHeight::Waist: return U'=';
				case csim::TileHeight::Full: return U'#';
			}
			return U'?';
		}
		case csim::TileKind::Wall: {
			switch (tile.material) {
				case csim::TileMaterial::Hedge: return U'&';
				case csim::TileMaterial::Chainlink: return U'x';
				case csim::TileMaterial::Water: return U'~';
				default: break;
			}
			return tile.height == csim::TileHeight::Full ? U'#' : U'-';
		}
		case csim::TileKind::Door: return U'+';
		case csim::TileKind::Window: return U'"';
		case csim::TileKind::Gap: return U' ';
	}
	return U'?';
}

static
auto impl_render_cell_index(
	csim::RenderCellGrid const & grid,
	i32v2 const position
) -> usize
{
	SRAT_ASSERT(position.x >= 0 && position.y >= 0);
	SRAT_ASSERT(static_cast<u32>(position.x) < grid.dim.x);
	SRAT_ASSERT(static_cast<u32>(position.y) < grid.dim.y);
	return (
		static_cast<usize>(position.y) * grid.dim.x
		+ static_cast<usize>(position.x)
	);
}

// a cell nothing is in
static constexpr csim::RenderCell skImplRenderCellEmpty {
	.glyph = U' ',
	.foreground = { 0, 0, 0, 0 },
	.background = { 0, 0, 0, 0 },
};

// most times a floor's opacity is halved, so deep floors stay visible
static constexpr i32 skImplRenderCellFadeMax = 2;

// places the grid over every zone, with nothing in it
static
auto impl_render_cell_grid_reset(
	csim::RenderCellGrid & grid,
	srat::slice<csim::Zone const> const zones
) -> void
{
	// -- bounds of every zone
	i32v2 min { INT32_MAX, INT32_MAX };
	i32v2 max { INT32_MIN, INT32_MIN };
	for (csim::Zone const zone : zones) {
		i32v2 const origin = csim::zone_world_origin(zone);
		u32v2 const dim = csim::zone_dim(zone);
		min.x = std::min(min.x, origin.x);
		min.y = std::min(min.y, origin.y);
		max.x = std::max(max.x, origin.x + static_cast<i32>(dim.x));
		max.y = std::max(max.y, origin.y + static_cast<i32>(dim.y));
	}

	// -- empty cells
	grid.worldOrigin = min;
	grid.dim = {
		static_cast<u32>(max.x - min.x),
		static_cast<u32>(max.y - min.y),
	};
	grid.cells.assign(
		static_cast<usize>(grid.dim.x) * grid.dim.y,
		skImplRenderCellEmpty
	);
	grid.levels.assign(grid.cells.size(), INT32_MIN);
}

// draws a zone's tiles and stairs over what is in the grid, faded by how
//   many floors below the viewed one it is
static
auto impl_render_cell_zone_draw(
	csim::RenderCellGrid & grid,
	csim::Zone const zone,
	i32 const depth
) -> void
{
	auto const cellAt = [&](i32v2 const position) -> csim::RenderCell & {
		i32v2 const world = csim::zone_local_to_world(zone, position);
		return grid.cells[
			impl_render_cell_index(grid, world - grid.worldOrigin)
		];
	};
	i32 const width = static_cast<i32>(csim::zone_dim(zone).x);
	i32 const height = static_cast<i32>(csim::zone_dim(zone).y);

	// -- tiles
	i32v2 const corner = csim::zone_world_origin(zone) - grid.worldOrigin;
	for (i32 y = 0; y < height; ++y) {
		for (i32 x = 0; x < width; ++x) {
			// what is below shows through gaps
			csim::Tile const tile = csim::zone_tile(zone, { x, y });
			if (tile.kind == csim::TileKind::Gap) { continue; }
			grid.levels[impl_render_cell_index(grid, corner + i32v2 { x, y })] = (
				csim::zone_level(zone)
			);
			cellAt({ x, y }) = (
				csim::render_cell_for_tile(tile)
			);
		}
	}

	// -- stairs, by whether they lead up, down or both
	i32 const level = csim::zone_level(zone);
	for (csim::ZoneLink const & link : csim::zone_links(zone)) {
		if (link.kind != csim::ZoneLinkKind::Stairs) { continue; }
		csim::RenderCell & cell = cellAt(link.position);
		bool const up = csim::zone_level(link.target) > level;
		char32_t const glyph = up ? U'>' : U'<';
		bool const both = (
			(cell.glyph == U'>' || cell.glyph == U'<') && cell.glyph != glyph
		);
		cell.glyph = both ? U'=' : glyph;
		cell.foreground = skImplRenderCellStairs;
	}

	// -- fade
	if (depth == 0) { return; }
	for (i32 y = 0; y < height; ++y) {
		for (i32 x = 0; x < width; ++x) {
			csim::Tile const tile = csim::zone_tile(zone, { x, y });
			if (tile.kind == csim::TileKind::Gap) { continue; }
			csim::RenderCell & cell = cellAt({ x, y });
			cell.foreground = csim::render_cell_fade(cell.foreground, depth);
			cell.background = csim::render_cell_fade(cell.background, depth);
		}
	}
}

// -----------------------------------------------------------------------------
// -- cells
// -----------------------------------------------------------------------------

auto csim::render_cell_for_tile(Tile const & tile) -> RenderCell
{
	ImplRenderCellColors const colors = (
		impl_render_cell_material_colors(tile.material)
	);
	return RenderCell {
		.glyph = impl_render_cell_tile_glyph(tile),
		.foreground = colors.foreground,
		.background = colors.background,
	};
}

auto csim::render_cell_fade(
	ColorRgba8 const color,
	i32 const depth
) -> ColorRgba8
{
	i32 const halvings = std::min(depth, skImplRenderCellFadeMax);
	return { color.r, color.g, color.b, static_cast<u8>(color.a >> halvings) };
}

auto csim::render_cell_grid_compose(
	RenderCellGrid & grid,
	RenderCellGridComposeInfo const & composeInfo
) -> void
{
	SRAT_ASSERT(composeInfo.zones.size() > 0u);
	impl_render_cell_grid_reset(grid, composeInfo.zones);

	// -- lowest floor first, so higher ones draw over it
	std::vector<Zone> zones(
		composeInfo.zones.begin(),
		composeInfo.zones.end()
	);
	std::ranges::stable_sort(
		zones,
		{},
		[](Zone const zone) { return zone_level(zone); }
	);
	for (Zone const zone : zones) {
		i32 const depth = composeInfo.level - zone_level(zone);
		if (depth < 0) { break; }
		impl_render_cell_zone_draw(grid, zone, depth);
	}
}

auto csim::render_cell_grid_at(
	RenderCellGrid const & grid,
	i32v2 const position
) -> RenderCell
{
	return grid.cells[impl_render_cell_index(grid, position)];
}
