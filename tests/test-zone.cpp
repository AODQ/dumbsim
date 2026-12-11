#include <sim/zone.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestAsphalt {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Asphalt,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestBrickWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

static
auto test_zone_create_info(u32v2 const dim) -> csim::ZoneCreateInfo
{
	return csim::ZoneCreateInfo {
		.debugName = "test",
		.worldOrigin = { 0, 0 },
		.level = 0,
		.dim = dim,
		.fill = skTestAsphalt,
	};
}

static
auto test_zone_create(u32v2 const dim) -> csim::Zone
{
	return csim::zone_create(test_zone_create_info(dim));
}

// -----------------------------------------------------------------------------
// -- tile
// -----------------------------------------------------------------------------

TEST_CASE("tile [passable by kind and height]") {
	// arrange
	using enum csim::TileKind;
	using enum csim::TileHeight;
	auto const passable = [](
		csim::TileKind const kind,
		csim::TileHeight const height
	) {
		return csim::tile_passable(
			csim::Tile {
				.kind = kind,
				.material = csim::TileMaterial::Concrete,
				.height = height,
			}
		);
	};

	// check
	CHECK(passable(Floor, Flat));
	CHECK_FALSE(passable(Floor, Waist));
	CHECK_FALSE(passable(Floor, Full));
	CHECK(passable(Door, Full));
	CHECK_FALSE(passable(Wall, Full));
	CHECK_FALSE(passable(Window, Full));
	CHECK_FALSE(csim::tile_passable(csim::skTileOutOfBounds));
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

TEST_CASE("zone [create stores placement]") {
	// arrange
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { -4, 12 },
			.level = 2,
			.dim = { 16u, 8u },
			.fill = skTestAsphalt,
		}
	);

	// check
	REQUIRE(csim::zone_valid(zone));
	CHECK(csim::zone_world_origin(zone) == i32v2 { -4, 12 });
	CHECK(csim::zone_level(zone) == 2);
	CHECK(csim::zone_dim(zone) == u32v2 { 16u, 8u });

	csim::zone_destroy(zone);
}

TEST_CASE("zone [destroyed handle is stale]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 4u, 4u });

	// act
	csim::zone_destroy(zone);

	// check
	CHECK_FALSE(csim::zone_valid(zone));
}

TEST_CASE("zone [reused slot does not revive stale handle]") {
	// arrange
	csim::Zone const first = test_zone_create({ 4u, 4u });
	csim::zone_destroy(first);

	// act
	csim::Zone const second = test_zone_create({ 4u, 4u });

	// check
	CHECK(csim::zone_valid(second));
	CHECK_FALSE(csim::zone_valid(first));
	CHECK(first.id != second.id);

	csim::zone_destroy(second);
}

TEST_CASE("zone [null handle is invalid]") {
	CHECK_FALSE(csim::zone_valid(csim::Zone { 0u }));
}

// -----------------------------------------------------------------------------
// -- tiles
// -----------------------------------------------------------------------------

TEST_CASE("zone [every tile starts as fill]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 5u, 3u });

	// check
	for (i32 y = 0; y < 3; ++y) {
		for (i32 x = 0; x < 5; ++x) {
			CHECK(csim::zone_tile(zone, { x, y }) == skTestAsphalt);
		}
	}

	csim::zone_destroy(zone);
}

TEST_CASE("zone [set tile only changes that tile]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 5u, 3u });

	// act
	csim::zone_tile_set(zone, { 4, 2 }, skTestBrickWall);

	// check
	CHECK(csim::zone_tile(zone, { 4, 2 }) == skTestBrickWall);
	CHECK(csim::zone_tile(zone, { 3, 2 }) == skTestAsphalt);
	CHECK(csim::zone_tile(zone, { 4, 1 }) == skTestAsphalt);
	CHECK(csim::zone_tile(zone, { 0, 0 }) == skTestAsphalt);

	csim::zone_destroy(zone);
}

