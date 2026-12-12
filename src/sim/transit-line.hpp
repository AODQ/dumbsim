#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/vehicle.hpp>
#include <sim/workplace.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- transit line
// -----------------------------------------------------------------------------
// vehicles going out from a depot, round a closed route and back into it,
//   calling at the stops where anyone gets on or off

namespace csim
{
	enum struct TransitKind : u8 {
		// hanging from a rail above the streets
		Suspended,
		Underground,
	};

	// width and length of one car of a vehicle, in tiles
	static constexpr i32 skTransitCarSize = skVehicleCarSize;

	struct TransitLine {
		u64 id;

		auto operator<=>(TransitLine const &) const = default;
	};

	struct TransitVehicle {
		u64 id;

		auto operator<=>(TransitVehicle const &) const = default;
	};

	// where vehicles stop for people to get on and off
	struct TransitCall {
		std::string name;
		// where people wait
		ZoneRegion platform;
		// where along the route the front car stops
		u32 routeIndex;
	};

	struct TransitLineCreateInfo {
		std::string name;
		TransitKind kind;
		Zone zone;
		// top left tile of the front car at every tile of the way, each next to
		//   the one before, and the last next to the first
		// the depot is where it starts and ends
		std::vector<i32v2> route;
		// in the order they are passed
		std::vector<TransitCall> calls;
		// the whole fleet, which waits in the depot until sent out
		u32 vehicleCount;
		// cars each vehicle is made of, one behind the other
		u32 cars;
		// tiles moved per tick
		u32 speed;
		// ticks from pulling in at a call to leaving it, the first of which the
		//   doors are shut
		CalendarDuration dwell;
		u32 seats;
		// where vehicles leaving post how long their lap should take, or a zero
		//   id
		u64 lapChannel;
	};

	// creates the line with all of its vehicles in the depot
	[[nodiscard]]
	auto transit_line_create(
		TransitLineCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> TransitLine;

	// nobody may be on any of its vehicles
	auto transit_line_destroy(TransitLine const line) -> void;

	[[nodiscard]]
	auto transit_line_valid(TransitLine const line) -> bool;

	// every live line, in creation order
	[[nodiscard]]
	auto transit_lines() -> srat::slice<TransitLine const>;

	// changes whenever a line comes or goes
	[[nodiscard]]
	auto transit_lines_version() -> u64;

	[[nodiscard]]
	auto transit_line_info(
		TransitLine const line
	) -> TransitLineCreateInfo const &;

	[[nodiscard]]
	auto transit_line_vehicles(
		TransitLine const line
	) -> srat::slice<TransitVehicle const>;

	// returns about how long riding from one call to a later one takes, going
	//   by recent laps, or nothing when it isn't later
	[[nodiscard]]
	auto transit_line_ride_time(
		TransitLine const line,
		u32 const fromCall,
		u32 const toCall
	) -> std::optional<CalendarDuration>;

	// returns the time between two vehicles, going by recent laps
	[[nodiscard]]
	auto transit_line_headway(TransitLine const line) -> CalendarDuration;

	struct TransitLineStatus {
		// vehicles out of the depot, and how many should be
		u32 running;
		u32 wanted;
		// about how long a lap takes lately
		CalendarDuration lap;
	};

	[[nodiscard]]
	auto transit_line_status(TransitLine const line) -> TransitLineStatus;
}

// -----------------------------------------------------------------------------
// -- transit vehicle
// -----------------------------------------------------------------------------
// a vehicle serving a line

namespace csim
{
	struct TransitVehicleData {
		TransitLine line;
		// what moves, and is ridden in
		Vehicle vehicle;
		// the call it stands at, if any, and until when
		std::optional<u32> call;
		CalendarTimestamp departs;
		// the call it comes to next or stands at, one past the last once it is
		//   headed for the depot
		u32 nextCall;
		// waiting in the depot, since when
		bool parked;
		CalendarTimestamp parkedAt;
		// when it last left the depot
		CalendarTimestamp leftAt;
		// who sits in the cab, if anyone
		entt::entity driver { entt::null };
	};

	[[nodiscard]]
	auto transit_vehicle_data(
		TransitVehicle const vehicle
	) -> TransitVehicleData const &;

	// returns the line's vehicle the zone is the inside of, if any
	[[nodiscard]]
	auto transit_vehicle_of_zone(
		Zone const zone
	) -> std::optional<TransitVehicle>;

	// returns the top left tile of one of the cars, counted from the front,
	//   when the front is at the point along the route
	[[nodiscard]]
	auto transit_line_car_position(
		TransitLine const line,
		u32 const cursor,
		u32 const car
	) -> i32v2;
}

// -----------------------------------------------------------------------------
// -- transit line service
// -----------------------------------------------------------------------------
// how a line is being run, kept by whoever runs it

namespace csim
{
	struct TransitLineService {
		// how long the last few laps took, in ticks, latest last
		std::vector<u64> laps;
		// how long a lap takes, as last posted
		u64 lapTime;
		u32 running;
		u32 wanted;
		// when a vehicle last left the depot, if any did yet
		std::optional<CalendarTimestamp> sentAt;
		// where its drivers work, if it needs any
		std::optional<Workplace> depot {};
	};

	[[nodiscard]]
	auto transit_line_service(TransitLine const line) -> TransitLineService &;

	[[nodiscard]]
	auto transit_vehicle_data_mut(
		TransitVehicle const vehicle
	) -> TransitVehicleData &;
}
