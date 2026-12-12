#pragma once

#include <city/city-building.hpp>
#include <city/city-field.hpp>
#include <city/city-lot.hpp>
#include <city/city-road.hpp>

#include <srat/core-types.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- city program
// -----------------------------------------------------------------------------
// what the town needs, and which lot each of it is built on

namespace csim
{
	// what is built on a lot
	struct CityPlacement {
		CityUse use;
		std::string name;
		Faith faith;
		// a store or somewhere to go out to below flats
		std::optional<CityUse> groundUse;
		std::string groundName;
		bool newsstand;
		std::string newsstandName;
	};

	struct CityProgramInfo {
		u64 seed;
		// joined or merged into whole blocks where a use needs more room
		std::vector<CityLot> * lots;
		CityRoads const * roads;
		CityFields const * fields;
		i32v2 center;
		// the most people the town is built for
		u32 peopleMax;
	};

	// returns what is built on each lot, in the order of the lots
	[[nodiscard]]
	auto city_program_assign(
		CityProgramInfo const & info
	) -> std::vector<CityPlacement>;

	// returns about how many could live on the lots once built with homes
	[[nodiscard]]
	auto city_program_people_estimate(
		std::vector<CityLot> const & lots
	) -> u32;
}
