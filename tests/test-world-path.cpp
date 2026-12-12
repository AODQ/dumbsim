#include <sim/path.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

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
auto test_zone_create(
	i32v2 const worldOrigin,
	i32 const level,
	u32v2 const dim
) -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = worldOrigin,
			.level = level,
			.dim = dim,
			.fill = skTestFloor,
		}
	);
}

static
auto test_zone_connect(
	csim::ZoneLinkKind const kind,
	csim::ZonePosition const a,
	csim::ZonePosition const b
) -> void
{
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = kind,
			.zoneA = a.zone,
			.positionA = a.position,
			.zoneB = b.zone,
			.positionB = b.position,
		}
	);
}

// returns a function that finds a world path using the scratch
static
auto test_world_path_finder(csim::PathScratch const scratch) -> auto
{
	return [scratch](
		csim::ZonePosition const src,
		csim::ZonePosition const dst
	) {
		srat::slice<csim::ZonePosition const> const steps = (
			csim::world_path_find(
				csim::WorldPathFindInfo {
					.src = src,
					.dst = dst,
					.scratch = scratch,
				}
			)
		);
		return std::vector<csim::ZonePosition>(steps.begin(), steps.end());
	};
}

// returns true if a step from `a` to `b` crosses a passable link
static
auto test_is_link_crossing(
	csim::ZonePosition const a,
	csim::ZonePosition const b
) -> bool
{
	for (csim::ZoneLink const & link : csim::zone_links(a.zone)) {
		bool const matches = (
			link.position == a.position
			&& link.target.id == b.zone.id
			&& link.targetPosition == b.position
		);
		if (matches && csim::zone_link_passable(link)) { return true; }
	}
	return false;
}

// returns true if every step is a single passable tile step within a zone,
// or a crossing of a passable link, and the path ends at `dst`
static
auto test_world_path_valid(
	csim::ZonePosition const src,
	std::vector<csim::ZonePosition> const & steps,
	csim::ZonePosition const dst
) -> bool
{
	if (steps.empty() || !(steps.back() == dst)) { return false; }
	csim::ZonePosition previous = src;
	for (csim::ZonePosition const & step : steps) {
		if (step.zone.id != previous.zone.id) {
			if (!test_is_link_crossing(previous, step)) { return false; }
			previous = step;
			continue;
		}
		i32v2 const delta = step.position - previous.position;
		bool const isAdjacent = (
			i32_abs(delta.x) <= 1 && i32_abs(delta.y) <= 1 && delta != i32v2 {}
		);
		if (!isAdjacent) { return false; }
		csim::Tile const tile = csim::zone_tile(step.zone, step.position);
		if (!csim::tile_passable(tile)) { return false; }
		previous = step;
	}
	return true;
}

// -----------------------------------------------------------------------------
// -- single zone
// -----------------------------------------------------------------------------

