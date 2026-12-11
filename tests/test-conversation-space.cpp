#include <sim/conversation-space.hpp>

#include <doctest/doctest.h>

#include <algorithm>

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
auto test_zone_create() -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 20u, 20u },
			.fill = skTestFloor,
		}
	);
}

static
auto test_find(
	csim::Zone const zone,
	i32v2 const a,
	i32v2 const b,
	u32 const participantCount
) -> std::optional<csim::ConversationFootprint>
{
	return csim::conversation_space_find(
		csim::ConversationSpaceFindInfo {
			.zone = zone,
			.centerDoubled = a + b,
			.participantCount = participantCount,
			.ignore = { 0u },
		}
	);
}

static
auto test_side(csim::ConversationFootprint const & footprint) -> i32
{
	return footprint.bounds.max.x - footprint.bounds.min.x + 1;
}

TEST_CASE("conversation space [sizes grow with the group]") {
	CHECK(csim::conversation_space_side(2u, true) == 3);
	CHECK(csim::conversation_space_side(4u, true) == 3);
	CHECK(csim::conversation_space_side(5u, true) == 4);
	CHECK(csim::conversation_space_side(8u, true) == 4);
	CHECK(csim::conversation_space_side(9u, true) == 5);
	CHECK(csim::conversation_space_side(2u, false) == 2);
	CHECK(csim::conversation_space_side(5u, false) == 3);
}

