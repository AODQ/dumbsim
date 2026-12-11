#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <unordered_map>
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
	static constexpr i32 skTransitCarSize = 4;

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
// a moving zone that people ride in, apart from the zones people walk between

namespace csim
{
	struct TransitVehicleData {
		TransitLine line;
		// inside, along the vehicle from its back to its front
		Zone zone;
		ZoneRegion inside;
		WorldSite site;
		// where its front car is along the route, now and a tick ago, past the
		//   end of it while the cars behind still enter the depot
		u32 cursor;
		u32 previousCursor;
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
	};

	[[nodiscard]]
	auto transit_vehicle_data(
		TransitVehicle const vehicle
	) -> TransitVehicleData const &;

	// returns the vehicle the zone is the inside of, if any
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

	// people aboard a vehicle
	struct TransitAboard {
		u32 count;
		// how many want off at each call
		std::vector<u32> alighting;
	};

	// where people want to get on and off
	struct TransitDemand {
		// how many wait at each call, by line id
		std::unordered_map<u64, std::vector<u32>> waiting;
		// by vehicle id
		std::unordered_map<u64, TransitAboard> aboard;
	};

	struct TransitVehiclesMoveInfo {
		CalendarTimestamp timestamp;
		TransitDemand const & demand;
		// index of the calling worker, from executor_worker_index
		u32 worker;
	};

	// moves every vehicle along, stopping only where anyone gets on or off,
	//   and sends vehicles out of the depot as they are needed
	auto transit_vehicles_move(
		TransitVehiclesMoveInfo const & moveInfo
	) -> void;
}

// -----------------------------------------------------------------------------
// -- transit trip
// -----------------------------------------------------------------------------

namespace csim
{
	struct TransitRide {
		TransitLine line;
		u32 boardCall;
		u32 alightCall;
	};

	struct TransitTrip {
		// in order, empty when walking all the way is best
		std::vector<TransitRide> rides;
		// about how long it takes, waiting included
		CalendarDuration time;
		// how much longer it may take when just missing the first vehicle
		CalendarDuration spare;
	};

	struct TransitTripPlanInfo {
		ZonePosition from;
		ZoneRegion to;
		// walking speed
		u32 speed;
		// the vehicle already riding in, if any
		std::optional<TransitVehicle> riding;
		// walks all the way
		bool onFoot = false;
	};

	// returns the quickest way there
	[[nodiscard]]
	auto transit_trip_plan(TransitTripPlanInfo const & planInfo) -> TransitTrip;
}
