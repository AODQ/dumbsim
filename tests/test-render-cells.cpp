#include <render/cells.hpp>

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
	csim::RenderCellGrid grid;

	// act
	csim::render_cell_grid_compose(
		grid,
		csim::RenderCellGridComposeInfo {
			.zones = { &zone, 1u },
			.level = 0,
		}
	);

	// check
	CHECK(grid.dim == u32v2 { 4u, 3u });
	CHECK(grid.cells.size() == 12u);
	CHECK(csim::render_cell_grid_at(grid, { 2, 1 }).glyph == U'#');
	CHECK(csim::render_cell_grid_at(grid, { 0, 0 }).glyph == U'.');
	CHECK(csim::render_cell_grid_at(grid, { 3, 2 }).glyph == U'.');

	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- floors
// -----------------------------------------------------------------------------

// a ground floor with a small walled floor over part of it, listed highest
//   first
struct TestFloors {
	srat::array<csim::Zone, 2> zones;
	csim::RenderCellGrid grid;
};

static
auto test_floors_create(TestFloors & floors) -> void
{
	floors.zones[0] = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "upstairs",
			.worldOrigin = { 2, 3 },
			.level = 1,
			.dim = { 2u, 2u },
			.fill = skTestWall,
		}
	);
	floors.zones[1] = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "ground",
			.worldOrigin = { -1, 2 },
			.level = 0,
			.dim = { 6u, 4u },
			.fill = skTestFloor,
		}
	);
}

static
auto test_floors_destroy(TestFloors & floors) -> void
{
	for (csim::Zone const zone : floors.zones) { csim::zone_destroy(zone); }
}

static
auto test_floors_compose(TestFloors & floors, i32 const level) -> void
{
	csim::render_cell_grid_compose(
		floors.grid,
		csim::RenderCellGridComposeInfo {
			.zones = { floors.zones.ptr(), floors.zones.size() },
			.level = level,
		}
	);
}

TEST_CASE("render cells [floors above the one viewed are hidden]") {
	// arrange
	TestFloors floors;
	test_floors_create(floors);

	// act
	test_floors_compose(floors, 0);

	// check
	csim::RenderCell const open = (
		csim::render_cell_grid_at(floors.grid, { 0, 0 })
	);
	CHECK(open.glyph == U'.');
	CHECK(open.foreground.a == 255u);
	CHECK(csim::render_cell_grid_at(floors.grid, { 3, 1 }).glyph == U'.');
	CHECK(csim::render_cell_grid_at(floors.grid, { 4, 2 }).glyph == U'.');

	test_floors_destroy(floors);
}

TEST_CASE("render cells [floors below the one viewed are faded]") {
	// arrange
	TestFloors floors;
	test_floors_create(floors);

	// act
	test_floors_compose(floors, 1);

	// check
	// -- the upper floor covers the ground under it
	csim::RenderCell const upstairs = (
		csim::render_cell_grid_at(floors.grid, { 3, 1 })
	);
	CHECK(upstairs.glyph == U'#');
	CHECK(upstairs.background.a == 255u);

	// -- the ground shows faded around it
	csim::RenderCell const open = (
		csim::render_cell_grid_at(floors.grid, { 0, 0 })
	);
	CHECK(open.glyph == U'.');
	CHECK(open.foreground.a < 255u);
	CHECK(open.foreground.a > 0u);
	CHECK(open.background.a < 255u);

	test_floors_destroy(floors);
}

TEST_CASE("render cells [the grid keeps its size on every floor]") {
	TestFloors floors;
	test_floors_create(floors);
	for (i32 const level : { 0, 1 }) {
		test_floors_compose(floors, level);
		CHECK(floors.grid.worldOrigin == i32v2 { -1, 2 });
		CHECK(floors.grid.dim == u32v2 { 6u, 4u });
	}
	test_floors_destroy(floors);
}
