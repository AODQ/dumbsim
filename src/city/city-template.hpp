#pragma once

#include <city/city-building.hpp>
#include <city/city-lot.hpp>

#include <srat/core-types.hpp>

#include <optional>
#include <string>

// -----------------------------------------------------------------------------
// -- city templates
// -----------------------------------------------------------------------------
// how each kind of building is laid out on whatever lot it is given

namespace csim
{
	struct CityTemplateInfo {
		u64 seed;
		u32 lotIndex;
		CityLot const * lot;
		CityUse use;
		std::string name;
		// the lot's street and number, such as "12 elm street"
		std::string address;
		// tiles of sidewalk between the lot and its road
		i32 sidewalk;
		// for churches
		Faith faith;
		// a store or somewhere to go out to below flats
		std::optional<CityUse> groundUse;
		std::string groundName;
		// a newsstand out front
		bool newsstand;
		std::string newsstandName;
		// seats at venues, compared to the smallest town
		u32 venueSize;
	};

	// lays out the building in its lot's frame, with the street above it
	[[nodiscard]]
	auto city_template_build(CityTemplateInfo const & info) -> CityBuilding;

	// returns the size a lot must be for the use, along its street and away
	//   from it
	[[nodiscard]]
	auto city_template_frame_min(CityUse const use) -> i32v2;
}
