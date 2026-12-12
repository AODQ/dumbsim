#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/transit-line.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- transit trip
// -----------------------------------------------------------------------------
// the quickest way somewhere, riding lines and walking between them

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

	// works out the ways between every stop, once the lines are all there
	// must be done again whenever lines come or go
	auto transit_network_build() -> void;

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
