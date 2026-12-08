#include <sim/zone-region.hpp>

#include <srat/core-handle.hpp>

#include <string>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplZoneRegionData {
	std::string name;
	csim::Zone zone;
	i32bbox2 bounds;
	// REVIEW one bit per ZoneRegionTag
	u32 tags;
};

static constexpr u32 skImplZoneRegionMaxCount = 1u << 14u;

// REVIEW random tiles tried before scanning every tile of the region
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

static
auto impl_zone_region_tag_bit(csim::ZoneRegionTag const tag) -> u32
{
	return 1u << static_cast<u32>(tag);
}

// REVIEW returns true if a character could stand on the tile right now
static
auto impl_zone_region_tile_free(
	csim::Zone const zone,
	i32v2 const position
) -> bool
{
	return (
		csim::tile_passable(csim::zone_tile(zone, position))
		&& csim::zone_occupant(zone, position) == csim::skOccupantSentinel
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
	i32bbox2 const bounds = createInfo.bounds;
	SRAT_ASSERT(bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y);
	SRAT_ASSERT(zone_contains(createInfo.zone, bounds.min));
	SRAT_ASSERT(zone_contains(createInfo.zone, bounds.max));
	u32 tags = 0u;
	for (ZoneRegionTag const tag : createInfo.tags) {
		tags |= impl_zone_region_tag_bit(tag);
	}
	return impl_zone_region_pool().allocate(
		ImplZoneRegionData {
			.name = createInfo.name,
			.zone = createInfo.zone,
			.bounds = bounds,
			.tags = tags,
		},
		loc
	);
}

auto csim::zone_region_destroy(ZoneRegion const region) -> void
{
	impl_zone_region_pool().free(region);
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

auto csim::zone_region_has_tag(
	ZoneRegion const region,
	ZoneRegionTag const tag
) -> bool
{
	u32 const tags = impl_zone_region_data(region).tags;
	return (tags & impl_zone_region_tag_bit(tag)) != 0u;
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
	ImplZoneRegionData const & data = impl_zone_region_data(region);
	i32v2 const extent = data.bounds.max - data.bounds.min;
	u32 const width = static_cast<u32>(extent.x) + 1u;
	u32 const height = static_cast<u32>(extent.y) + 1u;
	u32 const tileCount = width * height;
	auto const tilePosition = [&data, width](u32 const index) {
		return i32v2 {
			data.bounds.min.x + static_cast<i32>(index % width),
			data.bounds.min.y + static_cast<i32>(index / width),
		};
	};

	// -- REVIEW try a few random tiles
	for (u32 attempt = 0u; attempt < skImplZoneRegionPickAttempts; ++attempt) {
		i32v2 const position = (
			tilePosition(stream.nextU32Range(0u, tileCount))
		);
		if (impl_zone_region_tile_free(data.zone, position)) {
			return ZonePosition { .zone = data.zone, .position = position };
		}
	}

	// -- REVIEW then scan every tile, from a random start
	u32 const start = stream.nextU32Range(0u, tileCount);
	for (u32 offset = 0u; offset < tileCount; ++offset) {
		i32v2 const position = tilePosition((start + offset) % tileCount);
		if (impl_zone_region_tile_free(data.zone, position)) {
			return ZonePosition { .zone = data.zone, .position = position };
		}
	}
	return std::nullopt;
}
