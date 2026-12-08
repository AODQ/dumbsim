#include <sim/zone-region.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

static
auto test_zone_create() -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 10u, 10u },
			.fill = skTestFloor,
		}
	);
}

static
auto test_region_create(
	csim::Zone const zone,
	i32bbox2 const bounds
) -> csim::ZoneRegion
{
	srat::array<csim::ZoneRegionTag, 1> const tags {{
		csim::ZoneRegionTag::Meeting,
	}};
	return csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "tavern",
			.zone = zone,
			.bounds = bounds,
			.tags = { tags.ptr(), tags.size() },
		}
	);
}

static
auto test_stream(u64 const tag) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = 0u,
			.tag = tag,
		}
	);
}

// -----------------------------------------------------------------------------
// -- region
// -----------------------------------------------------------------------------

TEST_CASE("zone region [stores its name, zone, bounds and tags]") {
	// arrange
	csim::Zone const zone = test_zone_create();

	// act
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 2, 3 }, { 5, 6 } })
	);

	// check
	CHECK(csim::zone_region_valid(region));
	CHECK(csim::zone_region_name(region) == "tavern");
	CHECK(csim::zone_region_zone(region).id == zone.id);
	CHECK(csim::zone_region_bounds(region).min == i32v2 { 2, 3 });
	CHECK(csim::zone_region_bounds(region).max == i32v2 { 5, 6 });
	CHECK(csim::zone_region_has_tag(region, csim::ZoneRegionTag::Meeting));
	CHECK_FALSE(csim::zone_region_has_tag(region, csim::ZoneRegionTag::Home));

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}

TEST_CASE("zone region [contains is inclusive and per zone]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::Zone const other = test_zone_create();
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 2, 3 }, { 5, 6 } })
	);
	auto const at = [](csim::Zone const z, i32v2 const p) {
		return csim::ZonePosition { .zone = z, .position = p };
	};

	// check
	CHECK(csim::zone_region_contains(region, at(zone, { 2, 3 })));
	CHECK(csim::zone_region_contains(region, at(zone, { 5, 6 })));
	CHECK_FALSE(csim::zone_region_contains(region, at(zone, { 1, 3 })));
	CHECK_FALSE(csim::zone_region_contains(region, at(zone, { 5, 7 })));
	CHECK_FALSE(csim::zone_region_contains(region, at(other, { 3, 4 })));

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
	csim::zone_destroy(other);
}

// -----------------------------------------------------------------------------
// -- free tile pick
// -----------------------------------------------------------------------------

TEST_CASE("zone region [picks free tiles inside the region]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 2, 2 }, { 4, 4 } })
	);
	csim::zone_tile_set(zone, { 3, 3 }, skTestWall);
	REQUIRE(
		csim::zone_occupy(zone, { 2, 2 }, csim::Occupant { .entity = 1u })
	);
	csim::SampleStream stream = test_stream(1u);

	// check
	for (u32 attempt = 0u; attempt < 64u; ++attempt) {
		std::optional<csim::ZonePosition> const tile = (
			csim::zone_region_free_tile_pick(region, stream)
		);
		REQUIRE(tile.has_value());
		CHECK(csim::zone_region_contains(region, *tile));
		CHECK(tile->position != i32v2 { 3, 3 });
		CHECK(tile->position != i32v2 { 2, 2 });
	}

	csim::zone_vacate(zone, { 2, 2 }, csim::Occupant { .entity = 1u });
	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}

TEST_CASE("zone region [finds the last free tile]") {
	// arrange
	// REVIEW every tile but one taken, which random attempts rarely hit
	csim::Zone const zone = test_zone_create();
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 0, 0 }, { 9, 9 } })
	);
	for (i32 y = 0; y < 10; ++y) {
		for (i32 x = 0; x < 10; ++x) {
			if (x == 7 && y == 8) { continue; }
			csim::zone_tile_set(zone, { x, y }, skTestWall);
		}
	}
	csim::SampleStream stream = test_stream(2u);

	// act
	std::optional<csim::ZonePosition> const tile = (
		csim::zone_region_free_tile_pick(region, stream)
	);

	// check
	REQUIRE(tile.has_value());
	CHECK(tile->position == i32v2 { 7, 8 });

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}

TEST_CASE("zone region [full region picks nothing]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 0, 0 }, { 1, 0 } })
	);
	csim::zone_tile_set(zone, { 0, 0 }, skTestWall);
	csim::zone_tile_set(zone, { 1, 0 }, skTestWall);
	csim::SampleStream stream = test_stream(3u);

	// check
	CHECK_FALSE(csim::zone_region_free_tile_pick(region, stream).has_value());

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}

TEST_CASE("zone region [same stream picks the same tiles]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::ZoneRegion const region = (
		test_region_create(zone, { { 0, 0 }, { 9, 9 } })
	);
	csim::SampleStream a = test_stream(4u);
	csim::SampleStream b = test_stream(4u);

	// check
	for (u32 attempt = 0u; attempt < 16u; ++attempt) {
		CHECK(
			*csim::zone_region_free_tile_pick(region, a)
			== *csim::zone_region_free_tile_pick(region, b)
		);
	}

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}