TEST_CASE("zone [out of bounds reads the sentinel]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 5u, 3u });

	// check
	CHECK_FALSE(csim::zone_contains(zone, { -1, 0 }));
	CHECK_FALSE(csim::zone_contains(zone, { 0, -1 }));
	CHECK_FALSE(csim::zone_contains(zone, { 5, 0 }));
	CHECK_FALSE(csim::zone_contains(zone, { 0, 3 }));
	CHECK(csim::zone_contains(zone, { 4, 2 }));
	CHECK(csim::zone_tile(zone, { -1, 0 }) == csim::skTileOutOfBounds);
	CHECK(csim::zone_tile(zone, { 5, 2 }) == csim::skTileOutOfBounds);

	csim::zone_destroy(zone);
}

TEST_CASE("zone [zones keep separate tiles]") {
	// arrange
	csim::Zone const a = test_zone_create({ 2u, 2u });
	csim::Zone const b = test_zone_create({ 2u, 2u });

	// act
	csim::zone_tile_set(a, { 1, 1 }, skTestBrickWall);

	// check
	CHECK(csim::zone_tile(a, { 1, 1 }) == skTestBrickWall);
	CHECK(csim::zone_tile(b, { 1, 1 }) == skTestAsphalt);

	csim::zone_destroy(a);
	csim::zone_destroy(b);
}

TEST_CASE("zone [local and world positions round trip]") {
	// arrange
	csim::ZoneCreateInfo createInfo = test_zone_create_info({ 8u, 8u });
	createInfo.worldOrigin = { 100, -20 };
	csim::Zone const zone = csim::zone_create(createInfo);

	// check
	CHECK(csim::zone_local_to_world(zone, { 3, 4 }) == i32v2 { 103, -16 });
	CHECK(csim::zone_world_to_local(zone, { 103, -16 }) == i32v2 { 3, 4 });
	CHECK(
		csim::zone_world_to_local(
			zone,
			csim::zone_local_to_world(zone, { -2, 9 })
		)
		== i32v2 { -2, 9 }
	);

	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- links
// -----------------------------------------------------------------------------

TEST_CASE("zone [new zone has no links]") {
	csim::Zone const zone = test_zone_create({ 2u, 2u });
	CHECK(csim::zone_links(zone).empty());
	csim::zone_destroy(zone);
}

TEST_CASE("zone [connect adds a link leaving each zone]") {
	// arrange
	csim::Zone const a = test_zone_create({ 4u, 4u });
	csim::Zone const b = test_zone_create({ 4u, 4u });

	// act
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Door,
			.zoneA = a,
			.positionA = { 1, 3 },
			.zoneB = b,
			.positionB = { 2, 0 },
		}
	);

	// check
	srat::slice<csim::ZoneLink const> const linksA = csim::zone_links(a);
	srat::slice<csim::ZoneLink const> const linksB = csim::zone_links(b);
	REQUIRE(linksA.size() == 1u);
	REQUIRE(linksB.size() == 1u);

	CHECK(linksA[0].kind == csim::ZoneLinkKind::Door);
	CHECK(linksA[0].position == i32v2 { 1, 3 });
	CHECK(linksA[0].target.id == b.id);
	CHECK(linksA[0].targetPosition == i32v2 { 2, 0 });

	CHECK(linksB[0].kind == csim::ZoneLinkKind::Door);
	CHECK(linksB[0].position == i32v2 { 2, 0 });
	CHECK(linksB[0].target.id == a.id);
	CHECK(linksB[0].targetPosition == i32v2 { 1, 3 });

	csim::zone_destroy(a);
	csim::zone_destroy(b);
}

TEST_CASE("zone [edge link crosses to the adjacent world tile]") {
	// arrange
	csim::ZoneCreateInfo createInfoWest = test_zone_create_info({ 4u, 4u });
	createInfoWest.worldOrigin = { 0, 0 };
	csim::ZoneCreateInfo createInfoEast = test_zone_create_info({ 4u, 4u });
	createInfoEast.worldOrigin = { 4, 0 };
	csim::Zone const west = csim::zone_create(createInfoWest);
	csim::Zone const east = csim::zone_create(createInfoEast);

	// act
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Edge,
			.zoneA = west,
			.positionA = { 3, 2 },
			.zoneB = east,
			.positionB = { 0, 2 },
		}
	);

	// check
	csim::ZoneLink const link = csim::zone_links(west)[0];
	i32v2 const src = csim::zone_local_to_world(west, link.position);
	i32v2 const dst = (
		csim::zone_local_to_world(link.target, link.targetPosition)
	);
	CHECK(dst - src == i32v2 { 1, 0 });

	csim::zone_destroy(west);
	csim::zone_destroy(east);
}

