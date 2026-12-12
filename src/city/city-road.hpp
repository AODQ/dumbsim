#pragma once

#include <city/city-field.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- city roads
// -----------------------------------------------------------------------------
// streets running across and down the map, and the blocks between them

namespace csim
{
	// a side of a box, also the side of a lot its street is on
	enum struct CitySide : u8 {
		Up,
		Down,
		Left,
		Right,
	};

	enum struct CityRoadClass : u8 {
		// crosses the whole map through the middle of town
		Avenue,
		Street,
	};

	// tiles across a street and an avenue, and their sidewalks on each side
	static constexpr i32 skCityStreetWidth = 8;
	static constexpr i32 skCityStreetSidewalk = 2;
	static constexpr i32 skCityAvenueWidth = 12;
	static constexpr i32 skCityAvenueSidewalk = 4;

	// returns true if the side runs across the map rather than down it
	[[nodiscard]]
	auto city_side_across(CitySide const side) -> bool;

	// a road that ends at no other road or edge
	static constexpr u32 skCityRoadSentinel = UINT32_MAX;

	struct CityRoad {
		CityRoadClass roadClass;
		// runs down rather than across
		bool vertical;
		// first tile across, and how many tiles across
		i32 band;
		i32 width;
		i32 sidewalk;
		// the whole length it could take, between the roads at its ends
		i32 from;
		i32 to;
		// the roads at each end, or skCityRoadSentinel at the edge of the map
		u32 roadFrom;
		u32 roadTo;
		// whether any of it is built, and the stretch that is
		bool laid;
		i32 laidFrom;
		i32 laidTo;
		// the paving, and the road within it
		i32bbox2 paving;
		i32bbox2 asphalt;
	};

	// returns true if the other road is built and crosses the road, or ends
	//   at it
	[[nodiscard]]
	auto city_road_meets(CityRoad const & road, CityRoad const & other) -> bool;

	// where people cross a road
	struct CityCrosswalk {
		i32bbox2 bounds;
		// painted, rather than only where vehicles take turns
		bool painted;
	};

	struct CityBlock {
		// the land between the roads around it
		i32bbox2 land;
		// the road along each side, by CitySide, or skCityRoadSentinel
		srat::array<u32, 4> roads;
		CityZone zone;
	};

	struct CityRoadsCreateInfo {
		u64 seed;
		u32v2 dim;
		// where the avenues cross
		i32v2 center;
		CityFields const * fields;
	};

	struct CityRoads {
		std::vector<CityRoad> roads;
		std::vector<CityBlock> blocks;
		std::vector<CityCrosswalk> crosswalks;
		// trees along the avenues' sidewalks
		std::vector<i32v2> trees;
	};

	[[nodiscard]]
	auto city_roads_create(
		CityRoadsCreateInfo const & createInfo
	) -> CityRoads;

	// returns the stretch of the block's side that faces its road, from the
	//   lowest tile along it to the highest, or nothing when none does
	[[nodiscard]]
	auto city_block_frontage(
		CityRoads const & roads,
		CityBlock const & block,
		CitySide const side
	) -> std::optional<i32v2>;
}
