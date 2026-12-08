#pragma once

#include <sim/zone.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- scenario
// -----------------------------------------------------------------------------
// small hand-built worlds that exercise a specific part of the simulation

namespace csim
{
	struct ScenarioDoorwayCreateInfo {
		u64 worldSeed;
		// half start on each side of the wall
		u32 crowdSize;
	};

	// two crowds on either side of a wall, each heading to the other side
	// through a single one tile doorway
	struct ScenarioDoorway {
		Zone zone;
		std::vector<entt::entity> characters;
	};

	[[nodiscard]]
	auto scenario_doorway_create(
		entt::registry & registry,
		ScenarioDoorwayCreateInfo const & createInfo
	) -> ScenarioDoorway;

	auto scenario_doorway_destroy(
		entt::registry & registry,
		ScenarioDoorway const & scenario
	) -> void;
}
