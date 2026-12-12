#pragma once

#include <sim/path.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- vehicle
// -----------------------------------------------------------------------------
// a body of square cars moving along a route of tiles, with an inside people
//   ride in
// it decides nothing itself: whoever controls it gives it a route and orders

namespace csim
{
	// width and length of one car, in tiles
	static constexpr i32 skVehicleCarSize = 4;

	// speeds are in sixteenths of a tile per tick
	static constexpr u32 skVehicleSpeedUnit = 16u;

	struct Vehicle {
		u64 id;

		auto operator<=>(Vehicle const &) const = default;
	};

	enum struct VehicleCondition : u8 {
		Working,
		// stopped where it is until mended
		BrokenDown,
		Wrecked,
	};

	struct VehicleCreateInfo {
		std::string name;
		// what it drives on
		Zone zone;
		// one behind the other
		u32 cars;
		// in sixteenths of a tile per tick, and per tick each tick
		u32 topSpeed;
		u32 acceleration;
		u32 braking;
		// comes to a stop at every turn of its route, and takes a tick to turn
		//   there, as a car at a crossing does
		bool turnsInPlace { false };
	};

	// the way a vehicle goes, from its start to its end
	struct VehicleRoute {
		// top left tile of the front car at every point, each next to the one
		//   before
		std::vector<i32v2> tiles;
		// the last tile is next to the first, so that cars behind the start
		//   are at the end
		bool loops;
	};

	// what whoever controls the vehicle wants of it
	struct VehicleOrder {
		// in sixteenths of a tile per tick
		u32 speed { 0u };
		// where along the route the front car should come to a stop, if
		//   anywhere
		std::optional<u32> stopAt {};
	};

	struct VehicleData {
		VehicleCreateInfo info;
		// inside, along the vehicle from its back to its front
		Zone inside;
		ZoneRegion insideRegion;
		WorldSite site;
		VehicleRoute route;
		// counts changes of route
		u32 routeVersion;
		// where the front car is along the route, now and a tick ago, past the
		//   end of a route that doesn't loop while the cars behind follow
		u32 cursor;
		u32 previousCursor;
		// in sixteenths of a tile per tick, and the part of a tile moved
		u32 speed;
		u32 progress;
		VehicleOrder order;
		VehicleCondition condition;
		// off the road, such as in a depot
		bool stored;
		// the turn of the route it last turned at, and whether it turned there
		//   during the last tick
		std::optional<u32> turnedAt {};
		bool turning {};
	};

	[[nodiscard]]
	auto vehicle_create(
		VehicleCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Vehicle;

	// nobody may be inside
	auto vehicle_destroy(Vehicle const vehicle) -> void;

	[[nodiscard]]
	auto vehicle_valid(Vehicle const vehicle) -> bool;

	// every live vehicle, in creation order
	[[nodiscard]]
	auto vehicles() -> srat::slice<Vehicle const>;

	[[nodiscard]]
	auto vehicle_data(Vehicle const vehicle) -> VehicleData const &;

	// returns the vehicle the zone is the inside of, if any
	[[nodiscard]]
	auto vehicle_of_zone(Zone const zone) -> std::optional<Vehicle>;

	// puts it on the route, standing with its front at the cursor
	auto vehicle_route_set(
		Vehicle const vehicle,
		VehicleRoute const & route,
		u32 const cursor
	) -> void;

	auto vehicle_order_set(
		Vehicle const vehicle,
		VehicleOrder const & order
	) -> void;

	// takes it off the road, or puts it back
	auto vehicle_store(Vehicle const vehicle, bool const stored) -> void;

	auto vehicle_condition_set(
		Vehicle const vehicle,
		VehicleCondition const condition
	) -> void;

	// returns where along the route the last car is all the way past the end
	[[nodiscard]]
	auto vehicle_route_end(Vehicle const vehicle) -> u32;

	// returns the top left tile of one of the cars, counted from the front,
	//   when the front is at the cursor
	[[nodiscard]]
	auto vehicle_car_position(
		Vehicle const vehicle,
		u32 const cursor,
		u32 const car
	) -> i32v2;

	// -- for whoever moves vehicles

	// moves the front car to the cursor, at the speed it went there with
	auto vehicle_move(
		Vehicle const vehicle,
		u32 const cursor,
		u32 const speed,
		u32 const progress
	) -> void;

	// notes the vehicle turning at the turn of its route it stands at
	auto vehicle_turn(Vehicle const vehicle, bool const turning) -> void;

	// returns true if its route changes direction at the point, which never
	//   happens at either end
	[[nodiscard]]
	auto vehicle_route_turns_at(Vehicle const vehicle, u32 const at) -> bool;
}
