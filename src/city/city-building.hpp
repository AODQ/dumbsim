#pragma once

#include <city/city-lot.hpp>

#include <sim/faith.hpp>
#include <sim/venue.hpp>
#include <sim/world-site.hpp>
#include <sim/zone.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- city use
// -----------------------------------------------------------------------------
// what a lot is built for

namespace csim
{
	enum struct CityUse : u8 {
		// -- homes
		House,
		// blocks of flats around a courtyard, or a single one
		Apartments,
		// flats many floors high
		ResidentialTower,
		// a farmhouse with a barn and fields
		Farm,

		// -- work
		Office,
		OfficeTower,
		ParcelDepot,
		Warehouse,
		Hotel,

		// -- shopping
		CornerStore,
		Supermarket,
		StripMall,
		Mall,

		// -- going out
		Tavern,
		Cafe,
		Restaurant,
		GamesHall,

		// -- everyone's
		PoliceStation,
		CityHall,
		Church,
		Park,
		SportsField,
		Square,
		ParkingLot,

		// -- nothing yet
		Vacant,
		ConstructionSite,
	};
}

// -----------------------------------------------------------------------------
// -- city building
// -----------------------------------------------------------------------------
// everything put on a lot, laid out before any of it is built

namespace csim
{
	// the ground, as opposed to a floor above or below it
	static constexpr i32 skCityFloorGround = -1;

	// tiles laid over a box, after those laid before
	struct CityPaint {
		i32bbox2 bounds;
		Tile tile;
	};

	// a level above or below the ground, a zone of its own
	struct CityFloor {
		i32 level;
		std::string name;
		// in the same frame as the ground
		i32bbox2 bounds;
		Tile fill;
		std::vector<CityPaint> paints;
	};

	// what a site is for, once it is built
	enum struct CitySitePurpose : u8 {
		Home,
		// people work at its desks
		Office,
		Store,
		Venue,
		Church,
		ParcelDepot,
		// where officers work from, opened once the town is staffed
		Police,
		// where the town's records are kept, opened once the town is staffed
		CityHall,
		// somewhere to be, with nothing else to it
		Place,
	};

	struct CitySite {
		std::string name;
		WorldSiteKind kind;
		CitySitePurpose purpose;
		// who lives there, for homes
		u32 residents;
		// for venues
		VenueKind venue;
		u32 venueSize;
		// for churches
		Faith faith;
	};

	// a part of a site, on the ground or on one of the floors
	struct CityArea {
		i32 floor;
		i32bbox2 bounds;
		std::string name;
		WorldSiteAreaRole role;
		u32 site;
	};

	// steps between the ground or a floor and another floor
	struct CityStairs {
		i32 floorA;
		i32v2 positionA;
		i32 floorB;
		i32v2 positionB;
	};

	// what a stretch of ground outside of any site is for
	enum struct CityRegionPurpose : u8 {
		// where a match is played, and where it is watched from
		Pitch,
		Stands,
		// a nice spot to stroll to
		Stroll,
		// a locked room at the police station nobody walks in or out of
		Cell,
		// where anyone let out of a cell is put, outside
		Release,
	};

	struct CityRegion {
		i32bbox2 bounds;
		std::string name;
		CityRegionPurpose purpose;
	};

	struct CityBuilding {
		u32 lot;
		CityUse use;
		std::string name;
		// laid in order over the ground
		std::vector<CityPaint> ground;
		std::vector<CityFloor> floors;
		std::vector<CitySite> sites;
		std::vector<CityArea> areas;
		std::vector<CityStairs> stairs;
		std::vector<CityRegion> regions;
	};

	// moves a building drawn in its lot's frame, with the street above it,
	//   onto the lot in the world
	// the ground is then in world tiles, and each floor in tiles from its
	//   corner
	auto city_building_place(
		CityBuilding & building,
		CityLot const & lot
	) -> void;

	// returns how many live in every home of the building
	[[nodiscard]]
	auto city_building_residents(CityBuilding const & building) -> u32;
}
