#include <sim/house.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// furthest from the door to keep watch, and the best distance
static constexpr i32 skImplHouseLookoutFar = 9;
static constexpr i32 skImplHouseLookoutBest = 6;

static
auto impl_houses() -> std::vector<csim::House> &
{
	static std::vector<csim::House> sHouses {};
	return sHouses;
}

static
auto impl_house_distance(i32v2 const a, i32v2 const b) -> i32
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

// returns the opening at the tile, if it leads out of the site
static
auto impl_house_opening_at(
	csim::WorldSite const site,
	csim::ZonePosition const & tile
) -> std::optional<csim::HouseOpening>
{
	csim::TileKind const kind = csim::zone_tile(tile.zone, tile.position).kind;
	bool const window = kind == csim::TileKind::Window;
	if (!window && kind != csim::TileKind::Door) { return std::nullopt; }
	srat::array<i32v2, 4> const ways {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	}};
	for (i32v2 const way : ways) {
		csim::ZonePosition const inside {
			.zone = tile.zone,
			.position = tile.position - way,
		};
		csim::ZonePosition const outside {
			.zone = tile.zone,
			.position = tile.position + way,
		};
		bool const leadsOut = (
			csim::world_site_contains(site, inside)
			&& !csim::world_site_contains(site, outside)
			&& csim::tile_passable(
				csim::zone_tile(outside.zone, outside.position)
			)
		);
		if (!leadsOut) { continue; }
		return csim::HouseOpening {
			.tile = tile,
			.outside = outside,
			.window = window,
		};
	}
	return std::nullopt;
}

// returns every way to look in, doors first
static
auto impl_house_openings(
	csim::WorldSite const site
) -> std::vector<csim::HouseOpening>
{
	std::vector<csim::HouseOpening> openings {};
	for (csim::WorldSiteArea const & area : csim::world_site_areas(site)) {
		csim::Zone const zone = csim::zone_region_zone(area.region);
		i32bbox2 const bounds = csim::zone_region_bounds(area.region);
		for (i32 y = bounds.min.y - 1; y <= bounds.max.y + 1; ++y) {
			for (i32 x = bounds.min.x - 1; x <= bounds.max.x + 1; ++x) {
				std::optional<csim::HouseOpening> const opening = (
					impl_house_opening_at(
						site,
						{ .zone = zone, .position = { x, y } }
					)
				);
				bool const known = opening && std::ranges::any_of(
					openings,
					[&](csim::HouseOpening const & other) {
						return (
							other.tile.zone.id == zone.id
							&& other.tile.position == i32v2 { x, y }
						);
					}
				);
				if (opening && !known) { openings.emplace_back(*opening); }
			}
		}
	}
	std::ranges::stable_sort(openings, {}, &csim::HouseOpening::window);
	return openings;
}

// returns a tile nobody owns, with a view of the door
static
auto impl_house_lookout(
	csim::HouseOpening const & door
) -> std::optional<csim::ZonePosition>
{
	std::optional<csim::ZonePosition> best {};
	i32 least = INT32_MAX;
	i32 const far = skImplHouseLookoutFar;
	for (i32 y = -far; y <= far; ++y) {
		for (i32 x = -far; x <= far; ++x) {
			csim::ZonePosition const at {
				.zone = door.tile.zone,
				.position = door.tile.position + i32v2 { x, y },
			};
			bool const fits = (
				csim::tile_standable(csim::zone_tile(at.zone, at.position))
				&& !csim::world_site_at(at)
				&& !(at.position == door.outside.position)
				&& csim::zone_line_of_sight(
					at.zone,
					at.position,
					door.outside.position
				)
				&& csim::zone_line_of_sight(
					at.zone,
					at.position,
					door.tile.position
				)
			);
			if (!fits) { continue; }
			i32 const away = impl_house_distance(i32v2 { x, y }, {});
			i32 const off = std::abs(away - skImplHouseLookoutBest);
			if (off >= least) { continue; }
			least = off;
			best = at;
		}
	}
	return best;
}

static
auto impl_house_region(
	char const * const name,
	csim::ZonePosition const & at
) -> csim::ZoneRegion
{
	return csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = name,
			.zone = at.zone,
			.bounds = { at.position, at.position },
		}
	);
}

// -----------------------------------------------------------------------------
// -- house
// -----------------------------------------------------------------------------

auto csim::houses_create() -> void
{
	houses_clear();
	for (WorldSite const site : world_sites()) {
		// -- homes with a door
		if (world_site_kind(site) != WorldSiteKind::Home) { continue; }
		std::vector<HouseOpening> const openings = impl_house_openings(site);
		if (openings.empty() || openings[0].window) { continue; }
		std::optional<ZonePosition> const lookout = (
			impl_house_lookout(openings[0])
		);
		if (!lookout) { continue; }

		// -- looked into through a window, if there is one
		auto const window = (
			std::ranges::find(openings, true, &HouseOpening::window)
		);
		HouseOpening const through = (
			window != openings.end() ? *window : openings[0]
		);
		impl_houses().emplace_back(
			House {
				.site = site,
				.openings = openings,
				.lookout = impl_house_region("lookout", *lookout),
				.doorstep = impl_house_region("doorstep", openings[0].outside),
				.peek = impl_house_region("peek", through.outside),
				.peekThrough = through,
			}
		);
	}
}

auto csim::houses_clear() -> void
{
	for (House const & house : impl_houses()) {
		zone_region_destroy(house.lookout);
		zone_region_destroy(house.doorstep);
		zone_region_destroy(house.peek);
	}
	impl_houses().clear();
}

auto csim::house_of_site(WorldSite const site) -> House const *
{
	auto const it = std::ranges::find(impl_houses(), site, &House::site);
	return it != impl_houses().end() ? &*it : nullptr;
}

auto csim::house_door(House const & house) -> HouseOpening const &
{
	return house.openings[0];
}

auto csim::house_door_near(
	ZonePosition const & position,
	i32 const range
) -> House const *
{
	House const * nearest = nullptr;
	i32 least = range + 1;
	for (House const & house : impl_houses()) {
		for (HouseOpening const & opening : house.openings) {
			bool const here = (
				!opening.window && opening.tile.zone.id == position.zone.id
			);
			if (!here) { continue; }
			i32 const away = impl_house_distance(
				opening.tile.position,
				position.position
			);
			if (away >= least) { continue; }
			least = away;
			nearest = &house;
		}
	}
	return nearest;
}

auto csim::house_household(WorldSite const site) -> std::optional<Household>
{
	for (Household const household : households()) {
		if (household_home(household) == site) { return household; }
	}
	return std::nullopt;
}
