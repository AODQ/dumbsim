#include <render/transit.hpp>

#include <algorithm>
#include <cmath>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// tiles ahead and behind that a car's heading is taken between
static constexpr f32 skImplRenderTransitTurn = 2.0f;

// returns the middle of a car at a point along the route
static
auto impl_render_transit_middle(
	csim::TransitLineCreateInfo const & info,
	f32 const along
) -> f32v2
{
	f32 const length = static_cast<f32>(info.route.size());
	f32 const wrapped = std::fmod(std::fmod(along, length) + length, length);
	usize const at = std::min(
		static_cast<usize>(wrapped),
		info.route.size() - 1u
	);
	f32 const within = wrapped - static_cast<f32>(at);
	i32v2 const origin = csim::zone_world_origin(info.zone);
	i32v2 const from = origin + info.route[at];
	i32v2 const to = origin + info.route[(at + 1u) % info.route.size()];
	f32 const half = static_cast<f32>(csim::skTransitCarSize) * 0.5f;
	i32v2 const step = to - from;
	return {
		static_cast<f32>(from.x) + static_cast<f32>(step.x) * within + half,
		static_cast<f32>(from.y) + static_cast<f32>(step.y) * within + half,
	};
}

// -----------------------------------------------------------------------------
// -- transit
// -----------------------------------------------------------------------------

auto csim::render_transit_car(
	TransitVehicle const vehicle,
	u32 const car,
	f32 const tickFraction
) -> RenderTransitCar
{
	// -- how far along the route it is
	TransitVehicleData const & data = transit_vehicle_data(vehicle);
	TransitLineCreateInfo const & info = transit_line_info(data.line);
	VehicleData const & moving = vehicle_data(data.vehicle);
	f32 const moved = static_cast<f32>(moving.cursor - moving.previousCursor);
	f32 const along = (
		static_cast<f32>(moving.previousCursor)
		+ moved * std::clamp(tickFraction, 0.0f, 1.0f)
		- static_cast<f32>(car) * static_cast<f32>(skTransitCarSize)
	);

	// -- headed from a little behind to a little ahead
	f32v2 const ahead = (
		impl_render_transit_middle(info, along + skImplRenderTransitTurn)
	);
	f32v2 const behind = (
		impl_render_transit_middle(info, along - skImplRenderTransitTurn)
	);
	f32v2 const offset { ahead.x - behind.x, ahead.y - behind.y };
	f32 const distance = std::sqrt(offset.x * offset.x + offset.y * offset.y);
	f32v2 const heading = (
		distance > 0.0f
		? f32v2 { offset.x / distance, offset.y / distance }
		: f32v2 { 1.0f, 0.0f }
	);
	return {
		.middle = impl_render_transit_middle(info, along),
		.heading = heading,
		.hidden = (
			data.parked
			|| along < 0.0f
			|| along >= static_cast<f32>(info.route.size())
		),
	};
}

auto csim::render_transit_inside(
	TransitVehicle const vehicle,
	i32v2 const position,
	f32 const tickFraction
) -> f32v2
{
	// -- the car, with the front one at the far end inside
	TransitVehicleData const & data = transit_vehicle_data(vehicle);
	i32 const cars = static_cast<i32>(transit_line_info(data.line).cars);
	i32 const car = std::clamp(
		cars - 1 - position.x / skTransitCarSize,
		0,
		cars - 1
	);
	RenderTransitCar const place = (
		render_transit_car(vehicle, static_cast<u32>(car), tickFraction)
	);

	// -- along the car and across it, from its middle
	f32 const half = static_cast<f32>(skTransitCarSize - 1) * 0.5f;
	f32 const along = static_cast<f32>(position.x % skTransitCarSize) - half;
	f32 const across = static_cast<f32>(position.y) - half;
	f32v2 const heading = place.heading;
	return {
		place.middle.x + heading.x * along - heading.y * across - 0.5f,
		place.middle.y + heading.y * along + heading.x * across - 0.5f,
	};
}
