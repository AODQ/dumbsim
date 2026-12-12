#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>
#include <sim/vehicle.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   Vehicle, Occupant
// reads
//   Tile

// -----------------------------------------------------------------------------
// -- traffic
// -----------------------------------------------------------------------------
// every vehicle on the road at once: speeding up and braking as their orders
//   ask, waiting at gates such as crosswalks, and keeping clear of whatever is
//   ahead, or running into it when they can't stop in time

namespace csim
{
	// a vehicle running into something
	struct TrafficContact {
		Vehicle vehicle;
		// another vehicle, or a zero id
		Vehicle other;
		// a person, or entt::null
		entt::entity person;
		ZonePosition position;
		// in sixteenths of a tile per tick
		u32 speed;
		CalendarTimestamp timestamp;
	};

	struct TrafficDriveInfo {
		CalendarTimestamp timestamp;
	};

	// moves every vehicle on the road for a tick
	auto traffic_drive(TrafficDriveInfo const & driveInfo) -> void;

	// returns how far the vehicle can see ahead along its route before
	//   anything is in the way, in tiles
	[[nodiscard]]
	auto traffic_clear_ahead(Vehicle const vehicle) -> u32;

	// returns how far the vehicle goes before coming to a stop if it brakes
	//   from now on, in tiles
	[[nodiscard]]
	auto traffic_stopping_distance(Vehicle const vehicle) -> u32;

	// every time a vehicle ran into something, oldest first
	[[nodiscard]]
	auto traffic_contacts() -> srat::slice<TrafficContact const>;

	// forgets what it knows about every vehicle, letting go of any gates
	auto traffic_clear() -> void;

	// adds the traffic system to the schedule
	auto traffic_schedule_add(Schedule const schedule) -> void;
}
