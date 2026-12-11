#include <sim/zone-region.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplZoneRegionData {
	std::string name;
	csim::Zone zone;
	i32bbox2 bounds;
};

static constexpr u32 skImplZoneRegionMaxCount = 1u << 14u;

// random picks attempted before scanning every tile
static constexpr u32 skImplZoneRegionPickAttempts = 8u;

using ImplZoneRegionPool = // (
	srat::HandlePool<csim::ZoneRegion, ImplZoneRegionData>
; // )

static
auto impl_zone_region_pool() -> ImplZoneRegionPool &
{
	static ImplZoneRegionPool sPool = (
		ImplZoneRegionPool::create(skImplZoneRegionMaxCount, "zone-region")
	);
	return sPool;
}

static
auto impl_zone_region_data(
	csim::ZoneRegion const region
) -> ImplZoneRegionData &
{
	ImplZoneRegionData * const data = impl_zone_region_pool().get(region);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// every live region, in creation order
static
auto impl_zone_regions() -> std::vector<csim::ZoneRegion> &
{
	static std::vector<csim::ZoneRegion> sRegions {};
	return sRegions;
}

// the first region on each tile of a zone
struct ImplZoneRegionTiles {
	u32v2 dim;
	// row-major, zero where there is none
	std::vector<csim::ZoneRegion> first;
};

// by zone id
static
auto impl_zone_region_tiles(
) -> std::unordered_map<u64, ImplZoneRegionTiles> &
{
	static std::unordered_map<u64, ImplZoneRegionTiles> sTiles {};
	return sTiles;
}

// puts the region on those of its tiles within the box that have none
static
auto impl_zone_region_tiles_claim(
	csim::ZoneRegion const region,
	i32bbox2 const box
) -> void
{
	ImplZoneRegionData const & data = impl_zone_region_data(region);
	ImplZoneRegionTiles & tiles = impl_zone_region_tiles()[data.zone.id];
	i32 const minX = std::max(data.bounds.min.x, box.min.x);
	i32 const minY = std::max(data.bounds.min.y, box.min.y);
	i32 const maxX = std::min(data.bounds.max.x, box.max.x);
	i32 const maxY = std::min(data.bounds.max.y, box.max.y);
	for (i32 y = minY; y <= maxY; ++y) {
		for (i32 x = minX; x <= maxX; ++x) {
			csim::ZoneRegion & first = tiles.first[
				static_cast<usize>(y) * tiles.dim.x + static_cast<usize>(x)
			];
			if (first.id == 0u) { first = region; }
		}
	}
}

// returns true if a character could stand on the tile, out of the way
static
auto impl_zone_region_tile_free(
	csim::Zone const zone,
	i32v2 const position
) -> bool
{
	return (
		csim::tile_passable(csim::zone_tile(zone, position))
		&& csim::zone_occupant(zone, position) == csim::skOccupantSentinel
		&& !csim::zone_stairs_at(zone, position)
	);
}

// -----------------------------------------------------------------------------
// -- zone region
// -----------------------------------------------------------------------------

auto csim::zone_region_create(
	ZoneRegionCreateInfo const & createInfo,
	std::source_location const loc
) -> ZoneRegion
{
	// -- validate bounds
	i32bbox2 const bounds = createInfo.bounds;
	SRAT_ASSERT(bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y);
	SRAT_ASSERT(zone_contains(createInfo.zone, bounds.min));
	SRAT_ASSERT(zone_contains(createInfo.zone, bounds.max));

	// -- allocate region
	ZoneRegion const region = impl_zone_region_pool().allocate(
		ImplZoneRegionData {
			.name = createInfo.name,
			.zone = createInfo.zone,
			.bounds = bounds,
		},
		loc
	);
	impl_zone_regions().emplace_back(region);

	// -- claim its tiles
	ImplZoneRegionTiles & tiles = (
		impl_zone_region_tiles()[createInfo.zone.id]
	);
	if (tiles.first.empty()) {
		tiles.dim = zone_dim(createInfo.zone);
		tiles.first.resize(static_cast<usize>(tiles.dim.x) * tiles.dim.y);
	}
	impl_zone_region_tiles_claim(region, bounds);
	return region;
}

auto csim::zone_region_destroy(ZoneRegion const region) -> void
{
	std::erase_if(
		impl_zone_regions(),
		[region](ZoneRegion const live) { return live.id == region.id; }
	);

	// -- give up its tiles, to regions made after it
	ImplZoneRegionData const data = impl_zone_region_data(region);
	ImplZoneRegionTiles & tiles = impl_zone_region_tiles()[data.zone.id];
	bool anyLeft = false;
	for (i32 y = data.bounds.min.y; y <= data.bounds.max.y; ++y) {
		for (i32 x = data.bounds.min.x; x <= data.bounds.max.x; ++x) {
			ZoneRegion & first = tiles.first[
				static_cast<usize>(y) * tiles.dim.x + static_cast<usize>(x)
			];
			if (first.id == region.id) { first = {}; }
		}
	}
	impl_zone_region_pool().free(region);

	// -- and forget the zone once none are left on it
	for (ZoneRegion const live : impl_zone_regions()) {
		if (impl_zone_region_data(live).zone.id != data.zone.id) { continue; }
		anyLeft = true;
		impl_zone_region_tiles_claim(live, data.bounds);
	}
	if (!anyLeft) { impl_zone_region_tiles().erase(data.zone.id); }
}

auto csim::zone_region_at(
	ZonePosition const & position
) -> std::optional<ZoneRegion>
{
	// -- zones with any regions
	auto const found = impl_zone_region_tiles().find(position.zone.id);
	if (found == impl_zone_region_tiles().end()) { return std::nullopt; }
	ImplZoneRegionTiles const & tiles = found->second;

	// -- first region on the tile
	i32v2 const at = position.position;
	bool const inside = (
		at.x >= 0 && at.x < static_cast<i32>(tiles.dim.x)
		&& at.y >= 0 && at.y < static_cast<i32>(tiles.dim.y)
	);
	if (!inside) { return std::nullopt; }
	ZoneRegion const first = tiles.first[
		static_cast<usize>(at.y) * tiles.dim.x + static_cast<usize>(at.x)
	];
	if (first.id == 0u) { return std::nullopt; }
	return first;
}

auto csim::zone_region_valid(ZoneRegion const region) -> bool
{
	return impl_zone_region_pool().valid(region);
}

auto csim::zone_region_name(ZoneRegion const region) -> std::string_view
{
	return impl_zone_region_data(region).name;
}

auto csim::zone_region_zone(ZoneRegion const region) -> Zone
{
	return impl_zone_region_data(region).zone;
}

auto csim::zone_region_bounds(ZoneRegion const region) -> i32bbox2
{
	return impl_zone_region_data(region).bounds;
}

auto csim::zone_region_contains(
	ZoneRegion const region,
	ZonePosition const & position
) -> bool
{
	ImplZoneRegionData const & data = impl_zone_region_data(region);
	i32v2 const p = position.position;
	return (
		position.zone.id == data.zone.id
		&& p.x >= data.bounds.min.x && p.x <= data.bounds.max.x
		&& p.y >= data.bounds.min.y && p.y <= data.bounds.max.y
	);
}

auto csim::zone_region_free_tile_pick(
	ZoneRegion const region,
	SampleStream & stream
) -> std::optional<ZonePosition>
{
	// -- fetch region extent
	ImplZoneRegionData const & data = impl_zone_region_data(region);
	i32v2 const extent = data.bounds.max - data.bounds.min;
	u32 const width = static_cast<u32>(extent.x) + 1u;
	u32 const height = static_cast<u32>(extent.y) + 1u;
	u32 const tileCount = width * height;

	// -- map tile index to position
	auto const tilePosition = [&data, width](u32 const index) {
		return i32v2 {
			data.bounds.min.x + static_cast<i32>(index % width),
			data.bounds.min.y + static_cast<i32>(index / width),
		};
	};

	// -- try random tiles
	for (u32 attempt = 0u; attempt < skImplZoneRegionPickAttempts; ++attempt) {
		i32v2 const position = (
			tilePosition(stream.nextU32Range(0u, tileCount))
		);
		if (impl_zone_region_tile_free(data.zone, position)) {
			return ZonePosition { .zone = data.zone, .position = position };
		}
	}

	// -- scan every tile from a random start
	u32 const start = stream.nextU32Range(0u, tileCount);
	for (u32 offset = 0u; offset < tileCount; ++offset) {
		i32v2 const position = tilePosition((start + offset) % tileCount);
		if (impl_zone_region_tile_free(data.zone, position)) {
			return ZonePosition { .zone = data.zone, .position = position };
		}
	}

	// -- every tile is taken
	return std::nullopt;
}
