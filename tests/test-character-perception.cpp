#include <sim/character-activity.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>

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
auto test_spawn(
	entt::registry & registry,
	csim::Zone const zone,
	i32v2 const position
) -> entt::entity
{
	entt::entity const character = (
		csim::character_create(
			registry,
			csim::CharacterCreateInfo {
				.position = { .zone = zone, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
	registry.emplace<csim::CharacterComponentPerception>(character);
	return character;
}

static
auto test_perceive(entt::registry & registry) -> void
{
	// made once, and destroyed at exit before the pool it comes from
	struct Owned {
		csim::Executor executor = csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 4u, .minChunkSize = 1u }
		);

		~Owned() { csim::executor_destroy(executor); }
	};
	static Owned const sOwned {};
	csim::Executor const sExecutor = sOwned.executor;
	csim::characters_perceive(
		csim::CharactersPerceiveInfo {
			.registry = registry,
			.executor = sExecutor,
		}
	);
}

static
auto test_sees(
	entt::registry const & registry,
	entt::entity const viewer,
	entt::entity const target
) -> bool
{
	return (
		registry.get<csim::CharacterComponentPerception>(viewer).sees(target)
	);
}

// -----------------------------------------------------------------------------
// -- perception
// -----------------------------------------------------------------------------

TEST_CASE("character perception [sees within range in the open]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 30u, 5u });
	entt::entity const a = test_spawn(registry, zone, { 0, 2 });
	entt::entity const b = test_spawn(registry, zone, { 10, 2 });

	// act
	test_perceive(registry);

	// check
	CHECK(test_sees(registry, a, b));
	CHECK(test_sees(registry, b, a));
	CHECK_FALSE(test_sees(registry, a, a));

	csim::character_destroy(registry, a);
	csim::character_destroy(registry, b);
	csim::zone_destroy(zone);
}

TEST_CASE("character perception [sees nobody while asleep]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 30u, 5u });
	entt::entity const sleeper = test_spawn(registry, zone, { 0, 2 });
	entt::entity const other = test_spawn(registry, zone, { 10, 2 });
	registry.emplace<csim::CharacterComponentActivity>(sleeper);
	test_perceive(registry);
	REQUIRE(test_sees(registry, sleeper, other));

	// -- falls asleep
	auto & activity = (
		registry.get<csim::CharacterComponentActivity>(sleeper)
	);
	activity.kind = csim::CharacterActivityKind::Sleeping;
	test_perceive(registry);
	CHECK_FALSE(test_sees(registry, sleeper, other));
	CHECK(test_sees(registry, other, sleeper));

	// -- wakes up
	activity.kind = csim::CharacterActivityKind::Idle;
	test_perceive(registry);
	CHECK(test_sees(registry, sleeper, other));

	csim::character_destroy(registry, sleeper);
	csim::character_destroy(registry, other);
	csim::zone_destroy(zone);
}

TEST_CASE("character perception [doesn't see beyond the sight radius]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 30u, 5u });
	entt::entity const a = test_spawn(registry, zone, { 0, 2 });
	entt::entity const b = (
		test_spawn(registry, zone, { csim::skCharacterSightRadius + 1, 2 })
	);

	// act
	test_perceive(registry);

	// check
	CHECK_FALSE(test_sees(registry, a, b));
	CHECK_FALSE(test_sees(registry, b, a));

	csim::character_destroy(registry, a);
	csim::character_destroy(registry, b);
	csim::zone_destroy(zone);
}

TEST_CASE("character perception [walls block sight]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 9u, 3u });
	for (i32 y = 0; y < 3; ++y) {
		csim::zone_tile_set(zone, { 4, y }, skTestWall);
	}
	entt::entity const a = test_spawn(registry, zone, { 0, 1 });
	entt::entity const b = test_spawn(registry, zone, { 8, 1 });

	// act
	test_perceive(registry);

	// check
	CHECK_FALSE(test_sees(registry, a, b));
	CHECK_FALSE(test_sees(registry, b, a));

	csim::character_destroy(registry, a);
	csim::character_destroy(registry, b);
	csim::zone_destroy(zone);
}

TEST_CASE("character perception [other zones aren't seen]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 5u, 5u });
	csim::Zone const other = test_zone_create({ 5u, 5u });
	entt::entity const a = test_spawn(registry, zone, { 1, 1 });
	entt::entity const b = test_spawn(registry, other, { 2, 2 });

	// act
	test_perceive(registry);

	// check
	CHECK_FALSE(test_sees(registry, a, b));

	csim::character_destroy(registry, a);
	csim::character_destroy(registry, b);
	csim::zone_destroy(zone);
	csim::zone_destroy(other);
}

TEST_CASE("character perception [visible characters are ordered by id]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone_create({ 10u, 10u });
	entt::entity const viewer = test_spawn(registry, zone, { 5, 5 });
	entt::entity const c = test_spawn(registry, zone, { 1, 1 });
	entt::entity const d = test_spawn(registry, zone, { 8, 8 });
	entt::entity const e = test_spawn(registry, zone, { 2, 7 });

	// act
	test_perceive(registry);

	// check
	srat::slice<entt::entity const> const visible = (
		registry.get<csim::CharacterComponentPerception>(viewer)
		.visibleCharacters()
	);
	REQUIRE(visible.size() == 3u);
	CHECK(entt::to_integral(visible[0]) < entt::to_integral(visible[1]));
	CHECK(entt::to_integral(visible[1]) < entt::to_integral(visible[2]));

	for (entt::entity const character : { viewer, c, d, e }) {
		csim::character_destroy(registry, character);
	}
	csim::zone_destroy(zone);
}

TEST_CASE("character perception [doesn't see behind its back]") {
	// arrange
	csim::Zone const zone = test_zone_create({ 20u, 20u });
	entt::registry registry;
	entt::entity const viewer = test_spawn(registry, zone, { 10, 10 });
	entt::entity const ahead = test_spawn(registry, zone, { 14, 10 });
	entt::entity const beside = test_spawn(registry, zone, { 10, 13 });
	entt::entity const behind = test_spawn(registry, zone, { 8, 10 });

	// act
	registry.get<csim::CharacterComponentFacing>(viewer).direction = { 1, 0 };
	test_perceive(registry);

	// check
	CHECK(test_sees(registry, viewer, ahead));
	CHECK(test_sees(registry, viewer, beside));
	CHECK_FALSE(test_sees(registry, viewer, behind));
	CHECK(test_sees(registry, behind, viewer));

	// -- until it turns around
	registry.get<csim::CharacterComponentFacing>(viewer).direction = { -1, 0 };
	test_perceive(registry);
	CHECK(test_sees(registry, viewer, behind));

	registry.clear();
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- making people out
// -----------------------------------------------------------------------------

TEST_CASE("character memory [faces only show from the front]") {
	i32v2 const right { 1, 0 };
	CHECK(csim::memory_front_shown(right, { 3, 0 }));
	CHECK(csim::memory_front_shown(right, { 3, 3 }));
	CHECK_FALSE(csim::memory_front_shown(right, { 2, 3 }));
	CHECK_FALSE(csim::memory_front_shown(right, { -3, 0 }));
	CHECK(csim::memory_front_shown({ 0, 0 }, { -3, 0 }));
}

// returns what the viewer knows of the other after having it in view for a
//   while, standing that far away and turned that way
static
auto test_made_out(
	i32 const distance,
	i32v2 const facing,
	u32 const ticks,
	bool const watched = false
) -> csim::MemoryPersonaData
{
	// arrange
	csim::Zone const zone = test_zone_create({ 30u, 10u });
	entt::registry registry;
	entt::entity const viewer = test_spawn(registry, zone, { 5, 5 });
	entt::entity const other = test_spawn(registry, zone, { 5 + distance, 5 });
	registry.emplace<csim::CharacterComponentMemory>(viewer);
	registry.emplace<csim::CharacterComponentWatch>(
		viewer,
		csim::CharacterComponentWatch {
			.subject = watched ? other : entt::entity { entt::null },
		}
	);
	registry.emplace<csim::CharacterComponentAppearance>(
		other,
		csim::CharacterComponentAppearance {
			.value = {
				.face = 7u,
				.voice = 7u,
				.traits = { 0x1249249249249249u },
			},
		}
	);
	registry.get<csim::CharacterComponentFacing>(viewer).direction = { 1, 0 };
	registry.get<csim::CharacterComponentFacing>(other).direction = facing;

	// act
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	for (u64 tick = 1u; tick <= ticks; ++tick) {
		test_perceive(registry);
		csim::characters_memory_perceive(
			csim::CharactersMemoryInfo {
				.registry = registry,
				.executor = executor,
				.timestamp = { tick },
			}
		);
	}
	csim::executor_destroy(executor);

	// -- what is known
	auto const & memory = registry.get<csim::CharacterComponentMemory>(viewer);
	csim::MemoryPersonaData known {};
	for (csim::MemoryInView const & seen : memory.inView()) {
		if (!memory.personas().valid(seen.persona)) { continue; }
		known = memory.personas().data(seen.persona);
	}
	registry.clear();
	csim::zone_destroy(zone);
	return known;
}

TEST_CASE("character memory [it takes a while to make someone out]") {
	i32v2 const towards { -1, 0 };
	i32v2 const away { 1, 0 };
	auto const traits = [](csim::MemoryPersonaData const & data) {
		return data.appearance.traits.count();
	};
	auto const face = [](csim::MemoryPersonaData const & data) {
		return (data.cues & static_cast<u8>(csim::MemoryPersonaCue::Face)) != 0u;
	};

	// -- one thing at a time
	u32 const each = csim::skMemoryTraitTicks;
	CHECK(traits(test_made_out(2, towards, each * 2u)) == 0u);
	CHECK(traits(test_made_out(2, towards, each * 3u)) == 3u);
	CHECK(traits(test_made_out(2, towards, each * 4u)) == 4u);
	CHECK_FALSE(face(test_made_out(2, towards, each * 10u)));

	// -- everything there is to see, and then the face
	csim::MemoryPersonaData const all = test_made_out(2, towards, 80u);
	CHECK(traits(all) == 17u);
	CHECK(face(all));

	// -- less from further away, or behind
	CHECK(traits(test_made_out(4, towards, 80u)) == 11u);
	CHECK(traits(test_made_out(8, towards, 80u)) == 5u);
	CHECK(traits(test_made_out(2, away, 80u)) == 5u);

	// -- and more when watching them closely, twice as fast
	CHECK_FALSE(face(test_made_out(2, towards, 30u)));
	CHECK(face(test_made_out(2, towards, 30u, true)));
	CHECK(face(test_made_out(4, towards, 80u, true)));
	CHECK(traits(test_made_out(8, towards, 80u, true)) == 11u);
	CHECK(traits(test_made_out(4, away, 80u, true)) == 5u);
}
