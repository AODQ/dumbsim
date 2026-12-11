#include <sim/character-facing.hpp>
#include <sim/character.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

// a single character standing in an open zone
struct TestFacing {
	entt::registry registry;
	csim::Zone zone;
	csim::Executor executor;
	entt::entity character;
};

static
auto test_facing_create(TestFacing & facing) -> void
{
	csim::speech_clear();
	facing.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 10u, 10u },
			.fill = skTestFloor,
		}
	);
	facing.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	facing.character = (
		csim::character_create(
			facing.registry,
			csim::CharacterCreateInfo {
				.position = { .zone = facing.zone, .position = { 5, 5 } },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
}

static
auto test_facing_destroy(TestFacing & facing) -> void
{
	csim::character_destroy(facing.registry, facing.character);
	csim::executor_destroy(facing.executor);
	csim::zone_destroy(facing.zone);
}

static
auto test_facing_run(TestFacing & facing) -> i32v2
{
	csim::characters_face(
		csim::CharactersFaceInfo {
			.registry = facing.registry,
			.executor = facing.executor,
			.timestamp = { 10u },
		}
	);
	return (
		facing.registry.get<csim::CharacterComponentFacing>(facing.character)
		.direction
	);
}

TEST_CASE("character facing [starts facing nothing and keeps it]") {
	TestFacing facing;
	test_facing_create(facing);
	CHECK(test_facing_run(facing) == i32v2 { 0, 0 });
	test_facing_destroy(facing);
}

TEST_CASE("character facing [faces its next step, then keeps facing]") {
	// arrange
	TestFacing facing;
	test_facing_create(facing);
	csim::ZonePosition const step {
		.zone = facing.zone,
		.position = { 6, 4 },
	};
	csim::character_path_set(facing.registry, facing.character, { &step, 1u });

	// act
	i32v2 const walking = test_facing_run(facing);
	facing.registry.get<csim::CharacterComponentPath>(facing.character) = {};
	i32v2 const stopped = test_facing_run(facing);

	// check
	CHECK(walking == i32v2 { 1, -1 });
	CHECK(stopped == i32v2 { 1, -1 });

	test_facing_destroy(facing);
}