TEST_CASE("zone [stairs keep world position across levels]") {
	// arrange
	csim::ZoneCreateInfo createInfoGround = test_zone_create_info({ 8u, 8u });
	createInfoGround.worldOrigin = { 10, 10 };
	createInfoGround.level = 0;
	csim::ZoneCreateInfo createInfoUpper = test_zone_create_info({ 4u, 4u });
	createInfoUpper.worldOrigin = { 12, 12 };
	createInfoUpper.level = 1;
	csim::Zone const ground = csim::zone_create(createInfoGround);
	csim::Zone const upper = csim::zone_create(createInfoUpper);

	// act
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Stairs,
			.zoneA = ground,
			.positionA = { 3, 3 },
			.zoneB = upper,
			.positionB = { 1, 1 },
		}
	);

	// check
	csim::ZoneLink const link = csim::zone_links(ground)[0];
	CHECK(
		csim::zone_local_to_world(ground, link.position)
		== csim::zone_local_to_world(link.target, link.targetPosition)
	);
	CHECK(csim::zone_level(link.target) == 1);

	csim::zone_destroy(ground);
	csim::zone_destroy(upper);
}

TEST_CASE("zone [link passable and see through by kind]") {
	// arrange
	auto const link = [](csim::ZoneLinkKind const kind) {
		return csim::ZoneLink {
			.kind = kind,
			.position = { 0, 0 },
			.target = csim::Zone { 0u },
			.targetPosition = { 0, 0 },
		};
	};

	// check
	CHECK(csim::zone_link_passable(link(csim::ZoneLinkKind::Door)));
	CHECK_FALSE(csim::zone_link_see_through(link(csim::ZoneLinkKind::Door)));

	CHECK_FALSE(csim::zone_link_passable(link(csim::ZoneLinkKind::Window)));
	CHECK(csim::zone_link_see_through(link(csim::ZoneLinkKind::Window)));

	CHECK(csim::zone_link_passable(link(csim::ZoneLinkKind::Stairs)));
	CHECK_FALSE(csim::zone_link_see_through(link(csim::ZoneLinkKind::Stairs)));

	CHECK(csim::zone_link_passable(link(csim::ZoneLinkKind::Edge)));
	CHECK(csim::zone_link_see_through(link(csim::ZoneLinkKind::Edge)));
}

// -----------------------------------------------------------------------------
// -- occupancy
// -----------------------------------------------------------------------------

TEST_CASE("zone [new zone has no occupants]") {
	csim::Zone const zone = test_zone_create({ 3u, 3u });
	for (i32 y = 0; y < 3; ++y) {
		for (i32 x = 0; x < 3; ++x) {
			CHECK(
				csim::zone_occupant(zone, { x, y }) == csim::skOccupantSentinel
			);
		}
	}
	csim::zone_destroy(zone);
}

TEST_CASE("zone [occupy then vacate]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 3u, 3u });
	csim::Occupant const occupant { .entity = 7u };

	// act
	bool const occupied = csim::zone_occupy(zone, { 1, 2 }, occupant);

	// check
	CHECK(occupied);
	CHECK(csim::zone_occupant(zone, { 1, 2 }) == occupant);
	CHECK(csim::zone_occupant(zone, { 2, 1 }) == csim::skOccupantSentinel);

	csim::zone_vacate(zone, { 1, 2 }, occupant);
	CHECK(csim::zone_occupant(zone, { 1, 2 }) == csim::skOccupantSentinel);

	csim::zone_destroy(zone);
}

TEST_CASE("zone [occupied tile can not be taken]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 3u, 3u });
	csim::Occupant const first { .entity = 1u };
	csim::Occupant const second { .entity = 2u };
	REQUIRE(csim::zone_occupy(zone, { 0, 0 }, first));

	// act
	bool const taken = csim::zone_occupy(zone, { 0, 0 }, second);

	// check
	CHECK_FALSE(taken);
	CHECK(csim::zone_occupant(zone, { 0, 0 }) == first);

	csim::zone_vacate(zone, { 0, 0 }, first);
	csim::zone_destroy(zone);
}

