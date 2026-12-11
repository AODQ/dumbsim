#pragma once

#include <sim/path.hpp>
#include <sim/transit.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- transit
// -----------------------------------------------------------------------------
// visual of vehicles, moving smoothly and turning with their route

namespace csim
{
	struct RenderTransitCar {
		// middle of the car, in world tiles
		f32v2 middle;
		// the way it heads, of length one
		f32v2 heading;
		// inside the depot, where it can't be seen
		bool hidden;
	};

	// returns where one of the vehicle's cars is, counted from the front,
	//   partway through its last tick
	[[nodiscard]]
	auto render_transit_car(
		TransitVehicle const vehicle,
		u32 const car,
		f32 const tickFraction
	) -> RenderTransitCar;

	// returns the top left corner of a tile inside the vehicle, in world
	//   tiles, partway through its last tick
	[[nodiscard]]
	auto render_transit_inside(
		TransitVehicle const vehicle,
		i32v2 const position,
		f32 const tickFraction
	) -> f32v2;
}
