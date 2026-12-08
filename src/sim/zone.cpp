#include <sim/zone.hpp>

#include <srat/core-handle.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplZoneData {
	char const * debugName;
	i32v2 worldOrigin;
	i32 level;
	u32v2 dim;
	// row-major
	std::vector<csim::Tile> tiles;
	// row-major, kept apart from tiles as it changes every tick
	std::vector<csim::Occupant> occupants;
	std::vector<csim::ZoneLink> links;
};

static constexpr u32 skImplZoneMaxCount = 1u << 16u;

static
auto impl_zone_pool() -> srat::HandlePool<csim::Zone, ImplZoneData> &
{
	static srat::HandlePool<csim::Zone, ImplZoneData> sPool = (
		srat::HandlePool<csim::Zone, ImplZoneData>::create(
			skImplZoneMaxCount,
			"zone"
		)
	);
	return sPool;
}

static
auto impl_zone_data(csim::Zone const zone) -> ImplZoneData &
{
	ImplZoneData * const data = impl_zone_pool().get(zone);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

static
auto impl_zone_data_contains(
	ImplZoneData const & data,
	i32v2 const position
) -> bool
{
	return (
		position.x >= 0 && position.y >= 0
		&& static_cast<u32>(position.x) < data.dim.x
		&& static_cast<u32>(position.y) < data.dim.y
	);
}

static
auto impl_zone_data_tile_index(
	ImplZoneData const & data,
	i32v2 const position
) -> usize
{
	SRAT_ASSERT(impl_zone_data_contains(data, position));
	return (
		static_cast<usize>(position.y) * data.dim.x
		+ static_cast<usize>(position.x)
	);
}

// -----------------------------------------------------------------------------
// -- tile
// -----------------------------------------------------------------------------

auto csim::tile_passable(Tile const & tile) -> bool
{
	switch (tile.kind) {
		case TileKind::Floor: return tile.height == TileHeight::Flat;
		case TileKind::Door: return true;
		case TileKind::Wall: return false;
		case TileKind::Window: return false;
	}
	return false;
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

auto csim::zone_create(
	ZoneCreateInfo const & createInfo,
	std::source_location const loc
) -> Zone
{
	SRAT_ASSERT(createInfo.dim.x > 0u && createInfo.dim.y > 0u);
	usize const tileCount = (
		static_cast<usize>(createInfo.dim.x) * createInfo.dim.y
	);
	return impl_zone_pool().allocate(
		ImplZoneData {
			.debugName = createInfo.debugName,
			.worldOrigin = createInfo.worldOrigin,
			.level = createInfo.level,
			.dim = createInfo.dim,
			.tiles = std::vector<csim::Tile>(tileCount, createInfo.fill),
			.occupants = (
				std::vector<csim::Occupant>(tileCount, csim::skOccupantSentinel)
			),
			.links = {},
		},
		loc
	);
}

auto csim::zone_destroy(Zone const zone) -> void
{
	impl_zone_pool().free(zone);
}

auto csim::zone_valid(Zone const zone) -> bool
{
	return impl_zone_pool().valid(zone);
}

// -----------------------------------------------------------------------------
// -- placement
// -----------------------------------------------------------------------------

auto csim::zone_world_origin(Zone const zone) -> i32v2
{
	return impl_zone_data(zone).worldOrigin;
}

auto csim::zone_level(Zone const zone) -> i32
{
	return impl_zone_data(zone).level;
}

auto csim::zone_dim(Zone const zone) -> u32v2
{
	return impl_zone_data(zone).dim;
}

auto csim::zone_local_to_world(
	Zone const zone,
	i32v2 const position
) -> i32v2
{
	return position + impl_zone_data(zone).worldOrigin;
}

auto csim::zone_world_to_local(
	Zone const zone,
	i32v2 const position
) -> i32v2
{
	return position - impl_zone_data(zone).worldOrigin;
}

// -----------------------------------------------------------------------------
// -- tiles
// -----------------------------------------------------------------------------

auto csim::zone_contains(Zone const zone, i32v2 const position) -> bool
{
	return impl_zone_data_contains(impl_zone_data(zone), position);
}

auto csim::zone_tile(Zone const zone, i32v2 const position) -> Tile
{
	ImplZoneData const & data = impl_zone_data(zone);
	if (!impl_zone_data_contains(data, position)) {
		return skTileOutOfBounds;
	}
	return data.tiles[impl_zone_data_tile_index(data, position)];
}

auto csim::zone_tile_set(
	Zone const zone,
	i32v2 const position,
	Tile const & tile
) -> void
{
	ImplZoneData & data = impl_zone_data(zone);
	data.tiles[impl_zone_data_tile_index(data, position)] = tile;
}

// -----------------------------------------------------------------------------
// -- occupancy
// -----------------------------------------------------------------------------

auto csim::zone_occupant(Zone const zone, i32v2 const position) -> Occupant
{
	ImplZoneData const & data = impl_zone_data(zone);
	if (!impl_zone_data_contains(data, position)) { return skOccupantSentinel; }
	return data.occupants[impl_zone_data_tile_index(data, position)];
}

auto csim::zone_occupy(
	Zone const zone,
	i32v2 const position,
	Occupant const occupant
) -> bool
{
	SRAT_ASSERT(occupant != skOccupantSentinel);
	ImplZoneData & data = impl_zone_data(zone);
	if (!impl_zone_data_contains(data, position)) { return false; }
	usize const index = impl_zone_data_tile_index(data, position);
	if (data.occupants[index] != skOccupantSentinel) { return false; }
	data.occupants[index] = occupant;
	return true;
}

auto csim::zone_vacate(
	Zone const zone,
	i32v2 const position,
	Occupant const occupant
) -> void
{
	ImplZoneData & data = impl_zone_data(zone);
	usize const index = impl_zone_data_tile_index(data, position);
	SRAT_ASSERT(data.occupants[index] == occupant);
	data.occupants[index] = skOccupantSentinel;
}

// -----------------------------------------------------------------------------
// -- links
// -----------------------------------------------------------------------------

auto csim::zone_connect(ZoneConnectInfo const & connectInfo) -> void
{
	ImplZoneData & dataA = impl_zone_data(connectInfo.zoneA);
	ImplZoneData & dataB = impl_zone_data(connectInfo.zoneB);
	SRAT_ASSERT(impl_zone_data_contains(dataA, connectInfo.positionA));
	SRAT_ASSERT(impl_zone_data_contains(dataB, connectInfo.positionB));

	dataA.links.emplace_back(
		ZoneLink {
			.kind = connectInfo.kind,
			.position = connectInfo.positionA,
			.target = connectInfo.zoneB,
			.targetPosition = connectInfo.positionB,
		}
	);
	dataB.links.emplace_back(
		ZoneLink {
			.kind = connectInfo.kind,
			.position = connectInfo.positionB,
			.target = connectInfo.zoneA,
			.targetPosition = connectInfo.positionA,
		}
	);
}

auto csim::zone_links(Zone const zone) -> srat::slice<ZoneLink const>
{
	std::vector<ZoneLink> const & links = impl_zone_data(zone).links;
	if (links.empty()) { return {}; }
	return { links.data(), links.size() };
}

auto csim::zone_link_passable(ZoneLink const & link) -> bool
{
	switch (link.kind) {
		case ZoneLinkKind::Door: return true;
		case ZoneLinkKind::Window: return false;
		case ZoneLinkKind::Stairs: return true;
		case ZoneLinkKind::Edge: return true;
	}
	return false;
}

auto csim::zone_link_see_through(ZoneLink const & link) -> bool
{
	switch (link.kind) {
		case ZoneLinkKind::Door: return false;
		case ZoneLinkKind::Window: return true;
		case ZoneLinkKind::Stairs: return false;
		case ZoneLinkKind::Edge: return true;
	}
	return false;
}
