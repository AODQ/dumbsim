#include <sim/character.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static
auto test_zone_create(i32v2 const worldOrigin, u32v2 const dim) -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = worldOrigin,
			.level = 0,
			.dim = dim,
			.fill = skTestFloor,
		}
	);
}

static
auto test_spawn(
	entt::registry & registry,
	csim::Zone const zone,
	i32v2 const position
) -> entt::entity
{
	return csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = position },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
}

// gives the character a straight path along x within its zone
static
auto test_character_walk_x(
	entt::registry & registry,
	entt::entity const character,
	i32 const dstX
) -> void
{
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	i32 const direction = dstX > position.position.x ? 1 : -1;
	std::vector<csim::ZonePosition> steps;
	for (
		i32 x = position.position.x + direction;
		x != dstX + direction;
		x += direction
	) {
		steps.emplace_back(
			csim::ZonePosition {
				.zone = position.zone,
				.position = { x, position.position.y },
			}
		);
	}
	csim::character_path_set(
		registry,
		character,
		{ steps.data(), steps.size() }
	);
}

static
auto test_tick(entt::registry & registry) -> void
{
	// made once, and destroyed at exit before the pool it comes from
	struct Owned {
		csim::Executor executor = csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		);

		~Owned() { csim::executor_destroy(executor); }
	};
	static Owned const sOwned {};
	csim::Executor const sExecutor = sOwned.executor;
	csim::characters_move_intent(registry, sExecutor);
	csim::characters_move_resolve(
		csim::CharactersMoveResolveInfo {
			.registry = registry,
			.executor = sExecutor,
			.timestamp = {},
		}
	);
	csim::speech_clear();
}

static
auto test_position(
	entt::registry const & registry,
	entt::entity const character
) -> i32v2
{
	return (
		registry.get<csim::CharacterComponentPosition>(character).value.position
	);
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

TEST_CASE("character [create occupies and destroy frees its tile]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 4u, 4u });

	// act
	entt::entity const character = test_spawn(registry, zone, { 2, 1 });

	// check
	CHECK(
		csim::zone_occupant(zone, { 2, 1 })
		== csim::character_occupant(character)
	);
	csim::character_destroy(registry, character);
	CHECK(csim::zone_occupant(zone, { 2, 1 }) == csim::skOccupantSentinel);

	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- walking
// -----------------------------------------------------------------------------

TEST_CASE("character [walks at its speed, carrying progress over]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 16u, 1u });
	entt::entity const character = test_spawn(registry, zone, { 0, 0 });
	test_character_walk_x(registry, character, 12);

	// check
	for (u32 tick = 1u; tick <= 6u; ++tick) {
		test_tick(registry);
		i32 const expected = (
			static_cast<i32>(
				u32_min(12u, tick * csim::skCharacterWalkSpeed / 10u)
			)
		);
		CHECK_MESSAGE(
			test_position(registry, character).x == expected,
			"tick: ", tick
		);
	}
	CHECK(
		csim::zone_occupant(zone, test_position(registry, character))
		== csim::character_occupant(character)
	);
	CHECK(csim::zone_occupant(zone, { 0, 0 }) == csim::skOccupantSentinel);

	csim::character_destroy(registry, character);
	csim::zone_destroy(zone);
}

TEST_CASE("character [crosses a zone link]") {
	// arrange
	entt::registry registry;
	csim::Zone const west = test_zone_create({ 0, 0 }, { 4u, 1u });
	csim::Zone const east = test_zone_create({ 4, 0 }, { 4u, 1u });
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Edge,
			.zoneA = west,
			.positionA = { 3, 0 },
			.zoneB = east,
			.positionB = { 0, 0 },
		}
	);
	csim::PathScratch const scratch = csim::path_scratch_create();
	entt::entity const character = test_spawn(registry, west, { 0, 0 });
	csim::ZonePosition const dst { .zone = east, .position = { 3, 0 } };
	csim::character_path_set(
		registry,
		character,
		csim::world_path_find(
			csim::WorldPathFindInfo {
				.src = { .zone = west, .position = { 0, 0 } },
				.dst = dst,
				.scratch = scratch,
			}
		)
	);

	// act
	for (u32 tick = 0u; tick < 8u; ++tick) { test_tick(registry); }

	// check
	CHECK(
		registry.get<csim::CharacterComponentPosition>(character).value
		== dst
	);
	CHECK(
		csim::zone_occupant(east, { 3, 0 })
		== csim::character_occupant(character)
	);
	CHECK(csim::zone_occupant(west, { 3, 0 }) == csim::skOccupantSentinel);

	csim::character_destroy(registry, character);
	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(west);
	csim::zone_destroy(east);
}

