#pragma once

#include <sim/path.hpp>
#include <sim/sampler.hpp>
#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- zone region
// -----------------------------------------------------------------------------
// REVIEW a named, tagged area that splits up a zone, such as a home, a tavern
// REVIEW or a square, which characters go to

namespace csim
{
	enum struct ZoneRegionTag : u8 {
		Home,
		Meeting,
	};

	struct ZoneRegion { u64 id; };

	struct ZoneRegionCreateInfo {
		char const * name;
		Zone zone;
		// REVIEW zone-local tiles, inclusive on both ends
		i32bbox2 bounds;
		srat::slice<ZoneRegionTag const> tags;
	};

	[[nodiscard]]
	auto zone_region_create(
		ZoneRegionCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> ZoneRegion;

	auto zone_region_destroy(ZoneRegion const region) -> void;

	[[nodiscard]]
	auto zone_region_valid(ZoneRegion const region) -> bool;

	[[nodiscard]]
	auto zone_region_name(ZoneRegion const region) -> std::string_view;

	[[nodiscard]]
	auto zone_region_zone(ZoneRegion const region) -> Zone;

	[[nodiscard]]
	auto zone_region_bounds(ZoneRegion const region) -> i32bbox2;

	[[nodiscard]]
	auto zone_region_has_tag(
		ZoneRegion const region,
		ZoneRegionTag const tag
	) -> bool;

	// REVIEW returns true if the position is within the region
	[[nodiscard]]
	auto zone_region_contains(
		ZoneRegion const region,
		ZonePosition const & position
	) -> bool;

	// REVIEW returns a random passable unoccupied tile within the region, or
	// REVIEW nothing if every tile is taken
	[[nodiscard]]
	auto zone_region_free_tile_pick(
		ZoneRegion const region,
		SampleStream & stream
	) -> std::optional<ZonePosition>;
}
