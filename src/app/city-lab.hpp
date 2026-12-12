#pragma once

#include <scenario/scenario.hpp>

#include <srat/core-math.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- city lab
// -----------------------------------------------------------------------------
// a panel showing how a generated town was planned: its fields, zones, lots
//   and what was built on each

namespace csim
{
	// draws the panel, returns the world tile clicked on its map, if any
	[[nodiscard]]
	auto app_city_lab_panel(Scenario const scenario) -> std::optional<i32v2>;
}
