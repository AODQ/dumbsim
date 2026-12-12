#pragma once

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- city zone
// -----------------------------------------------------------------------------
// what a part of town is like, from the busiest to the emptiest

namespace csim
{
	enum struct CityZone : u8 {
		// towers
		Core,
		// apartment blocks with shops below
		Urban,
		// stores, strip malls and offices along the main roads
		Commercial,
		// houses with front yards
		Residential,
		// farms and fields
		Rural,
	};

	// the highest a field value goes
	static constexpr u32 skCityFieldMax = 1000u;

	// returns the zone of a place with the density
	[[nodiscard]]
	auto city_zone_of_density(u32 const density) -> CityZone;
}

// -----------------------------------------------------------------------------
// -- city fields
// -----------------------------------------------------------------------------
// how dense and how wealthy every part of the map is

namespace csim
{
	// tiles along each side of a field cell
	static constexpr i32 skCityFieldCell = 8;

	// a small town out in the country
	struct CityVillage {
		i32v2 center;
		i32 radius;
	};

	struct CityFieldsCreateInfo {
		u64 seed;
		u32v2 dim;
		// middle of the busiest part of town
		i32v2 center;
		// how far from the center the town reaches the country
		i32 reach;
		std::vector<CityVillage> villages;
	};

	struct CityFields {
		// cells along each side
		u32v2 cells;
		// from 0 to skCityFieldMax, row by row
		std::vector<u16> density;
		std::vector<u16> wealth;
	};

	[[nodiscard]]
	auto city_fields_create(
		CityFieldsCreateInfo const & createInfo
	) -> CityFields;

	// returns the density at the tile, between the cells around it
	[[nodiscard]]
	auto city_fields_density_at(
		CityFields const & fields,
		i32v2 const tile
	) -> u32;

	// returns the wealth at the tile, between the cells around it
	[[nodiscard]]
	auto city_fields_wealth_at(
		CityFields const & fields,
		i32v2 const tile
	) -> u32;

	// returns the highest density over the box
	[[nodiscard]]
	auto city_fields_density_max(
		CityFields const & fields,
		i32bbox2 const box
	) -> u32;

	// returns the integer square root, rounded down
	[[nodiscard]]
	auto city_isqrt(u64 const value) -> u32;

	// returns the straight line distance between two tiles, rounded down
	[[nodiscard]]
	auto city_distance(i32v2 const a, i32v2 const b) -> i32;

	// returns the tile in the middle of the box, rounded towards its corner
	[[nodiscard]]
	auto city_box_middle(i32bbox2 const box) -> i32v2;
}
