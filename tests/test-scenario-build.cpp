#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character.hpp>
#include <sim/lore.hpp>
#include <sim/schedule.hpp>

#include <doctest/doctest.h>

#include <string>

// -----------------------------------------------------------------------------
// -- scenario build
// -----------------------------------------------------------------------------

namespace
{
	// what a built town is, to tell two apart
	struct TestBuildResult {
		u64 hash;
		usize characters;
		usize bonds;
		usize lore;
	};

	// builds the scenario in one go, or a sliver at a time, and destroys it
	auto test_build(
		csim::ScenarioKind const kind,
		u32 const historyYears,
		bool const sliced
	) -> TestBuildResult
	{
		entt::registry registry;
		csim::Schedule const schedule = csim::schedule_create();
		csim::ScenarioCreateInfo const createInfo {
			.kind = kind,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
			.historyYears = historyYears,
		};
		csim::Scenario scenario {};
		if (!sliced) {
			scenario = csim::scenario_create(createInfo);
		} else {
			// -- no time at all still builds a piece each step, and never
			//   goes back
			csim::ScenarioBuild * const build = (
				csim::scenario_build_begin(createInfo)
			);
			f32 fraction = 0.0f;
			u32 steps = 0u;
			while (!csim::scenario_build_step(*build, 0.0)) {
				csim::ScenarioBuildProgress const progress = (
					csim::scenario_build_progress(*build)
				);
				CHECK(progress.fraction >= fraction);
				CHECK(progress.fraction <= 1.0f);
				CHECK(!progress.stage.empty());
				fraction = progress.fraction;
				steps += 1u;
			}
			CHECK(steps > 100u);
			CHECK(csim::scenario_build_progress(*build).fraction == 1.0f);
			scenario = csim::scenario_build_end(build);
		}
		TestBuildResult const result {
			.hash = csim::characters_state_hash(registry),
			.characters = csim::scenario_characters(scenario).size(),
			.bonds = csim::bonds().size(),
			.lore = csim::lore_entries().size(),
		};
		csim::scenario_destroy(scenario);
		csim::schedule_destroy(schedule);
		return result;
	}

	auto test_build_same(
		csim::ScenarioKind const kind,
		u32 const historyYears
	) -> void
	{
		TestBuildResult const whole = test_build(kind, historyYears, false);
		TestBuildResult const sliced = test_build(kind, historyYears, true);
		CHECK(whole.characters > 0u);
		CHECK(whole.bonds > 0u);
		CHECK(whole.lore > 0u);
		CHECK(sliced.hash == whole.hash);
		CHECK(sliced.characters == whole.characters);
		CHECK(sliced.bonds == whole.bonds);
		CHECK(sliced.lore == whole.lore);
	}
}

TEST_CASE("scenario build [a sliver at a time, the same as all at once]") {
	SUBCASE("a town with a year of history") {
		test_build_same(csim::ScenarioKind::SmallTown, 1u);
	}
	SUBCASE("a generated city, made up as it is") {
		test_build_same(csim::ScenarioKind::City, 0u);
	}
}

TEST_CASE("scenario build [stopped part way, leaves nothing behind]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::ScenarioCreateInfo const createInfo {
		.kind = csim::ScenarioKind::SmallTown,
		.registry = registry,
		.schedule = schedule,
		.worldSeed = 1u,
		.historyYears = 2u,
	};

	// act, stopping as the past is played out
	csim::ScenarioBuild * const build = csim::scenario_build_begin(createInfo);
	while (true) {
		REQUIRE(!csim::scenario_build_step(*build, 0.0));
		std::string const stage {
			csim::scenario_build_progress(*build).stage
		};
		if (stage == "playing out the past") { break; }
	}
	for (u32 step = 0u; step < 50u; ++step) {
		REQUIRE(!csim::scenario_build_step(*build, 0.0));
	}
	CHECK(csim::lore_clock_offset() != 0);
	csim::scenario_build_cancel(build);
	csim::schedule_destroy(schedule);

	// assert
	CHECK(csim::lore_clock_offset() == 0);
	CHECK(csim::bonds().size() == 0u);
	CHECK(csim::lore_entries().size() == 0u);
	CHECK(registry.view<entt::entity>().size() == 0u);
}
