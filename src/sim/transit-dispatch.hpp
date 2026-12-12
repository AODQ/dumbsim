#pragma once

#include <sim/calendar.hpp>
#include <sim/transit-line.hpp>

#include <srat/core-types.hpp>

#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- transit dispatch
// -----------------------------------------------------------------------------
// running every line: sending vehicles out of the depot and putting them away,
//   and telling them where to stop

namespace csim
{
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
		// by transit vehicle id
		std::unordered_map<u64, TransitAboard> aboard;
	};

	struct TransitLinesRunInfo {
		CalendarTimestamp timestamp;
		TransitDemand const & demand;
		// index of the calling worker, from executor_worker_index
		u32 worker;
	};

	// moves every vehicle along, stopping only where anyone gets on or off,
	//   and sends vehicles out of the depot as they are needed
	auto transit_lines_run(TransitLinesRunInfo const & runInfo) -> void;

	// returns true if the vehicle stands at a call with its doors open
	[[nodiscard]]
	auto transit_vehicle_doors_open(TransitVehicle const vehicle) -> bool;
}
