#pragma once

#include <city/city-template.hpp>

#include <sim/sampler.hpp>

#include <srat/core-array.hpp>

#include <string>

// -----------------------------------------------------------------------------
// -- city template impl
// -----------------------------------------------------------------------------
// drawing shared by the templates, in the lot's frame

static constexpr csim::Tile skImplCityConcrete {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};
// paving for vehicles off the road, walked over like a sidewalk
static constexpr csim::Tile skImplCityParking {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Parking,
	.height = csim::TileHeight::Flat,
};
static constexpr csim::Tile skImplCityGrass {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Grass,
	.height = csim::TileHeight::Flat,
};
static constexpr csim::Tile skImplCityLawn {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Lawn,
	.height = csim::TileHeight::Flat,
};
static constexpr csim::Tile skImplCitySoil {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Soil,
	.height = csim::TileHeight::Flat,
};
static constexpr csim::Tile skImplCityWood {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Flat,
};
// can be seen over but not walked over
static constexpr csim::Tile skImplCityFurniture {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Waist,
};
// gravestones, planters and other low stone
static constexpr csim::Tile skImplCityStone {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Waist,
};
static constexpr csim::Tile skImplCityWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};
static constexpr csim::Tile skImplCityWindow {
	.kind = csim::TileKind::Window,
	.material = csim::TileMaterial::Glass,
	.height = csim::TileHeight::Full,
};
static constexpr csim::Tile skImplCityDoor {
	.kind = csim::TileKind::Door,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Full,
};
static constexpr csim::Tile skImplCityPicket {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Waist,
};
static constexpr csim::Tile skImplCityHedge {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Hedge,
	.height = csim::TileHeight::Full,
};
static constexpr csim::Tile skImplCityChainlink {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Chainlink,
	.height = csim::TileHeight::Full,
};
static constexpr csim::Tile skImplCityWater {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Water,
	.height = csim::TileHeight::Flat,
};

// returns the box from its corner and size
[[nodiscard]]
auto impl_city_box(
	i32 const x,
	i32 const y,
	i32 const w,
	i32 const h
) -> i32bbox2;

// lays the tile over the box, on the ground or on a floor
auto impl_city_paint(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	csim::Tile const & tile
) -> void;

// lays a single tile
auto impl_city_dot(
	csim::CityBuilding & building,
	i32 const floor,
	i32v2 const at,
	csim::Tile const & tile
) -> void;

// builds walls around a floor of the tile, with doors in the walls
auto impl_city_walls(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	srat::slice<i32v2 const> const doors,
	csim::Tile const & inside = skImplCityWood
) -> void;

// adds a floor over the box at the level and returns it
[[nodiscard]]
auto impl_city_floor(
	csim::CityBuilding & building,
	i32 const level,
	std::string const & name,
	i32bbox2 const bounds,
	csim::Tile const & fill
) -> i32;

[[nodiscard]]
auto impl_city_site(
	csim::CityBuilding & building,
	csim::CitySite const & site
) -> u32;

auto impl_city_area(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	std::string const & name,
	csim::WorldSiteAreaRole const role,
	u32 const site
) -> void;

auto impl_city_stairs(
	csim::CityBuilding & building,
	i32 const floorA,
	i32v2 const positionA,
	i32 const floorB,
	i32v2 const positionB
) -> void;

// returns a site that is somewhere to be, of the kind
[[nodiscard]]
auto impl_city_site_place(
	std::string const & name,
	csim::WorldSiteKind const kind,
	csim::CitySitePurpose const purpose
) -> csim::CitySite;

// returns a venue site of the kind
[[nodiscard]]
auto impl_city_site_venue(
	std::string const & name,
	csim::VenueKind const kind,
	u32 const size
) -> csim::CitySite;

// returns a random stream for decisions about the lot
[[nodiscard]]
auto impl_city_stream(
	csim::CityTemplateInfo const & info,
	u64 const tag
) -> csim::SampleStream;

// returns a number from low to high, both included
[[nodiscard]]
auto impl_city_pick(
	csim::SampleStream & stream,
	i32 const low,
	i32 const high
) -> i32;

// paves the sidewalk in front of the stretch of the lot, for vehicles to turn
//   in over
auto impl_city_driveway(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	i32 const x,
	i32 const width
) -> void;

// lays a parking lot over the box, with stalls along its rows
auto impl_city_parking(
	csim::CityBuilding & building,
	i32bbox2 const bounds
) -> void;

// puts a newsstand on the ground, its counter a row three tiles wide from
//   the point with room to stand on the street side of it
auto impl_city_newsstand(
	csim::CityBuilding & building,
	std::string const & name,
	i32v2 const counter
) -> void;

// lays a hall with double doors at the middle of its front wall, tables over
//   its floor, and makes it a site of its own
// returns the site
auto impl_city_hall(
	csim::CityBuilding & building,
	i32bbox2 const bounds,
	csim::CitySite const & site,
	i32v2 const furniture,
	i32v2 const furniturePitch
) -> u32;

// -- templates, by what they are for
auto impl_city_template_house(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_farm(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_apartments(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_residential_tower(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_office(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_hotel(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_parcel_depot(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_warehouse(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_corner_store(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_supermarket(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_strip_mall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_mall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_venue(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_police_station(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_city_hall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_church(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_park(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_sports_field(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_square(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_parking_lot(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_vacant(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;
auto impl_city_template_construction(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding;

// lays flats in a slab along the box, rooms both sides of a corridor on every
//   floor above the ground, the stairs at its low end
// the slab runs along x unless it runs down
struct ImplCitySlabInfo {
	i32bbox2 bounds;
	bool down;
	u32 floors;
	std::string name;
	// rooms are homes, or rooms of the given site
	std::optional<u32> roomsOf;
	// a store or venue taking the ground floor past the lobby, with doors
	//   on the side of the slab at the low edge across it
	std::optional<csim::CitySite> groundSite;
};

auto impl_city_slab(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	ImplCitySlabInfo const & slab
) -> void;

// lays an office: a lobby and stairs on the ground and desks on every floor
//   above it, returning its site
auto impl_city_office(
	csim::CityBuilding & building,
	i32bbox2 const bounds,
	u32 const floors,
	std::string const & name
) -> u32;

// lays a house in the box, its door in the middle of its front wall
auto impl_city_house(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	i32bbox2 const bounds,
	u32 const residents
) -> void;