TEST_CASE("zone [occupancy out of bounds]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 3u, 3u });
	csim::Occupant const occupant { .entity = 1u };

	// check
	CHECK_FALSE(csim::zone_occupy(zone, { 3, 0 }, occupant));
	CHECK_FALSE(csim::zone_occupy(zone, { 0, -1 }, occupant));
	CHECK(csim::zone_occupant(zone, { -1, -1 }) == csim::skOccupantSentinel);

	csim::zone_destroy(zone);
}

TEST_CASE("zone [occupancy does not change tiles]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 3u, 3u });

	// act
	REQUIRE(csim::zone_occupy(zone, { 1, 1 }, csim::Occupant { .entity = 3u }));

	// check
	CHECK(csim::zone_tile(zone, { 1, 1 }) == skTestAsphalt);

	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- line of sight
// -----------------------------------------------------------------------------

TEST_CASE("tile [see through by kind and height]") {
	auto const seeThrough = [](
		csim::TileKind const kind,
		csim::TileHeight const height
	) {
		return csim::tile_see_through(
			csim::Tile {
				.kind = kind,
				.material = csim::TileMaterial::Concrete,
				.height = height,
			}
		);
	};
	using enum csim::TileKind;
	using enum csim::TileHeight;

	CHECK(seeThrough(Floor, Flat));
	CHECK(seeThrough(Floor, Waist));
	CHECK_FALSE(seeThrough(Floor, Full));
	CHECK_FALSE(seeThrough(Wall, Full));
	CHECK_FALSE(seeThrough(Door, Full));
	CHECK(seeThrough(Window, Full));
}

TEST_CASE("zone [line of sight in an open zone]") {
	csim::Zone const zone = test_zone_create({ 10u, 10u });
	CHECK(csim::zone_line_of_sight(zone, { 0, 0 }, { 9, 9 }));
	CHECK(csim::zone_line_of_sight(zone, { 0, 5 }, { 9, 2 }));
	CHECK(csim::zone_line_of_sight(zone, { 4, 4 }, { 4, 4 }));
	csim::zone_destroy(zone);
}

TEST_CASE("zone [walls block sight and windows don't]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 9u, 3u });
	csim::zone_tile_set(zone, { 4, 0 }, skTestBrickWall);
	csim::zone_tile_set(zone, { 4, 1 }, skTestBrickWall);
	csim::zone_tile_set(
		zone,
		{ 4, 2 },
		csim::Tile {
			.kind = csim::TileKind::Window,
			.material = csim::TileMaterial::Glass,
			.height = csim::TileHeight::Full,
		}
	);

	// check
	CHECK_FALSE(csim::zone_line_of_sight(zone, { 0, 1 }, { 8, 1 }));
	CHECK(csim::zone_line_of_sight(zone, { 0, 2 }, { 8, 2 }));

	csim::zone_destroy(zone);
}

TEST_CASE("zone [line of sight ignores its endpoints]") {
	csim::Zone const zone = test_zone_create({ 5u, 1u });
	csim::zone_tile_set(zone, { 0, 0 }, skTestBrickWall);
	csim::zone_tile_set(zone, { 4, 0 }, skTestBrickWall);
	CHECK(csim::zone_line_of_sight(zone, { 0, 0 }, { 4, 0 }));
	csim::zone_destroy(zone);
}

TEST_CASE("zone [line of sight is symmetric]") {
	// arrange
	// a scatter of walls that a one way line would see past unevenly
	csim::Zone const zone = test_zone_create({ 12u, 12u });
	for (i32 index = 0; index < 12; ++index) {
		csim::zone_tile_set(
			zone,
			{ (index * 5) % 12, (index * 7 + 3) % 12 },
			skTestBrickWall
		);
	}

	// check
	for (i32 a = 0; a < 144; a += 7) {
		for (i32 b = 0; b < 144; b += 5) {
			i32v2 const src { a % 12, a / 12 };
			i32v2 const dst { b % 12, b / 12 };
			CHECK(
				csim::zone_line_of_sight(zone, src, dst)
				== csim::zone_line_of_sight(zone, dst, src)
			);
		}
	}

	csim::zone_destroy(zone);
}