// -----------------------------------------------------------------------------
// -- crowding
// -----------------------------------------------------------------------------

TEST_CASE("character [waits behind a blocking occupant]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 4u, 1u });
	csim::Occupant const furniture { .entity = 9999u };
	REQUIRE(csim::zone_occupy(zone, { 2, 0 }, furniture));
	entt::entity const character = test_spawn(registry, zone, { 0, 0 });
	test_character_walk_x(registry, character, 3);

	// act
	for (u32 tick = 0u; tick < 4u; ++tick) { test_tick(registry); }

	// check
	auto const & movement = (
		registry.get<csim::CharacterComponentMovement>(character)
	);
	CHECK(test_position(registry, character) == i32v2 { 1, 0 });
	CHECK(movement.blockedTicks >= 2u);
	CHECK(movement.progress <= csim::skPathCostStraight);

	csim::character_destroy(registry, character);
	csim::zone_vacate(zone, { 2, 0 }, furniture);
	csim::zone_destroy(zone);
}

TEST_CASE("character [goes around an occupant when there is room]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 8u, 3u });
	csim::Occupant const furniture { .entity = 9999u };
	REQUIRE(csim::zone_occupy(zone, { 2, 1 }, furniture));
	entt::entity const character = test_spawn(registry, zone, { 0, 1 });
	test_character_walk_x(registry, character, 5);

	// act
	for (u32 tick = 0u; tick < 20u; ++tick) { test_tick(registry); }

	// check
	CHECK(test_position(registry, character) == i32v2 { 5, 1 });

	csim::character_destroy(registry, character);
	csim::zone_vacate(zone, { 2, 1 }, furniture);
	csim::zone_destroy(zone);
}

TEST_CASE("character [stops short of a last step someone stands on]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 4u, 1u });
	csim::Occupant const furniture { .entity = 9999u };
	REQUIRE(csim::zone_occupy(zone, { 3, 0 }, furniture));
	entt::entity const character = test_spawn(registry, zone, { 0, 0 });
	test_character_walk_x(registry, character, 3);

	// act
	for (u32 tick = 0u; tick < 30u; ++tick) { test_tick(registry); }

	// check
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	CHECK(test_position(registry, character) == i32v2 { 2, 0 });
	CHECK(path.cursor >= path.steps.size());

	csim::character_destroy(registry, character);
	csim::zone_vacate(zone, { 3, 0 }, furniture);
	csim::zone_destroy(zone);
}

TEST_CASE("character [squeezes past someone standing still]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 6u, 1u });
	entt::entity const walker = test_spawn(registry, zone, { 0, 0 });
	entt::entity const still = test_spawn(registry, zone, { 2, 0 });
	test_character_walk_x(registry, walker, 5);

	// act
	for (u32 tick = 0u; tick < 30u; ++tick) { test_tick(registry); }

	// check
	CHECK(test_position(registry, walker) == i32v2 { 5, 0 });
	CHECK(test_position(registry, still) == i32v2 { 1, 0 });

	csim::character_destroy(registry, walker);
	csim::character_destroy(registry, still);
	csim::zone_destroy(zone);
}

// walks a character up stairs at 3, 3 and across the floor above
// returns everywhere it was on that floor, in order
static
auto test_stairs_climb(
	csim::Zone const ground,
	csim::Zone const upstairs
) -> std::vector<i32v2>
{
	// -- walker and its way there
	entt::registry registry;
	entt::entity const walker = test_spawn(registry, ground, { 3, 5 });
	csim::PathScratch const scratch = csim::path_scratch_create();
	csim::character_path_set(
		registry,
		walker,
		csim::world_path_find(
			csim::WorldPathFindInfo {
				.src = { .zone = ground, .position = { 3, 5 } },
				.dst = { .zone = upstairs, .position = { 6, 6 } },
				.scratch = scratch,
			}
		)
	);

	// -- walk
	std::vector<i32v2> visited {};
	for (u32 tick = 0u; tick < 20u; ++tick) {
		test_tick(registry);
		auto const & trail = (
			registry.get<csim::CharacterComponentTrail>(walker)
		);
		for (usize index = 1u; index < trail.positions.size(); ++index) {
			if (trail.positions[index].zone.id != upstairs.id) { continue; }
			visited.emplace_back(trail.positions[index].position);
		}
	}

	csim::path_scratch_destroy(scratch);
	csim::character_destroy(registry, walker);
	return visited;
}

