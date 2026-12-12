#pragma once

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- tile
// -----------------------------------------------------------------------------

namespace csim
{
	// real world width of a tile, roughly the space one standing person takes
	static constexpr f32 skTileSizeMeters = 0.75f;

	enum struct TileKind : u8 {
		Floor,
		Wall,
		Door,
		Window,
		// nothing at all, such as the open air around a raised platform
		Gap,
	};

	enum struct TileMaterial : u8 {
		Asphalt,
		Concrete,
		Wood,
		Brick,
		Glass,
		Grass,
		// the road where people are meant to cross it
		Crosswalk,
		// grass in a yard, which belongs to someone
		Lawn,
		// a hedge or a tree, that can't be seen through
		Hedge,
		// wire fencing, that can be seen through
		Chainlink,
		// tilled ground in a field
		Soil,
		Water,
		// paving vehicles drive over off the road, such as a parking lot
		Parking,
		// walls: smooth render, dressed stone, and steel and glass panels
		Plaster,
		Stone,
		Steel,
		// floors indoors
		Carpet,
		Tiles,
	};

	// returns true if the material floors a room, rather than the open air
	[[nodiscard]]
	auto tile_material_indoor(TileMaterial const material) -> bool;

	// how much of a level's height the tile fills
	enum struct TileHeight : u8 {
		Flat,
		Waist,
		Full,
	};

	struct Tile {
		TileKind kind;
		TileMaterial material;
		TileHeight height;

		auto operator==(Tile const &) const -> bool = default;
	};

	// returns true if the tile can be walked on
	[[nodiscard]]
	auto tile_passable(Tile const & tile) -> bool;

	// returns true if the tile is part of a road, away from crosswalks
	[[nodiscard]]
	auto tile_road(Tile const & tile) -> bool;

	// returns true if people can stay standing on the tile, out of traffic
	[[nodiscard]]
	auto tile_standable(Tile const & tile) -> bool;

	// returns true if the tile can be seen through
	[[nodiscard]]
	auto tile_see_through(Tile const & tile) -> bool;
}

// -----------------------------------------------------------------------------
// -- zone
// -----------------------------------------------------------------------------

namespace csim
{
	// a single 2D layer of tiles with connections to other zones
	struct Zone { u64 id; };

	struct ZoneCreateInfo {
		// copied
		char const * debugName;
		// world position of the zone's (0, 0) tile
		i32v2 worldOrigin;
		// vertical layer, where ground level is 0
		i32 level;
		u32v2 dim;
		// every tile starts as this
		Tile fill;
	};

	[[nodiscard]]
	auto zone_create(
		ZoneCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Zone;

	auto zone_destroy(Zone const zone) -> void;

	// returns a number that differs whenever any zone's tiles or links changed
	[[nodiscard]]
	auto zones_version() -> u64;

	[[nodiscard]]
	auto zone_valid(Zone const zone) -> bool;

	[[nodiscard]]
	auto zone_world_origin(Zone const zone) -> i32v2;

	// moves the zone, along with everyone in it
	auto zone_world_origin_set(Zone const zone, i32v2 const origin) -> void;

	[[nodiscard]]
	auto zone_level(Zone const zone) -> i32;

	[[nodiscard]]
	auto zone_name(Zone const zone) -> std::string_view;

	[[nodiscard]]
	auto zone_dim(Zone const zone) -> u32v2;

	// sentinel returned for positions outside of a zone
	static constexpr Tile skTileOutOfBounds {
		.kind = TileKind::Wall,
		.material = TileMaterial::Concrete,
		.height = TileHeight::Full,
	};

	[[nodiscard]]
	auto zone_contains(Zone const zone, i32v2 const position) -> bool;

	// return the tile at the zone-local position, or skTileOutOfBounds if out
	// of bounds
	[[nodiscard]]
	auto zone_tile(Zone const zone, i32v2 const position) -> Tile;

	// every tile, row-major
	[[nodiscard]]
	auto zone_tiles(Zone const zone) -> srat::slice<Tile const>;

	// sets the tile at the zone-local position, which must be in bounds
	auto zone_tile_set(
		Zone const zone,
		i32v2 const position,
		Tile const & tile
	) -> void;

	// returns true if `dst` can be seen from `src` within the zone
	[[nodiscard]]
	auto zone_line_of_sight(
		Zone const zone,
		i32v2 const src,
		i32v2 const dst
	) -> bool;

	[[nodiscard]]
	auto zone_local_to_world(Zone const zone, i32v2 const position) -> i32v2;

	[[nodiscard]]
	auto zone_world_to_local(Zone const zone, i32v2 const position) -> i32v2;
}

// -----------------------------------------------------------------------------
// -- zone occupancy
// -----------------------------------------------------------------------------

namespace csim
{
	// an entity filling a tile, such as a person, a car or furniture
	struct Occupant {
		u32 entity;

		auto operator==(Occupant const &) const -> bool = default;
	};

	static constexpr Occupant skOccupantSentinel { .entity = UINT32_MAX };

	// returns the occupant at the zone-local position, or skOccupantSentinel if
	// empty or out of bounds
	[[nodiscard]]
	auto zone_occupant(Zone const zone, i32v2 const position) -> Occupant;

	// occupies the zone-local position, returns false if it is out of bounds
	// or already occupied
	[[nodiscard]]
	auto zone_occupy(
		Zone const zone,
		i32v2 const position,
		Occupant const occupant
	) -> bool;

	// empties the zone-local position, which must be held by `occupant`
	auto zone_vacate(
		Zone const zone,
		i32v2 const position,
		Occupant const occupant
	) -> void;
}

// -----------------------------------------------------------------------------
// -- zone link
// -----------------------------------------------------------------------------

namespace csim
{
	enum struct ZoneLinkKind : u8 {
		Door,
		Window,
		Stairs,
		Edge,
	};

	// a one-way connection from a tile in one zone to a tile in another
	struct ZoneLink {
		ZoneLinkKind kind;
		// zone-local position within the zone owning the link
		i32v2 position;
		Zone target;
		// zone-local position within the target zone
		i32v2 targetPosition;
	};

	struct ZoneConnectInfo {
		ZoneLinkKind kind;
		Zone zoneA;
		i32v2 positionA;
		Zone zoneB;
		i32v2 positionB;
	};

	// links the two zone positions to each other in both directions
	auto zone_connect(ZoneConnectInfo const & connectInfo) -> void;

	// returns every link leaving the zone
	[[nodiscard]]
	auto zone_links(Zone const zone) -> srat::slice<ZoneLink const>;

	// returns true if there are stairs at the position
	[[nodiscard]]
	auto zone_stairs_at(Zone const zone, i32v2 const position) -> bool;

	// returns if the link can currently be moved through
	[[nodiscard]]
	auto zone_link_passable(ZoneLink const & link) -> bool;

	// returns if the link can currently be seen through
	[[nodiscard]]
	auto zone_link_see_through(ZoneLink const & link) -> bool;
}