TEST_CASE("world path [same zone walks directly]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 0, 0 }, 0, { 8u, 8u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = zone, .position = { 1, 1 } };
	csim::ZonePosition const dst { .zone = zone, .position = { 6, 1 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	CHECK(steps.size() == 5u);
	CHECK(test_world_path_valid(src, steps, dst));

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

TEST_CASE("world path [same position is empty]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 0, 0 }, 0, { 4u, 4u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = zone, .position = { 1, 1 } };

	// check
	CHECK(find(src, src).empty());

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- across zones
// -----------------------------------------------------------------------------

TEST_CASE("world path [crosses an edge between chunks]") {
	// arrange
	csim::Zone const west = test_zone_create({ 0, 0 }, 0, { 4u, 4u });
	csim::Zone const east = test_zone_create({ 4, 0 }, 0, { 4u, 4u });
	test_zone_connect(
		csim::ZoneLinkKind::Edge,
		{ .zone = west, .position = { 3, 1 } },
		{ .zone = east, .position = { 0, 1 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = west, .position = { 0, 1 } };
	csim::ZonePosition const dst { .zone = east, .position = { 3, 1 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	CHECK(steps.size() == 7u);
	CHECK(test_world_path_valid(src, steps, dst));

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(west);
	csim::zone_destroy(east);
}

TEST_CASE("world path [climbs stairs to an upper floor]") {
	// arrange
	csim::Zone const ground = test_zone_create({ 0, 0 }, 0, { 8u, 8u });
	csim::Zone const upper = test_zone_create({ 2, 2 }, 1, { 4u, 4u });
	test_zone_connect(
		csim::ZoneLinkKind::Stairs,
		{ .zone = ground, .position = { 3, 3 } },
		{ .zone = upper, .position = { 1, 1 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = ground, .position = { 0, 0 } };
	csim::ZonePosition const dst { .zone = upper, .position = { 3, 3 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	CHECK(test_world_path_valid(src, steps, dst));

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(ground);
	csim::zone_destroy(upper);
}

TEST_CASE("world path [passes through a middle zone]") {
	// arrange
	csim::Zone const a = test_zone_create({ 0, 0 }, 0, { 4u, 4u });
	csim::Zone const b = test_zone_create({ 4, 0 }, 0, { 4u, 4u });
	csim::Zone const c = test_zone_create({ 8, 0 }, 0, { 4u, 4u });
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = a, .position = { 3, 2 } },
		{ .zone = b, .position = { 0, 2 } }
	);
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = b, .position = { 3, 2 } },
		{ .zone = c, .position = { 0, 2 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = a, .position = { 0, 0 } };
	csim::ZonePosition const dst { .zone = c, .position = { 3, 3 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	CHECK(test_world_path_valid(src, steps, dst));
	bool visitsMiddle = false;
	for (csim::ZonePosition const & step : steps) {
		if (step.zone.id == b.id) { visitsMiddle = true; }
	}
	CHECK(visitsMiddle);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(a);
	csim::zone_destroy(b);
	csim::zone_destroy(c);
}

TEST_CASE("world path [detours through another zone within one zone]") {
	// arrange
	// a wall splits `room` in two, the only way around is through `hall`
	csim::Zone const room = test_zone_create({ 0, 0 }, 0, { 7u, 3u });
	for (i32 y = 0; y < 3; ++y) {
		csim::zone_tile_set(room, { 3, y }, skTestWall);
	}
	csim::Zone const hall = test_zone_create({ 0, 3 }, 0, { 7u, 1u });
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = room, .position = { 1, 2 } },
		{ .zone = hall, .position = { 1, 0 } }
	);
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = room, .position = { 5, 2 } },
		{ .zone = hall, .position = { 5, 0 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = room, .position = { 0, 0 } };
	csim::ZonePosition const dst { .zone = room, .position = { 6, 0 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	CHECK(test_world_path_valid(src, steps, dst));

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(room);
	csim::zone_destroy(hall);
}

TEST_CASE("world path [takes the cheaper of two doors]") {
	// arrange
	csim::Zone const west = test_zone_create({ 0, 0 }, 0, { 4u, 12u });
	csim::Zone const east = test_zone_create({ 4, 0 }, 0, { 4u, 12u });
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = west, .position = { 3, 1 } },
		{ .zone = east, .position = { 0, 1 } }
	);
	test_zone_connect(
		csim::ZoneLinkKind::Door,
		{ .zone = west, .position = { 3, 10 } },
		{ .zone = east, .position = { 0, 10 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = west, .position = { 0, 9 } };
	csim::ZonePosition const dst { .zone = east, .position = { 3, 9 } };

	// act
	std::vector<csim::ZonePosition> const steps = find(src, dst);

	// check
	REQUIRE(test_world_path_valid(src, steps, dst));
	bool usesNearDoor = false;
	for (csim::ZonePosition const & step : steps) {
		if (step.zone.id == east.id && step.position == i32v2 { 0, 10 }) {
			usesNearDoor = true;
		}
	}
	CHECK(usesNearDoor);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(west);
	csim::zone_destroy(east);
}

// -----------------------------------------------------------------------------
// -- unreachable
// -----------------------------------------------------------------------------

TEST_CASE("world path [unconnected zones are unreachable]") {
	// arrange
	csim::Zone const a = test_zone_create({ 0, 0 }, 0, { 4u, 4u });
	csim::Zone const b = test_zone_create({ 4, 0 }, 0, { 4u, 4u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);

	// check
	CHECK(
		find(
			{ .zone = a, .position = { 1, 1 } },
			{ .zone = b, .position = { 1, 1 } }
		).empty()
	);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(a);
	csim::zone_destroy(b);
}

TEST_CASE("world path [windows are not crossed]") {
	// arrange
	csim::Zone const inside = test_zone_create({ 0, 0 }, 0, { 4u, 4u });
	csim::Zone const outside = test_zone_create({ 4, 0 }, 0, { 4u, 4u });
	test_zone_connect(
		csim::ZoneLinkKind::Window,
		{ .zone = inside, .position = { 3, 1 } },
		{ .zone = outside, .position = { 0, 1 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);

	// check
	CHECK(
		find(
			{ .zone = inside, .position = { 0, 1 } },
			{ .zone = outside, .position = { 3, 1 } }
		).empty()
	);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(inside);
	csim::zone_destroy(outside);
}

TEST_CASE("world path [same request gives the same path]") {
	// arrange
	csim::Zone const west = test_zone_create({ 0, 0 }, 0, { 6u, 6u });
	csim::Zone const east = test_zone_create({ 6, 0 }, 0, { 6u, 6u });
	test_zone_connect(
		csim::ZoneLinkKind::Edge,
		{ .zone = west, .position = { 5, 2 } },
		{ .zone = east, .position = { 0, 2 } }
	);
	test_zone_connect(
		csim::ZoneLinkKind::Edge,
		{ .zone = west, .position = { 5, 3 } },
		{ .zone = east, .position = { 0, 3 } }
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_world_path_finder(scratch);
	csim::ZonePosition const src { .zone = west, .position = { 0, 0 } };
	csim::ZonePosition const dst { .zone = east, .position = { 5, 5 } };

	// act
	std::vector<csim::ZonePosition> const a = find(src, dst);
	std::vector<csim::ZonePosition> const b = find(src, dst);

	// check
	REQUIRE(test_world_path_valid(src, a, dst));
	CHECK(a == b);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(west);
	csim::zone_destroy(east);
}

TEST_CASE("world path [keeps off lawns unless trespassing]") {
	// arrange
	// a lawn between two strips of concrete, with a way around it above
	csim::Zone const zone = test_zone_create({ 0, 0 }, 0, { 9u, 5u });
	for (i32 y = 1; y <= 4; ++y) {
		for (i32 x = 1; x <= 7; ++x) {
			csim::zone_tile_set(
				zone,
				{ x, y },
				csim::Tile {
					.kind = csim::TileKind::Floor,
					.material = csim::TileMaterial::Lawn,
					.height = csim::TileHeight::Flat,
				}
			);
		}
	}
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const crosses = [&](bool const trespass) {
		srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
			csim::WorldPathFindInfo {
				.src = { zone, { 0, 3 } },
				.dst = { zone, { 8, 3 } },
				.scratch = scratch,
				.trespass = trespass,
			}
		);
		REQUIRE_FALSE(steps.empty());
		return std::ranges::any_of(
			steps,
			[](csim::ZonePosition const & step) {
				return (
					csim::zone_tile(step.zone, step.position).material
					== csim::TileMaterial::Lawn
				);
			}
		);
	};

	// check
	CHECK_FALSE(crosses(false));
	CHECK(crosses(true));

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}
