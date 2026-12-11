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
// a named area of a zone, such as a room or a floor of desks

namespace csim
{
	struct ZoneRegion {
		u64 id;

		auto operator<=>(ZoneRegion const &) const = default;
	};

	struct ZoneRegionCreateInfo {
		char const * name;
		Zone zone;
		// zone-local tiles, inclusive
		i32bbox2 bounds;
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

	// returns true if the position is within the region
	[[nodiscard]]
	auto zone_region_contains(
		ZoneRegion const region,
		ZonePosition const & position
	) -> bool;

	// returns the first region, in creation order, the position is within
	[[nodiscard]]
	auto zone_region_at(
		ZonePosition const & position
	) -> std::optional<ZoneRegion>;

	// returns a random free tile within the region, or nothing if full
	[[nodiscard]]
	auto zone_region_free_tile_pick(
		ZoneRegion const region,
		SampleStream & stream
	) -> std::optional<ZonePosition>;
}
