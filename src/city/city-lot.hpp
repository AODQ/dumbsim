#pragma once

#include <city/city-field.hpp>
#include <city/city-road.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- city lots
// -----------------------------------------------------------------------------
// pieces of land facing a street, each for a single building

namespace csim
{
	struct CityLot {
		i32bbox2 bounds;
		// the side the street is on
		CitySide front;
		u32 block;
		// the road it faces
		u32 road;
		CityZone zone;
		u32 density;
		u32 wealth;
		// another street runs along one of its sides
		bool corner;
		// takes the whole block, with streets on more than one side
		bool whole;
	};

	struct CityLotsCreateInfo {
		u64 seed;
		CityRoads const * roads;
		CityFields const * fields;
	};

	[[nodiscard]]
	auto city_lots_create(
		CityLotsCreateInfo const & createInfo
	) -> std::vector<CityLot>;

	// returns the lot's size along its street and away from it
	[[nodiscard]]
	auto city_lot_frame(CityLot const & lot) -> i32v2;
}
