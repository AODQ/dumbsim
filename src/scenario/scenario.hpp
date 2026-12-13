#pragma once

#include <city/city-plan.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>
#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <source_location>
#include <string_view>
#include <vector>

// -----------------------------------------------------------------------------
// -- scenario
// -----------------------------------------------------------------------------
// small hand-built worlds that exercise a specific part of the simulation

namespace csim
{
	enum struct ScenarioKind : u8 {
		// two crowds crossing through a single one tile doorway
		Doorway,
		// people talking in corners, with others listening in
		Eavesdrop,
		// characters idling at home and travelling to meeting regions
		Plaza,
		// a hundred households living along streets around a town center
		SmallTown,
		// five hundred people in full sized houses around a downtown
		MediumTown,
		// two thousand people, half of them living in apartments
		LargeTown,
		// four thousand people in four districts
		HugeTown,
		// a generated town of two and a half thousand, with villages around it
		City,
		// a generated city of six thousand
		Metropolis,
	};

	struct Scenario { u64 id; };

	struct ScenarioCreateInfo {
		ScenarioKind kind;
		entt::registry & registry;
		// receives the systems the scenario needs
		Schedule schedule;
		u64 worldSeed;
		// years of social history to play out before the world begins
		u32 historyYears { 0u };
		// share of homes in the towns and cities that anyone lives in, out
		//   of 100, the rest standing empty
		u32 populationPercent { 100u };
	};

	[[nodiscard]]
	auto scenario_create(
		ScenarioCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Scenario;


	// the same, built a little at a time, such as a little each frame
	struct ScenarioBuild;

	[[nodiscard]]
	auto scenario_build_begin(
		ScenarioCreateInfo const & createInfo
	) -> ScenarioBuild *;

	// builds about the given time of it, at least a piece unless it is done,
	//   returns true once all of it is built
	auto scenario_build_step(
		ScenarioBuild & build,
		f64 const milliseconds
	) -> bool;

	struct ScenarioBuildProgress {
		// what is being built now
		std::string_view stage;
		// how much is built, from zero to one
		f32 fraction;
	};

	[[nodiscard]]
	auto scenario_build_progress(
		ScenarioBuild const & build
	) -> ScenarioBuildProgress;

	// returns the scenario once all of it is built, and frees the build
	[[nodiscard]]
	auto scenario_build_end(
		ScenarioBuild * const build,
		std::source_location loc = std::source_location::current()
	) -> Scenario;

	// stops a build part way, undoing what it built, and frees it
	auto scenario_build_cancel(ScenarioBuild * const build) -> void;

	auto scenario_destroy(Scenario const scenario) -> void;

	[[nodiscard]]
	auto scenario_kind(Scenario const scenario) -> ScenarioKind;

	// returns every zone of the scenario, the ground first
	[[nodiscard]]
	auto scenario_zones(Scenario const scenario) -> std::vector<Zone>;

	// returns the ground zone the scenario takes place on
	[[nodiscard]]
	auto scenario_zone(Scenario const scenario) -> Zone;

	[[nodiscard]]
	auto scenario_zone_regions(
		Scenario const scenario
	) -> srat::slice<ZoneRegion const>;

	// returns the plan the town was generated from, if it was
	[[nodiscard]]
	auto scenario_city_plan(
		Scenario const scenario
	) -> std::optional<CityPlan>;

	[[nodiscard]]
	auto scenario_characters(
		Scenario const scenario
	) -> srat::slice<entt::entity const>;
}
