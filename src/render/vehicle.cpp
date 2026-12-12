#include <render/vehicle.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns the step of length one, or nothing for none
static
auto impl_render_vehicle_unit(f32v2 const step) -> f32v2
{
	f32 const length = std::sqrt(step.x * step.x + step.y * step.y);
	if (length <= 0.0f) { return { 0.0f, 0.0f }; }
	return { step.x / length, step.y / length };
}

static
auto impl_render_vehicle_step(i32v2 const from, i32v2 const to) -> f32v2
{
	return impl_render_vehicle_unit(
		{ static_cast<f32>(to.x - from.x), static_cast<f32>(to.y - from.y) }
	);
}

// returns the way the route comes into the point, or leaves it at the start
static
auto impl_render_vehicle_into(
	std::vector<i32v2> const & tiles,
	usize const at
) -> f32v2
{
	if (tiles.size() < 2u) { return { 1.0f, 0.0f }; }
	if (at == 0u) { return impl_render_vehicle_step(tiles[0], tiles[1]); }
	return impl_render_vehicle_step(tiles[at - 1u], tiles[at]);
}

// returns the way the route leaves the point, or comes into it at the end
static
auto impl_render_vehicle_out_of(
	std::vector<i32v2> const & tiles,
	usize const at
) -> f32v2
{
	if (at + 1u < tiles.size()) {
		return impl_render_vehicle_step(tiles[at], tiles[at + 1u]);
	}
	return impl_render_vehicle_into(tiles, at);
}

// -----------------------------------------------------------------------------
// -- vehicle
// -----------------------------------------------------------------------------

auto csim::render_vehicle_body(
	Vehicle const vehicle,
	f32 const tickFraction
) -> RenderVehicleBody
{
	// -- on the road
	VehicleData const & data = vehicle_data(vehicle);
	std::vector<i32v2> const & tiles = data.route.tiles;
	if (data.stored || tiles.empty()) {
		return { .middle = {}, .heading = { 1.0f, 0.0f }, .hidden = true };
	}

	// -- partway along, which a tick never takes round a turn
	f32 const along = std::clamp(tickFraction, 0.0f, 1.0f);
	usize const last = tiles.size() - 1u;
	usize const at = std::min<usize>(data.cursor, last);
	i32v2 const from = tiles[std::min<usize>(data.previousCursor, last)];
	i32v2 const to = tiles[at];
	i32v2 const origin = zone_world_origin(data.info.zone);
	f32 const half = static_cast<f32>(skVehicleCarSize) * 0.5f;
	f32v2 const middle {
		static_cast<f32>(origin.x)
			+ std::lerp(static_cast<f32>(from.x), static_cast<f32>(to.x), along)
			+ half,
		static_cast<f32>(origin.y)
			+ std::lerp(static_cast<f32>(from.y), static_cast<f32>(to.y), along)
			+ half,
	};

	// -- facing the way it goes, coming round over the tick it turns in
	f32v2 const into = impl_render_vehicle_into(tiles, at);
	f32v2 const outOf = impl_render_vehicle_out_of(tiles, at);
	f32v2 heading = outOf;
	if (data.turning) {
		heading = impl_render_vehicle_unit(
			{
				std::lerp(into.x, outOf.x, along),
				std::lerp(into.y, outOf.y, along),
			}
		);
	} else if (from != to) {
		heading = impl_render_vehicle_step(from, to);
	} else if (
		vehicle_route_turns_at(vehicle, data.cursor)
		&& data.turnedAt != data.cursor
	) {
		heading = into;
	}
	if (heading.x == 0.0f && heading.y == 0.0f) { heading = outOf; }
	return { .middle = middle, .heading = heading, .hidden = false };
}

auto csim::render_vehicle_inside(
	Vehicle const vehicle,
	i32v2 const position,
	f32 const tickFraction
) -> f32v2
{
	// -- along the vehicle from its back and across it, from its middle
	RenderVehicleBody const body = render_vehicle_body(vehicle, tickFraction);
	VehicleData const & data = vehicle_data(vehicle);
	f32 const length = static_cast<f32>(skVehicleCarSize * data.info.cars);
	f32 const width = static_cast<f32>(skVehicleCarSize);
	f32 const along = static_cast<f32>(position.x) - (length - 1.0f) * 0.5f;
	f32 const across = static_cast<f32>(position.y) - (width - 1.0f) * 0.5f;
	f32v2 const heading = body.heading;
	return {
		body.middle.x + heading.x * along - heading.y * across - 0.5f,
		body.middle.y + heading.y * along + heading.x * across - 0.5f,
	};
}