TEST_CASE("conversation space [a pair fits around its middle]") {
	csim::Zone const zone = test_zone_create();
	std::optional<csim::ConversationFootprint> const footprint = (
		test_find(zone, { 10, 10 }, { 12, 10 }, 2u)
	);
	REQUIRE(footprint.has_value());
	CHECK(footprint->bounds.min == i32v2 { 10, 9 });
	CHECK(footprint->bounds.max == i32v2 { 12, 11 });
	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [squeezes into a narrow corridor]") {
	// arrange
	// -- walls everywhere but rows 5 and 6
	csim::Zone const zone = test_zone_create();
	for (i32 y = 0; y < 20; ++y) {
		if (y == 5 || y == 6) { continue; }
		for (i32 x = 0; x < 20; ++x) {
			csim::zone_tile_set(zone, { x, y }, skTestWall);
		}
	}

	// act
	std::optional<csim::ConversationFootprint> const footprint = (
		test_find(zone, { 10, 5 }, { 11, 6 }, 2u)
	);

	// check
	REQUIRE(footprint.has_value());
	CHECK(test_side(*footprint) == 2);
	CHECK(footprint->bounds.min.y == 5);

	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [keeps doorways clear]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::zone_tile_set(
		zone,
		{ 10, 10 },
		csim::Tile {
			.kind = csim::TileKind::Door,
			.material = csim::TileMaterial::Wood,
			.height = csim::TileHeight::Full,
		}
	);

	// act
	std::optional<csim::ConversationFootprint> const footprint = (
		test_find(zone, { 10, 11 }, { 11, 11 }, 2u)
	);

	// check
	// -- nothing within a tile of the door
	REQUIRE(footprint.has_value());
	i32bbox2 const & bounds = footprint->bounds;
	bool const nearDoor = (
		bounds.min.x <= 11 && bounds.max.x >= 9
		&& bounds.min.y <= 11 && bounds.max.y >= 9
	);
	CHECK_FALSE(nearDoor);

	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [a pair stands on neighbouring tiles]") {
	// arrange
	csim::Zone const zone = test_zone_create();

	// act
	std::optional<csim::ConversationFootprint> const footprint = (
		csim::conversation_space_pair_find(
			csim::ConversationSpacePairFindInfo {
				.zone = zone,
				.centerDoubled = { 20, 20 },
				.ignore = { 0u },
			}
		)
	);

	// check
	REQUIRE(footprint.has_value());
	std::vector<csim::ZonePosition> const spots = (
		csim::conversation_space_spots(*footprint)
	);
	REQUIRE(spots.size() == 2u);
	i32v2 const between = spots[1].position - spots[0].position;
	CHECK(std::abs(between.x) + std::abs(between.y) == 1);

	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [others keep back from an argument]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	csim::Conversation const conversation = csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = {},
			.firstTurnDue = {},
			.footprint = {
				.zone = zone,
				.bounds = { { 10, 10 }, { 11, 10 } },
			},
		}
	);
	csim::ZonePosition const beside { .zone = zone, .position = { 9, 10 } };
	csim::ZonePosition const back { .zone = zone, .position = { 8, 10 } };

	// check
	CHECK(csim::conversation_space_reserved(beside).id == 0u);
	csim::conversation_kind_set(
		conversation,
		csim::ConversationKind::Argument
	);
	CHECK(csim::conversation_space_reserved(beside).id == conversation.id);
	CHECK(csim::conversation_space_reserved(back).id == 0u);

	csim::conversation_destroy(conversation);
	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [keeps stairs clear]") {
	// arrange
	// -- stairs at 10, 10 up to another floor
	csim::Zone const zone = test_zone_create();
	csim::Zone const upstairs = test_zone_create();
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Stairs,
			.zoneA = zone,
			.positionA = { 10, 10 },
			.zoneB = upstairs,
			.positionB = { 10, 10 },
		}
	);

	// act
	std::optional<csim::ConversationFootprint> const footprint = (
		test_find(zone, { 10, 11 }, { 11, 11 }, 2u)
	);

	// check
	REQUIRE(footprint.has_value());
	i32bbox2 const & bounds = footprint->bounds;
	bool const nearStairs = (
		bounds.min.x <= 11 && bounds.max.x >= 9
		&& bounds.min.y <= 11 && bounds.max.y >= 9
	);
	CHECK_FALSE(nearStairs);

	csim::zone_destroy(upstairs);
	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [stays on the near side of a wall]") {
	// arrange
	// -- a wall along x 10, with the pair right against it
	csim::Zone const zone = test_zone_create();
	for (i32 y = 0; y < 20; ++y) {
		csim::zone_tile_set(zone, { 10, y }, skTestWall);
	}

	// act
	std::optional<csim::ConversationFootprint> const footprint = (
		test_find(zone, { 9, 5 }, { 9, 6 }, 2u)
	);

	// check
	REQUIRE(footprint.has_value());
	CHECK(footprint->bounds.max.x < 10);

	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [no room inside a wall]") {
	csim::Zone const zone = test_zone_create();
	for (i32 y = 0; y < 20; ++y) {
		for (i32 x = 0; x < 20; ++x) {
			if (x == 10 && y == 10) { continue; }
			csim::zone_tile_set(zone, { x, y }, skTestWall);
		}
	}
	CHECK_FALSE(test_find(zone, { 10, 10 }, { 10, 10 }, 2u).has_value());
	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [footprints never overlap]") {
	// arrange
	csim::Zone const zone = test_zone_create();
	std::optional<csim::ConversationFootprint> const first = (
		test_find(zone, { 10, 10 }, { 12, 10 }, 2u)
	);
	REQUIRE(first.has_value());
	csim::Conversation const conversation = csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = { 0u },
			.firstTurnDue = { 0u },
			.footprint = *first,
		}
	);

	// act
	std::optional<csim::ConversationFootprint> const second = (
		test_find(zone, { 10, 10 }, { 12, 10 }, 2u)
	);

	// check
	REQUIRE(second.has_value());
	bool const overlaps = (
		first->bounds.min.x <= second->bounds.max.x
		&& second->bounds.min.x <= first->bounds.max.x
		&& first->bounds.min.y <= second->bounds.max.y
		&& second->bounds.min.y <= first->bounds.max.y
	);
	CHECK_FALSE(overlaps);
	csim::Conversation const inside = (
		csim::conversation_space_reserved(
			{ .zone = zone, .position = { 11, 10 } }
		)
	);
	csim::Conversation const outside = (
		csim::conversation_space_reserved(
			{ .zone = zone, .position = { 1, 1 } }
		)
	);
	CHECK(inside.id == conversation.id);
	CHECK(outside.id == 0u);

	csim::conversation_destroy(conversation);
	csim::zone_destroy(zone);
}

TEST_CASE("conversation space [spots are the edge of the footprint]") {
	csim::ConversationFootprint const footprint {
		.zone = {},
		.bounds = { .min = { 2, 2 }, .max = { 4, 4 } },
	};
	std::vector<csim::ZonePosition> const spots = (
		csim::conversation_space_spots(footprint)
	);
	CHECK(spots.size() == 8u);
	CHECK(spots[0].position == i32v2 { 2, 2 });
	CHECK(spots[2].position == i32v2 { 4, 2 });
	CHECK(spots[4].position == i32v2 { 4, 4 });
	bool const middle = (
		std::ranges::any_of(
			spots,
			[](csim::ZonePosition const & spot) {
				return spot.position == i32v2 { 3, 3 };
			}
		)
	);
	CHECK_FALSE(middle);
}
