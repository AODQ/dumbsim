#include <scenario/scenario.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-watch.hpp>
#include <sim/crime-plan.hpp>
#include <sim/door.hpp>
#include <sim/executor.hpp>
#include <sim/household.hpp>
#include <sim/house.hpp>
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

// -----------------------------------------------------------------------------
// -- at a door
// -----------------------------------------------------------------------------

TEST_CASE("character facing [a burglar faces the door it tries or picks]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
	);
	srat::slice<csim::Household const> const live = csim::households();
	entt::entity const thief = csim::household_members(live[0])[0];
	entt::entity const victim = csim::household_members(live[9])[0];
	csim::WorldSite const home = csim::household_home(live[9]);
	csim::character_inclination_shift(registry, thief, 100);
	REQUIRE(csim::crime_plan(registry, thief, victim, home, {}));
	csim::House const * const house = csim::house_of_site(home);
	REQUIRE(house);
	csim::ZonePosition const door = csim::house_door(*house).tile;

	// act
	// -- whether it was at the door a whole tick, so facing had its turn
	auto const atDoor = [&]() {
		auto const & burglar = (
			registry.get<csim::CharacterComponentBurglar>(thief)
		);
		csim::CrimePlanStep const * const step = (
			csim::crime_plan_step(burglar.plan)
		);
		return (
			burglar.atDoor
			&& step
			&& (
				step->kind == csim::CrimePlanStepKind::TryDoor
				|| step->kind == csim::CrimePlanStepKind::PickLock
			)
		);
	};
	u32 checked = 0u;
	bool before = false;
	u64 const ticks = csim::calendar_days(10u).ticks;
	for (u64 tick = 0u; tick < ticks && checked < 5u; ++tick) {
		// -- the house kept locked until it gets to picking the lock, so there
		//   is no way in to walk towards
		{
			auto const & burglar = (
				registry.get<csim::CharacterComponentBurglar>(thief)
			);
			csim::CrimePlanStep const * const step = (
				csim::crime_plan_step(burglar.plan)
			);
			bool const picking = (
				step && step->kind == csim::CrimePlanStepKind::PickLock
			);
			bool const after = (
				!step
				|| step->kind == csim::CrimePlanStepKind::Enter
				|| step->kind == csim::CrimePlanStepKind::Take
				|| step->kind == csim::CrimePlanStepKind::Leave
			);
			if (!picking && !after) { csim::site_lock_set(home, true); }
		}

		// -- with something behind it to look at instead, as looking around
		//   leaves behind, which would turn anyone else away from the door
		if (before) {
			csim::ZonePosition const at = (
				registry.get<csim::CharacterComponentPosition>(thief).value
			);
			i32v2 const toDoor = door.position - at.position;
			registry.get<csim::CharacterComponentWatch>(thief).stare = (
				csim::ZonePosition {
					.zone = at.zone,
					.position = at.position - toDoor - toDoor - toDoor - toDoor,
				}
			);
		}
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
				.runInParallel = true,
			}
		);
		bool const now = atDoor();
		if (before && now) {
			// assert
			csim::ZonePosition const at = (
				registry.get<csim::CharacterComponentPosition>(thief).value
			);
			i32v2 const toDoor = door.position - at.position;
			i32v2 const faces = (
				registry.get<csim::CharacterComponentFacing>(thief).direction
			);
			CHECK(toDoor.x * faces.x + toDoor.y * faces.y > 0);
			checked += 1u;
		}
		before = now;
	}
	CHECK(checked > 0u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
