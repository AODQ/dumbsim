#pragma once

#include <sim/vehicle.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- vehicle
// -----------------------------------------------------------------------------
// visual of a single car vehicle on the road, such as a van, moving smoothly
//   along its route and turning in place where the route turns

namespace csim
{
	struct RenderVehicleBody {
		// middle of the car, in world tiles
		f32v2 middle;
		// the way it heads, of length one
		f32v2 heading;
		// off the road, where it can't be seen
		bool hidden;
	};

	// returns where the vehicle is partway through its last tick
	[[nodiscard]]
	auto render_vehicle_body(
		Vehicle const vehicle,
		f32 const tickFraction
	) -> RenderVehicleBody;

	// returns the top left corner of a tile inside the vehicle, in world
	//   tiles, partway through its last tick
	[[nodiscard]]
	auto render_vehicle_inside(
		Vehicle const vehicle,
		i32v2 const position,
		f32 const tickFraction
	) -> f32v2;
}
