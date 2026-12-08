#include <render/cells.hpp>

#include <sim/character.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

static
auto test_colors_equal(ColorRgba8 const a, ColorRgba8 const b) -> bool
{
	return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static
auto test_zone_create(u32v2 const dim) -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = dim,
			.fill = skTestFloor,
		}
	);
}

// -----------------------------------------------------------------------------
// -- tiles
// -----------------------------------------------------------------------------

TEST_CASE("render cells [tile glyphs by shape]") {
	auto const glyph = [](
		csim::TileKind const kind,
		csim::TileHeight const height
	) {
		return csim::render_cell_for_tile(
			csim::Tile {
				.kind = kind,
				.material = csim::TileMaterial::Concrete,
				.height = height,
			}
		).glyph;
	};
	using enum csim::TileKind;
	using enum csim::TileHeight;

	CHECK(glyph(Floor, Flat) == U'.');
	CHECK(glyph(Floor, Waist) == U'=');
	CHECK(glyph(Wall, Full) == U'#');
	CHECK(glyph(Door, Full) == U'+');
	CHECK(glyph(Window, Full) == U'"');
}

TEST_CASE("render cells [materials have distinct backgrounds]") {
	auto const background = [](csim::TileMaterial const material) {
		return csim::render_cell_for_tile(
			csim::Tile {
				.kind = csim::TileKind::Floor,
				.material = material,
				.height = csim::TileHeight::Flat,
			}
		).background;
	};
	CHECK_FALSE(
		test_colors_equal(
			background(csim::TileMaterial::Asphalt),
			background(csim::TileMaterial::Concrete)
		)
	);
	CHECK_FALSE(
		test_colors_equal(
			background(csim::TileMaterial::Wood),
			background(csim::TileMaterial::Brick)
		)
	);
}

// -----------------------------------------------------------------------------
// -- grid
// -----------------------------------------------------------------------------

TEST_CASE("render cells [grid matches the zone's tiles]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 4u, 3u });
	csim::zone_tile_set(zone, { 2, 1 }, skTestWall);
	entt::registry registry;
	csim::RenderCellGrid grid;

	// act
	csim::render_cell_grid_compose(
		grid,
		csim::RenderCellGridComposeInfo { .zone = zone, .registry = registry }
	);

	// check
	CHECK(grid.dim == u32v2 { 4u, 3u });
	CHECK(grid.cells.size() == 12u);
	CHECK(csim::render_cell_grid_at(grid, { 2, 1 }).glyph == U'#');
	CHECK(csim::render_cell_grid_at(grid, { 0, 0 }).glyph == U'.');
	CHECK(csim::render_cell_grid_at(grid, { 3, 2 }).glyph == U'.');

	csim::zone_destroy(zone);
}

TEST_CASE("render cells [characters draw over their tile]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 4u, 3u });
	csim::Zone const other = test_zone_create({ 4u, 3u });
	entt::registry registry;
	entt::entity const here = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = { 1, 2 } },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	entt::entity const elsewhere = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = other, .position = { 3, 0 } },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	csim::RenderCellGrid grid;

	// act
	csim::render_cell_grid_compose(
		grid,
		csim::RenderCellGridComposeInfo { .zone = zone, .registry = registry }
	);

	// check
	csim::RenderCell const cell = csim::render_cell_grid_at(grid, { 1, 2 });
	CHECK(cell.glyph == U'@');
	CHECK(
		test_colors_equal(
			cell.background,
			csim::render_cell_for_tile(skTestFloor).background
		)
	);
	CHECK(csim::render_cell_grid_at(grid, { 3, 0 }).glyph == U'.');

	csim::character_destroy(registry, here);
	csim::character_destroy(registry, elsewhere);
	csim::zone_destroy(zone);
	csim::zone_destroy(other);
}

TEST_CASE("render cells [blocked characters are tinted]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 4u, 3u });
	entt::registry registry;
	entt::entity const moving = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = { 0, 0 } },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	entt::entity const blocked = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = { 2, 0 } },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	registry.get<csim::CharacterComponentMovement>(blocked).blockedTicks = 3u;
	csim::RenderCellGrid grid;

	// act
	csim::render_cell_grid_compose(
		grid,
		csim::RenderCellGridComposeInfo { .zone = zone, .registry = registry }
	);

	// check
	csim::RenderCell const movingCell = (
		csim::render_cell_grid_at(grid, { 0, 0 })
	);
	csim::RenderCell const blockedCell = (
		csim::render_cell_grid_at(grid, { 2, 0 })
	);
	CHECK_FALSE(
		test_colors_equal(movingCell.background, blockedCell.background)
	);
	CHECK_FALSE(
		test_colors_equal(movingCell.foreground, blockedCell.foreground)
	);

	csim::character_destroy(registry, moving);
	csim::character_destroy(registry, blocked);
	csim::zone_destroy(zone);
}
