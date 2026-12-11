#include <sim/path.hpp>

#include <doctest/doctest.h>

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

static
auto test_zone_wall_column(
	csim::Zone const zone,
	i32 const x,
	i32 const yMin,
	i32 const yMax
) -> void
{
	for (i32 y = yMin; y <= yMax; ++y) {
		csim::zone_tile_set(zone, { x, y }, skTestWall);
	}
}

// returns a function that finds a path within the zone using the scratch
static
auto test_path_finder(
	csim::Zone const zone,
	csim::PathScratch const scratch
) -> auto
{
	return [zone, scratch](i32v2 const src, i32v2 const dst) {
		srat::slice<i32v2 const> const steps = csim::zone_path_find(
			csim::ZonePathFindInfo {
				.zone = zone,
				.src = src,
				.dst = dst,
				.scratch = scratch,
			}
		);
		return std::vector<i32v2>(steps.begin(), steps.end());
	};
}

// returns the total cost of the path, or 0 if any step is invalid
static
auto test_path_cost(
	csim::Zone const zone,
	i32v2 const src,
	std::vector<i32v2> const & steps
) -> u32
{
	u32 cost = 0u;
	i32v2 previous = src;
	for (i32v2 const step : steps) {
		i32v2 const delta = step - previous;
		bool const isAdjacent = (
			i32_abs(delta.x) <= 1 && i32_abs(delta.y) <= 1 && delta != i32v2 {}
		);
		if (!isAdjacent) { return 0u; }
		if (!csim::tile_passable(csim::zone_tile(zone, step))) { return 0u; }
		bool const isDiagonal = delta.x != 0 && delta.y != 0;
		cost += (
			isDiagonal ? csim::skPathCostDiagonal : csim::skPathCostStraight
		);
		previous = step;
	}
	return cost;
}

// -----------------------------------------------------------------------------
// -- open zone
// -----------------------------------------------------------------------------

TEST_CASE("path [straight line]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 10u, 3u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// act
	std::vector<i32v2> const steps = find({ 1, 1 }, { 8, 1 });

	// check
	REQUIRE(steps.size() == 7u);
	CHECK(steps.front() == i32v2 { 2, 1 });
	CHECK(steps.back() == i32v2 { 8, 1 });
	CHECK(
		test_path_cost(zone, { 1, 1 }, steps) == 7u * csim::skPathCostStraight
	);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

TEST_CASE("path [diagonal moves are taken]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 8u, 8u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// act
	std::vector<i32v2> const steps = find({ 0, 0 }, { 5, 3 });

	// check
	CHECK(steps.size() == 5u);
	CHECK(steps.back() == i32v2 { 5, 3 });
	CHECK(
		test_path_cost(zone, { 0, 0 }, steps)
		== 3u * csim::skPathCostDiagonal + 2u * csim::skPathCostStraight
	);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- obstacles
// -----------------------------------------------------------------------------

TEST_CASE("path [routes around a wall]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 7u, 7u });
	test_zone_wall_column(zone, 3, 0, 5);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// act
	std::vector<i32v2> const steps = find({ 1, 1 }, { 5, 1 });

	// check
	REQUIRE_FALSE(steps.empty());
	CHECK(steps.back() == i32v2 { 5, 1 });
	CHECK(test_path_cost(zone, { 1, 1 }, steps) > 0u);
	bool passesGap = false;
	for (i32v2 const step : steps) {
		if (step == i32v2 { 3, 6 }) { passesGap = true; }
	}
	CHECK(passesGap);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

TEST_CASE("path [does not cut blocked corners]") {
	// arrange
	// . #
	// # .
	csim::Zone const zone = test_zone_create({ 3u, 3u });
	csim::zone_tile_set(zone, { 1, 0 }, skTestWall);
	csim::zone_tile_set(zone, { 0, 1 }, skTestWall);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// check
	CHECK(find({ 0, 0 }, { 1, 1 }).empty());

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

TEST_CASE("path [enclosed goal is unreachable]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 7u, 7u });
	test_zone_wall_column(zone, 3, 0, 6);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// check
	CHECK(find({ 1, 3 }, { 5, 3 }).empty());

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- edge cases
// -----------------------------------------------------------------------------

TEST_CASE("path [trivial and invalid requests are empty]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 4u, 4u });
	csim::zone_tile_set(zone, { 3, 3 }, skTestWall);
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const find = test_path_finder(zone, scratch);

	// check
	CHECK(find({ 1, 1 }, { 1, 1 }).empty());
	CHECK(find({ 0, 0 }, { 3, 3 }).empty());
	CHECK(find({ -1, 0 }, { 2, 2 }).empty());
	CHECK(find({ 0, 0 }, { 9, 9 }).empty());

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

TEST_CASE("path [same request gives the same path]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 16u, 16u });
	test_zone_wall_column(zone, 8, 2, 15);
	csim::PathScratch const scratchA = csim::path_scratch_create();
	csim::PathScratch const scratchB = csim::path_scratch_create();
	auto const findA = test_path_finder(zone, scratchA);
	auto const findB = test_path_finder(zone, scratchB);

	// act
	std::vector<i32v2> const a = findA({ 1, 14 }, { 14, 14 });
	std::vector<i32v2> const b = findB({ 1, 14 }, { 14, 14 });
	std::vector<i32v2> const c = findA({ 1, 14 }, { 14, 14 });

	// check
	REQUIRE_FALSE(a.empty());
	CHECK(a == b);
	CHECK(a == c);

	csim::path_scratch_destroy(scratchA);
	csim::path_scratch_destroy(scratchB);
	csim::zone_destroy(zone);
}

TEST_CASE("path [scratch is reusable across zone sizes]") {
	// arrange
	csim::Zone const large = test_zone_create({ 32u, 32u });
	csim::Zone const small = test_zone_create({ 4u, 4u });
	csim::PathScratch const scratch = csim::path_scratch_create();
	auto const findLarge = test_path_finder(large, scratch);
	auto const findSmall = test_path_finder(small, scratch);

	// act
	std::vector<i32v2> const first = findLarge({ 0, 0 }, { 31, 31 });
	std::vector<i32v2> const second = findSmall({ 0, 0 }, { 3, 0 });

	// check
	CHECK(first.size() == 31u);
	CHECK(second.size() == 3u);
	CHECK(
		test_path_cost(small, { 0, 0 }, second)
		== 3u * csim::skPathCostStraight
	);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(large);
	csim::zone_destroy(small);
}
