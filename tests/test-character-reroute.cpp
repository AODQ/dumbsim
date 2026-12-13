#include <sim/character.hpp>
#include <sim/path.hpp>
#include <sim/speech.hpp>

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

// an open row along the top and a room along the bottom, joined by a short
//   corridor down x = 2 and a longer way round down x = 8
static
auto test_two_corridors_create() -> csim::Zone
{
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "two corridors",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 12u, 12u },
			.fill = skTestFloor,
		}
	);
	for (i32 y = 1; y <= 8; ++y) {
		for (i32 x = 0; x < 12; ++x) {
			if (x == 2 || x == 8) { continue; }
			csim::zone_tile_set(zone, { x, y }, skTestWall);
		}
	}
	return zone;
}

// fills the short corridor from its top down to `yMax` with things that never
//   move, the way a line of people stands in it
static
auto test_line_fill(csim::Zone const zone, i32 const yMax) -> void
{
	for (i32 y = 1; y <= yMax; ++y) {
		csim::Occupant const thing { .entity = 9000u + static_cast<u32>(y) };
		REQUIRE(csim::zone_occupy(zone, { 2, y }, thing));
	}
}

static
auto test_line_clear(csim::Zone const zone, i32 const yMax) -> void
{
	for (i32 y = 1; y <= yMax; ++y) {
		csim::Occupant const thing { .entity = 9000u + static_cast<u32>(y) };
		csim::zone_vacate(zone, { 2, y }, thing);
	}
}

// returns true if any step of the path goes down the long way round
static
auto test_goes_round(srat::slice<i32v2 const> const steps) -> bool
{
	return std::ranges::any_of(
		steps, [](i32v2 const step) { return step.x == 8; }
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
	csim::characters_move_intent(registry, sOwned.executor);
	csim::characters_move_resolve(
		csim::CharactersMoveResolveInfo {
			.registry = registry,
			.executor = sOwned.executor,
			.timestamp = {},
		}
	);
	csim::speech_clear();
}

// spawns a walker at the top of the short corridor, heading for the room
//   below it the short way, as if nobody were there
static
auto test_walker_create(
	entt::registry & registry,
	csim::Zone const zone,
	csim::PathScratch const scratch
) -> entt::entity
{
	entt::entity const walker = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = { 2, 0 } },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = { .zone = zone, .position = { 2, 0 } },
			.dst = { .zone = zone, .position = { 2, 10 } },
			.scratch = scratch,
		}
	);
	REQUIRE(!steps.empty());
	csim::character_path_set(registry, walker, steps);
	return walker;
}

// ticks the walker along, letting it look for a way round as travel does
static
auto test_walk(
	entt::registry & registry,
	entt::entity const walker,
	csim::PathScratch const scratch,
	u32 const ticks
) -> void
{
	for (u32 tick = 0u; tick < ticks; ++tick) {
		test_tick(registry);
		bool const rerouted = csim::character_reroute(
			csim::CharacterRerouteInfo {
				.registry = registry,
				.character = walker,
				.scratch = scratch,
				.timestamp = {},
			}
		);
		static_cast<void>(rerouted);
	}
}

// -----------------------------------------------------------------------------
// -- path
// -----------------------------------------------------------------------------

TEST_CASE("path [minding the crowd goes the long way round a packed line]") {
	// arrange
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 8);
	csim::PathScratch const scratch = csim::path_scratch_create();
	csim::ZonePathFindInfo info {
		.zone = zone,
		.src = { 2, 0 },
		.dst = { 2, 10 },
		.scratch = scratch,
	};

	// act
	bool const plainRound = test_goes_round(csim::zone_path_find(info));
	info.crowd = {
		.zone = zone, .viewer = { 2, 0 }, .radius = 20,
	};
	bool const crowdRound = test_goes_round(csim::zone_path_find(info));

	// check
	CHECK(!plainRound);
	CHECK(crowdRound);

	csim::path_scratch_destroy(scratch);
	test_line_clear(zone, 8);
	csim::zone_destroy(zone);
}

TEST_CASE("path [a crowd out of sight is not minded]") {
	// arrange
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 8);
	csim::PathScratch const scratch = csim::path_scratch_create();

	// act
	srat::slice<i32v2 const> const steps = csim::zone_path_find(
		csim::ZonePathFindInfo {
			.zone = zone,
			.src = { 2, 0 },
			.dst = { 2, 10 },
			.scratch = scratch,
			.crowd = { .zone = zone, .viewer = { 2, 0 }, .radius = 1 },
		}
	);

	// check
	CHECK(!steps.empty());
	CHECK(!test_goes_round(steps));

	csim::path_scratch_destroy(scratch);
	test_line_clear(zone, 8);
	csim::zone_destroy(zone);
}

