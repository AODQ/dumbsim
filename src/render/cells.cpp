#include <render/cells.hpp>

#include <sim/character.hpp>
#include <sim/sampler.hpp>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplRenderCellColors {
	ColorRgba8 foreground;
	ColorRgba8 background;
};

static constexpr ColorRgba8 skImplRenderCellCharacterBlocked {
	150, 30, 30, 255
};

// returns a bright color unique to the character, the same every frame
static
auto impl_render_cell_character_color(
	entt::entity const character
) -> ColorRgba8
{
	// -- hue from the id, fixed saturation and value
	u64 const hash = csim::hash_u64(entt::to_integral(character));
	u32 const hue = static_cast<u32>(hash % 1536u);
	u32 const sector = hue / 256u;
	u8 const rising = static_cast<u8>(hue % 256u);
	u8 const falling = static_cast<u8>(255u - rising);

	// -- hue to rgb, lifted so dark hues stay readable
	ColorRgba8 const pure = [&]() -> ColorRgba8 {
		switch (sector) {
			case 0u: return { 255, rising, 0, 255 };
			case 1u: return { falling, 255, 0, 255 };
			case 2u: return { 0, 255, rising, 255 };
			case 3u: return { 0, falling, 255, 255 };
			case 4u: return { rising, 0, 255, 255 };
			default: return { 255, 0, falling, 255 };
		}
	}();
	auto const lift = [](u8 const channel) {
		return static_cast<u8>(80u + channel * 175u / 255u);
	};
	return { lift(pure.r), lift(pure.g), lift(pure.b), 255 };
}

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
		case csim::TileMaterial::Glass:
			return { { 150, 200, 230, 255 }, { 40, 60, 80, 255 } };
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
				case csim::TileHeight::Flat: return U'.';
				case csim::TileHeight::Waist: return U'=';
				case csim::TileHeight::Full: return U'#';
			}
			return U'?';
		}
		case csim::TileKind::Wall: return U'#';
		case csim::TileKind::Door: return U'+';
		case csim::TileKind::Window: return U'"';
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

auto csim::render_cell_grid_compose(
	RenderCellGrid & grid,
	RenderCellGridComposeInfo const & composeInfo
) -> void
{
	// -- tiles
	u32v2 const dim = zone_dim(composeInfo.zone);
	grid.dim = dim;
	grid.cells.resize(static_cast<usize>(dim.x) * dim.y);
	for (i32 y = 0; y < static_cast<i32>(dim.y); ++y) {
		for (i32 x = 0; x < static_cast<i32>(dim.x); ++x) {
			i32v2 const position { x, y };
			grid.cells[impl_render_cell_index(grid, position)] = (
				render_cell_for_tile(zone_tile(composeInfo.zone, position))
			);
		}
	}

	// -- characters within the zone
	auto const view = (
		composeInfo.registry.view<
			CharacterComponentPosition const,
			CharacterComponentMovement const
		>()
	);
	for (auto const [character, position, movement] : view.each()) {
		if (position.value.zone.id != composeInfo.zone.id) { continue; }
		RenderCell & cell = (
			grid.cells[impl_render_cell_index(grid, position.value.position)]
		);
		cell.glyph = U'@';
		cell.foreground = impl_render_cell_character_color(character);
		if (movement.blockedTicks > 0u) {
			cell.background = skImplRenderCellCharacterBlocked;
		}
	}
}

auto csim::render_cell_grid_at(
	RenderCellGrid const & grid,
	i32v2 const position
) -> RenderCell
{
	return grid.cells[impl_render_cell_index(grid, position)];
}
