#pragma once

#include <city/city-building.hpp>
#include <city/city-field.hpp>
#include <city/city-lot.hpp>
#include <city/city-program.hpp>
#include <city/city-road.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- city plan
// -----------------------------------------------------------------------------
// a whole generated town, from its fields to every building, before any of it
//   is built in the world

namespace csim
{
	struct CityPlan { u64 id; };

	struct CityPlanCreateInfo {
		u64 seed;
		u32v2 dim;
		// middle of the busiest part of town
		i32v2 center;
		// how far from the center the town reaches the country
		i32 reach;
		std::vector<CityVillage> villages;
		// homes past this many residents are left empty
		u32 peopleMax;
	};

	// a named street, one for every road
	struct CityStreet {
		std::string name;
	};

	// where a lot is, by its street
	struct CityAddress {
		u32 road;
		u32 number;
	};

	enum struct CityTransitKind : u8 {
		// above the street, on rails
		Suspended,
		// in a tunnel below it
		Underground,
	};

	// a tram line along an avenue, and where its stations are
	struct CityTransitLine {
		std::string name;
		CityTransitKind kind;
		u32 road;
		// where the line's zone starts across the road, and along it
		i32v2 origin;
		i32 length;
		bool down;
		// where each station's stairs are, along the line from its origin
		std::vector<i32> stations;
	};

	[[nodiscard]]
	auto city_plan_create(
		CityPlanCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> CityPlan;

	auto city_plan_destroy(CityPlan const plan) -> void;

	[[nodiscard]]
	auto city_plan_info(CityPlan const plan) -> CityPlanCreateInfo const &;

	[[nodiscard]]
	auto city_plan_fields(CityPlan const plan) -> CityFields const &;

	[[nodiscard]]
	auto city_plan_roads(CityPlan const plan) -> CityRoads const &;

	[[nodiscard]]
	auto city_plan_lots(CityPlan const plan) -> srat::slice<CityLot const>;

	// what is built on each lot, by lot
	[[nodiscard]]
	auto city_plan_placements(
		CityPlan const plan
	) -> srat::slice<CityPlacement const>;

	// the building on each lot, by lot, in the world
	[[nodiscard]]
	auto city_plan_buildings(
		CityPlan const plan
	) -> srat::slice<CityBuilding const>;

	// the street of each road, by road
	[[nodiscard]]
	auto city_plan_streets(CityPlan const plan) -> srat::slice<CityStreet const>;

	// the address of each lot, by lot
	[[nodiscard]]
	auto city_plan_addresses(
		CityPlan const plan
	) -> srat::slice<CityAddress const>;

	[[nodiscard]]
	auto city_plan_transit(
		CityPlan const plan
	) -> srat::slice<CityTransitLine const>;

	// returns the lot over the tile, if any
	[[nodiscard]]
	auto city_plan_lot_at(
		CityPlan const plan,
		i32v2 const tile
	) -> std::optional<u32>;

	// returns the lot's address as it would be written, such as "12 elm street"
	[[nodiscard]]
	auto city_plan_address_text(
		CityPlan const plan,
		u32 const lot
	) -> std::string;
}
