#include <sim/world-site.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplWorldSiteData {
	std::string name;
	csim::WorldSiteKind kind;
	// in the order added
	std::vector<csim::WorldSiteArea> areas;
};

static constexpr u32 skImplWorldSiteMaxCount = 1u << 16u;

using ImplWorldSitePool = // (
	srat::HandlePool<csim::WorldSite, ImplWorldSiteData>
; // )

static
auto impl_world_site_pool() -> ImplWorldSitePool &
{
	static ImplWorldSitePool sPool = (
		ImplWorldSitePool::create(skImplWorldSiteMaxCount, "world-site")
	);
	return sPool;
}

// every live site, in creation order
static
auto impl_world_sites() -> std::vector<csim::WorldSite> &
{
	static std::vector<csim::WorldSite> sSites {};
	return sSites;
}

// the site each region is an area of, by region id
static
auto impl_world_site_regions() -> std::unordered_map<u64, csim::WorldSite> &
{
	static std::unordered_map<u64, csim::WorldSite> sRegions {};
	return sRegions;
}

static
auto impl_world_site_data(csim::WorldSite const site) -> ImplWorldSiteData &
{
	ImplWorldSiteData * const data = impl_world_site_pool().get(site);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- world site
// -----------------------------------------------------------------------------

auto csim::world_site_create(
	WorldSiteCreateInfo const & createInfo,
	std::source_location const loc
) -> WorldSite
{
	WorldSite const site = impl_world_site_pool().allocate(
		ImplWorldSiteData {
			.name = createInfo.name,
			.kind = createInfo.kind,
			.areas = {},
		},
		loc
	);
	impl_world_sites().emplace_back(site);
	return site;
}

auto csim::world_site_destroy(WorldSite const site) -> void
{
	std::erase_if(
		impl_world_sites(),
		[site](WorldSite const live) { return live.id == site.id; }
	);
	for (WorldSiteArea const & area : impl_world_site_data(site).areas) {
		impl_world_site_regions().erase(area.region.id);
	}
	impl_world_site_pool().free(site);
}

auto csim::world_site_valid(WorldSite const site) -> bool
{
	return impl_world_site_pool().valid(site);
}

auto csim::world_sites() -> srat::slice<WorldSite const>
{
	std::vector<WorldSite> const & live = impl_world_sites();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::world_site_name(WorldSite const site) -> std::string_view
{
	return impl_world_site_data(site).name;
}

auto csim::world_site_kind(WorldSite const site) -> WorldSiteKind
{
	return impl_world_site_data(site).kind;
}

auto csim::world_site_area_add(
	WorldSite const site,
	WorldSiteArea const & area
) -> void
{
	SRAT_ASSERT(!world_site_of_region(area.region));
	impl_world_site_data(site).areas.emplace_back(area);
	impl_world_site_regions().emplace(area.region.id, site);
}

auto csim::world_site_areas(
	WorldSite const site
) -> srat::slice<WorldSiteArea const>
{
	std::vector<WorldSiteArea> const & areas = impl_world_site_data(site).areas;
	if (areas.empty()) { return {}; }
	return { areas.data(), areas.size() };
}

auto csim::world_site_area_of_role(
	WorldSite const site,
	WorldSiteAreaRole const role
) -> std::optional<ZoneRegion>
{
	for (WorldSiteArea const & area : impl_world_site_data(site).areas) {
		if (area.role == role) { return area.region; }
	}
	return std::nullopt;
}

auto csim::world_site_contains(
	WorldSite const site,
	ZonePosition const & position
) -> bool
{
	for (WorldSiteArea const & area : impl_world_site_data(site).areas) {
		if (zone_region_contains(area.region, position)) { return true; }
	}
	return false;
}

auto csim::world_site_of_region(
	ZoneRegion const region
) -> std::optional<WorldSite>
{
	auto const found = impl_world_site_regions().find(region.id);
	if (found == impl_world_site_regions().end()) { return std::nullopt; }
	return found->second;
}

auto csim::world_site_at(
	ZonePosition const & position
) -> std::optional<WorldSite>
{
	std::optional<ZoneRegion> const region = zone_region_at(position);
	if (!region) { return std::nullopt; }
	return world_site_of_region(*region);
}