TEST_CASE("path [steps cost counts the crowd on them]") {
	// arrange
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 2);
	std::vector<csim::ZonePosition> const steps {
		{ .zone = zone, .position = { 2, 1 } },
		{ .zone = zone, .position = { 2, 2 } },
		{ .zone = zone, .position = { 2, 3 } },
	};
	csim::PathStepsCostInfo info {
		.src = { .zone = zone, .position = { 2, 0 } },
		.steps = { steps.data(), steps.size() },
	};

	// act
	u32 const plain = csim::path_steps_cost(info);
	info.crowd = { .zone = zone, .viewer = { 2, 0 }, .radius = 20 };
	u32 const crowded = csim::path_steps_cost(info);

	// check
	CHECK(plain == 3u * csim::skPathCostStraight);
	CHECK(crowded == plain + 2u * csim::skPathCostCrowd);

	test_line_clear(zone, 2);
	csim::zone_destroy(zone);
}

TEST_CASE("path [a search past its visit budget finds no way]") {
	// arrange
	csim::Zone const zone = test_two_corridors_create();
	csim::PathScratch const scratch = csim::path_scratch_create();
	csim::WorldPathFindInfo info {
		.src = { .zone = zone, .position = { 2, 0 } },
		.dst = { .zone = zone, .position = { 2, 10 } },
		.scratch = scratch,
		.visitMax = 4u,
	};

	// act
	bool const starved = csim::world_path_find(info).empty();
	info.visitMax = 4096u;
	bool const found = !csim::world_path_find(info).empty();

	// check
	CHECK(starved);
	CHECK(found);

	csim::path_scratch_destroy(scratch);
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- reroute
// -----------------------------------------------------------------------------

TEST_CASE("character [a walker stuck behind a long line goes round it]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 8);
	csim::PathScratch const scratch = csim::path_scratch_create();
	entt::entity const walker = test_walker_create(registry, zone, scratch);

	// act
	test_walk(registry, walker, scratch, 60u);

	// check
	auto const & movement = (
		registry.get<csim::CharacterComponentMovement>(walker)
	);
	csim::ZonePosition const at = (
		registry.get<csim::CharacterComponentPosition>(walker).value
	);
	CHECK(at.position == i32v2 { 2, 10 });
	CHECK(movement.reroutesTotal == 1u);
	CHECK(movement.queuedTicks == 0u);

	csim::character_destroy(registry, walker);
	csim::path_scratch_destroy(scratch);
	test_line_clear(zone, 8);
	csim::zone_destroy(zone);
}

TEST_CASE("character [a walker waits out a short line]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 1);
	csim::PathScratch const scratch = csim::path_scratch_create();
	entt::entity const walker = test_walker_create(registry, zone, scratch);

	// act
	test_walk(registry, walker, scratch, 30u);

	// check
	auto const & movement = (
		registry.get<csim::CharacterComponentMovement>(walker)
	);
	csim::ZonePosition const at = (
		registry.get<csim::CharacterComponentPosition>(walker).value
	);
	CHECK(at.position == i32v2 { 2, 0 });
	CHECK(movement.queuedTicks >= csim::skCharacterPaceWindow);
	CHECK(movement.reroutesTotal == 0u);

	csim::character_destroy(registry, walker);
	csim::path_scratch_destroy(scratch);
	test_line_clear(zone, 1);
	csim::zone_destroy(zone);
}

TEST_CASE("character [a walker reroutes only so many times a trip]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_two_corridors_create();
	test_line_fill(zone, 8);
	csim::PathScratch const scratch = csim::path_scratch_create();
	entt::entity const walker = test_walker_create(registry, zone, scratch);
	registry.get<csim::CharacterComponentPath>(walker).reroutes = (
		csim::skCharacterRerouteMax
	);

	// act
	test_walk(registry, walker, scratch, 30u);

	// check
	csim::ZonePosition const at = (
		registry.get<csim::CharacterComponentPosition>(walker).value
	);
	CHECK(at.position == i32v2 { 2, 0 });
	CHECK(
		registry.get<csim::CharacterComponentMovement>(walker).reroutesTotal
		== 0u
	);

	csim::character_destroy(registry, walker);
	csim::path_scratch_destroy(scratch);
	test_line_clear(zone, 8);
	csim::zone_destroy(zone);
}
