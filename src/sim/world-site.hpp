#pragma once

#include <sim/path.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- world site
// -----------------------------------------------------------------------------
// one place in the world, such as a house, an office or a square, made of
//   areas that may lie on different floors

namespace csim
{
	struct WorldSite {
		u64 id;

		auto operator<=>(WorldSite const &) const = default;
	};

	enum struct WorldSiteKind : u8 {
		Home,
		Workplace,
		Store,
		Meeting,
		Vehicle,
	};

	// what an area of a site is for
	enum struct WorldSiteAreaRole : u8 {
		General,
		Entrance,
		Stairwell,
		Desks,
		Bedroom,
	};

	struct WorldSiteArea {
		ZoneRegion region;
		WorldSiteAreaRole role;
	};

	struct WorldSiteCreateInfo {
		// copied
		char const * name;
		WorldSiteKind kind;
	};

	[[nodiscard]]
	auto world_site_create(
		WorldSiteCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> WorldSite;

	auto world_site_destroy(WorldSite const site) -> void;

	[[nodiscard]]
	auto world_site_valid(WorldSite const site) -> bool;

	// every live site, in creation order
	[[nodiscard]]
	auto world_sites() -> srat::slice<WorldSite const>;

	[[nodiscard]]
	auto world_site_name(WorldSite const site) -> std::string_view;

	[[nodiscard]]
	auto world_site_kind(WorldSite const site) -> WorldSiteKind;

	// adds a region to the site, which must not belong to another site
	auto world_site_area_add(
		WorldSite const site,
		WorldSiteArea const & area
	) -> void;

	// in the order added
	[[nodiscard]]
	auto world_site_areas(
		WorldSite const site
	) -> srat::slice<WorldSiteArea const>;

	// returns the first area with the role, if any
	[[nodiscard]]
	auto world_site_area_of_role(
		WorldSite const site,
		WorldSiteAreaRole const role
	) -> std::optional<ZoneRegion>;

	// returns true if the position is within any of the site's areas
	[[nodiscard]]
	auto world_site_contains(
		WorldSite const site,
		ZonePosition const & position
	) -> bool;

	// returns the site the region is an area of, if any
	[[nodiscard]]
	auto world_site_of_region(
		ZoneRegion const region
	) -> std::optional<WorldSite>;

	// returns the site of the first area the position is within, if any
	[[nodiscard]]
	auto world_site_at(
		ZonePosition const & position
	) -> std::optional<WorldSite>;
}
