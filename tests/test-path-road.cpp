#include <sim/conversation-space.hpp>
#include <sim/path.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr csim::Tile skTestSidewalk {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestRoad {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Asphalt,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestCrosswalk {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Crosswalk,
	.height = csim::TileHeight::Flat,
};

// a four wide road running down between two sidewalks, with a crosswalk at
//   the bottom if wanted
static
auto test_street_create(bool const crosswalk) -> csim::Zone
{
	csim::Zone const zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "street",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = { 12u, 30u },
				.fill = skTestSidewalk,
			}
		)
	);
	for (i32 y = 0; y < 30; ++y) {
		bool const crosses = crosswalk && y >= 26 && y <= 27;
		for (i32 x = 4; x < 8; ++x) {
			csim::zone_tile_set(
				zone,
				{ x, y },
				crosses ? skTestCrosswalk : skTestRoad
			);
		}
	}
	return zone;
}

// returns how many steps of the way across are on the road
static
auto test_road_steps(csim::Zone const zone, bool const acrossZones) -> u32
{
	csim::PathScratch const scratch = csim::path_scratch_create();
	csim::ZonePosition const src { .zone = zone, .position = { 1, 2 } };
	csim::ZonePosition dst { .zone = zone, .position = { 10, 2 } };

	// -- or up some stairs on the other side
	csim::Zone const upper = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "upper",
				.worldOrigin = { 0, 0 },
				.level = 1,
				.dim = { 4u, 4u },
				.fill = skTestSidewalk,
			}
		)
	);
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Stairs,
			.zoneA = zone,
			.positionA = dst.position,
			.zoneB = upper,
			.positionB = { 1, 1 },
		}
	);
	if (acrossZones) { dst = { .zone = upper, .position = { 2, 2 } }; }

	// -- count
	srat::slice<csim::ZonePosition const> const steps = (
		csim::world_path_find(
			csim::WorldPathFindInfo {
				.src = src,
				.dst = dst,
				.scratch = scratch,
			}
		)
	);
	CHECK_FALSE(steps.empty());
	u32 count = 0u;
	for (csim::ZonePosition const & step : steps) {
		csim::Tile const tile = csim::zone_tile(step.zone, step.position);
		count += csim::tile_road(tile) ? 1u : 0u;
	}
	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(upper);
	return count;
}

TEST_CASE("path road [people go out of their way to a crosswalk]") {
	csim::Zone const zone = test_street_create(true);
	CHECK(test_road_steps(zone, false) == 0u);
	CHECK(test_road_steps(zone, true) == 0u);
	csim::zone_destroy(zone);
}

TEST_CASE("path road [but can cross without one]") {
	csim::Zone const zone = test_street_create(false);
	CHECK(test_road_steps(zone, false) == 4u);
	CHECK(test_road_steps(zone, true) == 4u);
	csim::zone_destroy(zone);
}

TEST_CASE("path road [nobody stops to stand in traffic]") {
	csim::Zone const zone = test_street_create(true);
	for (i32 y = 0; y < 30; ++y) {
		for (i32 x = 4; x < 8; ++x) {
			std::optional<csim::ZonePosition> const spot = (
				csim::conversation_space_nearest_unreserved(
					{ .zone = zone, .position = { x, y } }
				)
			);
			if (!spot) { continue; }
			CHECK((spot->position.x < 4 || spot->position.x >= 8));
		}
	}
	csim::zone_destroy(zone);
}