TEST_CASE("character [steps off stairs beside them]") {
	// arrange
	csim::Zone const ground = test_zone_create({ 0, 0 }, { 7u, 7u });
	csim::Zone const upstairs = test_zone_create({ 0, 0 }, { 7u, 7u });
	csim::zone_connect(
		csim::ZoneConnectInfo {
			.kind = csim::ZoneLinkKind::Stairs,
			.zoneA = ground,
			.positionA = { 3, 3 },
			.zoneB = upstairs,
			.positionB = { 3, 3 },
		}
	);
	csim::Occupant const furniture { .entity = 9999u };

	// act
	std::vector<i32v2> const empty = test_stairs_climb(ground, upstairs);
	REQUIRE(csim::zone_occupy(upstairs, { 3, 2 }, furniture));
	std::vector<i32v2> const taken = test_stairs_climb(ground, upstairs);

	// check
	// -- straight up from the stairs, or the next free tile clockwise
	REQUIRE_FALSE(empty.empty());
	CHECK(empty.front() == i32v2 { 3, 2 });
	REQUIRE_FALSE(taken.empty());
	CHECK(taken.front() == i32v2 { 4, 2 });

	// -- and on to where it was going
	CHECK(empty.back() == i32v2 { 6, 6 });
	CHECK(taken.back() == i32v2 { 6, 6 });

	csim::zone_vacate(upstairs, { 3, 2 }, furniture);
	csim::zone_destroy(upstairs);
	csim::zone_destroy(ground);
}

TEST_CASE("character [head on characters swap in a corridor]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 2u, 1u });
	entt::entity const a = test_spawn(registry, zone, { 0, 0 });
	entt::entity const b = test_spawn(registry, zone, { 1, 0 });
	test_character_walk_x(registry, a, 1);
	test_character_walk_x(registry, b, 0);

	// act
	test_tick(registry);

	// check
	CHECK(test_position(registry, a) == i32v2 { 1, 0 });
	CHECK(test_position(registry, b) == i32v2 { 0, 0 });
	CHECK(csim::zone_occupant(zone, { 1, 0 }) == csim::character_occupant(a));
	CHECK(csim::zone_occupant(zone, { 0, 0 }) == csim::character_occupant(b));

	csim::character_destroy(registry, a);
	csim::character_destroy(registry, b);
	csim::zone_destroy(zone);
}

TEST_CASE("character [a ring of characters steps around together]") {
	// arrange
	// -- four on a square, each headed for the next one's tile
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 2u, 2u });
	std::vector<i32v2> const tiles { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	std::vector<entt::entity> ring {};
	for (i32v2 const tile : tiles) {
		ring.emplace_back(test_spawn(registry, zone, tile));
	}
	for (usize index = 0u; index < ring.size(); ++index) {
		csim::ZonePosition const next {
			.zone = zone,
			.position = tiles[(index + 1u) % tiles.size()],
		};
		csim::character_path_set(registry, ring[index], { &next, 1u });
	}

	// act
	test_tick(registry);

	// check
	for (usize index = 0u; index < ring.size(); ++index) {
		i32v2 const tile = tiles[(index + 1u) % tiles.size()];
		CHECK(test_position(registry, ring[index]) == tile);
		CHECK(
			csim::zone_occupant(zone, tile)
			== csim::character_occupant(ring[index])
		);
	}
	for (entt::entity const character : ring) {
		csim::character_destroy(registry, character);
	}
	csim::zone_destroy(zone);
}

TEST_CASE("character [follower takes a tile vacated the same tick]") {
	// arrange
	// the follower is created first, so it is resolved before the leader
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 4u, 1u });
	entt::entity const follower = test_spawn(registry, zone, { 0, 0 });
	entt::entity const leader = test_spawn(registry, zone, { 1, 0 });
	test_character_walk_x(registry, follower, 1);
	test_character_walk_x(registry, leader, 2);

	// act
	test_tick(registry);

	// check
	CHECK(test_position(registry, leader) == i32v2 { 2, 0 });
	CHECK(test_position(registry, follower) == i32v2 { 1, 0 });

	csim::character_destroy(registry, follower);
	csim::character_destroy(registry, leader);
	csim::zone_destroy(zone);
}

TEST_CASE("character [two characters never share a tile]") {
	// arrange
	// both want the same tile, the lower id wins and the other waits
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 0, 0 }, { 3u, 1u });
	entt::entity const first = test_spawn(registry, zone, { 0, 0 });
	entt::entity const second = test_spawn(registry, zone, { 2, 0 });
	test_character_walk_x(registry, first, 1);
	test_character_walk_x(registry, second, 1);

	// act
	test_tick(registry);

	// check
	CHECK(test_position(registry, first) == i32v2 { 1, 0 });
	CHECK(test_position(registry, second) == i32v2 { 2, 0 });
	CHECK(
		registry.get<csim::CharacterComponentMovement>(second)
		.blockedTicks == 1u
	);

	csim::character_destroy(registry, first);
	csim::character_destroy(registry, second);
	csim::zone_destroy(zone);
}
