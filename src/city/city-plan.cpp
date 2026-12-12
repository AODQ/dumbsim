#include <city/city-plan.hpp>

#include <city/city-template.hpp>

#include <sim/sampler.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <format>
#include <set>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplCityPlanData {
	csim::CityPlanCreateInfo info;
	csim::CityFields fields;
	csim::CityRoads roads;
	std::vector<csim::CityLot> lots;
	std::vector<csim::CityPlacement> placements;
	std::vector<csim::CityBuilding> buildings;
	std::vector<csim::CityStreet> streets;
	std::vector<csim::CityAddress> addresses;
	std::vector<csim::CityTransitLine> transit;
};

static constexpr u32 skImplCityPlanMaxCount = 8u;

using ImplCityPlanPool = srat::HandlePool<csim::CityPlan, ImplCityPlanData>;

static
auto impl_city_plan_pool() -> ImplCityPlanPool &
{
	static ImplCityPlanPool sPool = (
		ImplCityPlanPool::create(skImplCityPlanMaxCount, "city-plan")
	);
	return sPool;
}

static
auto impl_city_plan_data(csim::CityPlan const plan) -> ImplCityPlanData &
{
	ImplCityPlanData * const data = impl_city_plan_pool().get(plan);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

template <typename T>
[[nodiscard]] static
auto impl_city_slice(std::vector<T> const & values) -> srat::slice<T const>
{
	if (values.empty()) { return {}; }
	return { values.data(), values.size() };
}

// -----------------------------------------------------------------------------
// -- impl streets
// -----------------------------------------------------------------------------

static constexpr srat::array<char const *, 40> skImplCityStreetNames {{
	"ash", "birch", "cedar", "elm", "fern", "hazel", "ivy", "juniper",
	"linden", "maple", "oak", "pine", "rowan", "willow", "alder", "laurel",
	"bramble", "clover", "heather", "thistle", "mill", "church", "market",
	"station", "bridge", "harbour", "chapel", "orchard", "meadow", "brook",
	"king", "queen", "baker", "cooper", "tanner", "weaver", "mason",
	"fletcher", "potter", "smith",
}};

// returns what kind of street the road is, from the land along it
static
auto impl_city_street_suffix(
	csim::CityRoad const & road,
	csim::CityFields const & fields
) -> char const *
{
	if (road.roadClass == csim::CityRoadClass::Avenue) { return "avenue"; }
	i32 const along = (road.laidFrom + road.laidTo) / 2;
	i32 const across = road.band + road.width / 2;
	i32v2 const middle = road.vertical ? i32v2 { across, along } : i32v2 { along, across };
	csim::CityZone const zone = (
		csim::city_zone_of_density(csim::city_fields_density_at(fields, middle))
	);
	bool const deadEnd = road.laidTo != road.to || road.laidFrom != road.from;
	switch (zone) {
		case csim::CityZone::Core:
		case csim::CityZone::Urban:
			return "street";
		case csim::CityZone::Commercial: return "road";
		case csim::CityZone::Residential: return deadEnd ? "close" : "lane";
		case csim::CityZone::Rural: return "way";
	}
	return "street";
}

// names every road, each name different
static
auto impl_city_streets_name(ImplCityPlanData & data) -> void
{
	std::set<std::string> used {};
	for (usize index = 0u; index < data.roads.roads.size(); ++index) {
		csim::CityRoad const & road = data.roads.roads[index];
		char const * const suffix = impl_city_street_suffix(road, data.fields);

		// -- a picked name, or the next one free
		u64 const pick = csim::hash_u64_combine(data.info.seed ^ 0x57ee7u, index);
		std::string name {};
		for (usize step = 0u; step < skImplCityStreetNames.size() * 4u; ++step) {
			usize const word = (pick + step) % skImplCityStreetNames.size();
			std::string const tried = (
				step < skImplCityStreetNames.size()
				? std::format("{} {}", skImplCityStreetNames[word], suffix)
				: std::format("{} {} {}", step / skImplCityStreetNames.size() == 1u ? "upper" : step / skImplCityStreetNames.size() == 2u ? "lower" : "old", skImplCityStreetNames[word], suffix)
			);
			if (!used.contains(tried)) {
				name = tried;
				break;
			}
		}
		if (name.empty()) { name = std::format("road {}", index + 1u); }
		used.insert(name);
		data.streets.emplace_back(csim::CityStreet { .name = name });
	}
}

// numbers every lot along its street, odd on one side and even on the other
static
auto impl_city_addresses_number(ImplCityPlanData & data) -> void
{
	struct Entry { usize lot; u32 road; bool odd; i32 along; };
	std::vector<Entry> entries {};
	for (usize index = 0u; index < data.lots.size(); ++index) {
		csim::CityLot const & lot = data.lots[index];
		bool const across = lot.front == csim::CitySide::Up || lot.front == csim::CitySide::Down;
		entries.emplace_back(
			Entry {
				.lot = index,
				.road = lot.road,
				.odd = lot.front == csim::CitySide::Down || lot.front == csim::CitySide::Right,
				.along = across ? lot.bounds.min.x : lot.bounds.min.y,
			}
		);
	}
	std::ranges::sort(
		entries,
		[](Entry const & a, Entry const & b) {
			if (a.road != b.road) { return a.road < b.road; }
			if (a.odd != b.odd) { return a.odd; }
			if (a.along != b.along) { return a.along < b.along; }
			return a.lot < b.lot;
		}
	);
	data.addresses.assign(data.lots.size(), csim::CityAddress { 0u, 0u });
	u32 rank = 0u;
	for (usize index = 0u; index < entries.size(); ++index) {
		bool const fresh = (
			index == 0u
			|| entries[index].road != entries[index - 1u].road
			|| entries[index].odd != entries[index - 1u].odd
		);
		rank = fresh ? 0u : rank + 1u;
		Entry const & entry = entries[index];
		data.addresses[entry.lot] = csim::CityAddress {
			.road = entry.road,
			.number = entry.odd ? rank * 2u + 1u : rank * 2u + 2u,
		};
	}
}

// -----------------------------------------------------------------------------
// -- impl transit
// -----------------------------------------------------------------------------

// how far apart stations are, by the zone they are in
static
auto impl_city_station_spacing(csim::CityZone const zone) -> i32
{
	switch (zone) {
		case csim::CityZone::Core: return 90;
		case csim::CityZone::Urban: return 110;
		case csim::CityZone::Commercial: return 140;
		case csim::CityZone::Residential: return 170;
		case csim::CityZone::Rural: return 0;
	}
	return 0;
}

// tiles of stairs at a station, and how far from crossings they keep
static constexpr i32 skImplCityStationStairs = 4;
static constexpr i32 skImplCityStationClear = 6;

// returns where stations go along the avenue, away from crossings, closer
//   together the busier the town, only where the zone is at least as busy
static
auto impl_city_stations(
	ImplCityPlanData const & data,
	u32 const roadIndex,
	csim::CityZone const quietest,
	std::vector<i32> const & avoid
) -> std::vector<i32>
{
	csim::CityRoad const & road = data.roads.roads[roadIndex];
	std::vector<i32> stations {};
	i32 last = -100000;
	for (i32 along = 24; along + 24 < road.to; along += 2) {
		// -- busy enough, and far enough from the last
		i32 const across = road.band + road.width / 2;
		i32v2 const tile = road.vertical ? i32v2 { across, along } : i32v2 { along, across };
		csim::CityZone const zone = csim::city_zone_of_density(
			csim::city_fields_density_at(data.fields, tile)
		);
		if (static_cast<u32>(zone) > static_cast<u32>(quietest)) { continue; }
		if (along - last < impl_city_station_spacing(zone)) { continue; }

		// -- clear of crossing roads and other stations
		bool clear = true;
		for (csim::CityRoad const & other : data.roads.roads) {
			if (!other.laid || other.vertical == road.vertical) { continue; }
			i32 const low = other.band - skImplCityStationClear;
			i32 const high = other.band + other.width + skImplCityStationClear;
			bool const touches = (
				(road.vertical ? other.paving.min.x : other.paving.min.y) <= road.band + road.width
				&& (road.vertical ? other.paving.max.x : other.paving.max.y) >= road.band - 1
			);
			if (touches && along + skImplCityStationStairs > low && along < high) {
				clear = false;
				break;
			}
		}
		for (i32 const other : avoid) {
			if (i32_abs(other - along) < 16) { clear = false; }
		}
		if (!clear) { continue; }
		stations.emplace_back(along);
		last = along;
	}
	return stations;
}

// lays tram lines along the avenues: rails above both, and tunnels below the
//   busiest part of town
static
auto impl_city_transit_plan(ImplCityPlanData & data) -> void
{
	for (u32 index = 0u; index < data.roads.roads.size(); ++index) {
		csim::CityRoad const & road = data.roads.roads[index];
		if (road.roadClass != csim::CityRoadClass::Avenue) { continue; }
		i32 const length = road.to + 1;
		std::string const & street = data.streets[index].name;

		// -- rails above it, stairs down to both sidewalks
		std::vector<i32> const above = impl_city_stations(data, index, csim::CityZone::Residential, {});
		data.transit.emplace_back(
			csim::CityTransitLine {
				.name = street + " rail",
				.kind = csim::CityTransitKind::Suspended,
				.road = index,
				.origin = road.vertical ? i32v2 { road.band, 0 } : i32v2 { 0, road.band },
				.length = length,
				.down = road.vertical,
				.stations = above,
			}
		);

		// -- a tunnel below the middle of town, stairs up to one sidewalk
		std::vector<i32> const below = impl_city_stations(data, index, csim::CityZone::Urban, above);
		if (below.size() < 2u) { continue; }
		data.transit.emplace_back(
			csim::CityTransitLine {
				.name = street + " underground",
				.kind = csim::CityTransitKind::Underground,
				.road = index,
				.origin = road.vertical ? i32v2 { road.band - 6, 0 } : i32v2 { 0, road.band - 6 },
				.length = length,
				.down = road.vertical,
				.stations = below,
			}
		);
	}
}

// leaves homes empty until no more live in town than it is built for, flats
//   before houses
static
auto impl_city_homes_empty(ImplCityPlanData & data) -> void
{
	// -- everyone who would live in town
	u32 people = 0u;
	for (csim::CityBuilding const & building : data.buildings) {
		people += csim::city_building_residents(building);
	}
	if (people <= data.info.peopleMax) { return; }

	// -- homes in a shuffled order, flats first
	struct Home { bool house; u64 order; usize building; usize site; };
	std::vector<Home> homes {};
	for (usize index = 0u; index < data.buildings.size(); ++index) {
		csim::CityBuilding const & building = data.buildings[index];
		for (usize site = 0u; site < building.sites.size(); ++site) {
			if (building.sites[site].residents == 0u) { continue; }
			u64 const order = csim::hash_u64_combine(
				data.info.seed ^ 0xe3e7u,
				index * 1024u + site
			);
			bool const house = (
				building.use == csim::CityUse::House
				|| building.use == csim::CityUse::Farm
			);
			homes.emplace_back(Home { house, order, index, site });
		}
	}
	std::ranges::sort(
		homes,
		[](Home const & a, Home const & b) {
			if (a.house != b.house) { return !a.house; }
			return a.order < b.order;
		}
	);

	// -- emptied until few enough are left
	for (Home const & home : homes) {
		if (people <= data.info.peopleMax) { break; }
		u32 & residents = data.buildings[home.building].sites[home.site].residents;
		people -= residents;
		residents = 0u;
	}
}

// how far trees keep from the stairs of stations
static constexpr i32 skImplCityTreeStationClear = 8;

// takes away trees standing where station stairs come down
static
auto impl_city_trees_clear(ImplCityPlanData & data) -> void
{
	std::erase_if(
		data.roads.trees,
		[&](i32v2 const tree) {
			for (csim::CityTransitLine const & line : data.transit) {
				csim::CityRoad const & road = data.roads.roads[line.road];
				i32 const across = road.vertical ? tree.x : tree.y;
				i32 const along = road.vertical ? tree.y : tree.x;
				bool const on = across >= road.band && across < road.band + road.width;
				if (!on) { continue; }
				for (i32 const station : line.stations) {
					bool const near = (
						along >= station - skImplCityTreeStationClear
						&& along <= station + skImplCityTreeStationClear
					);
					if (near) { return true; }
				}
			}
			return false;
		}
	);
}

// -----------------------------------------------------------------------------
// -- city plan
// -----------------------------------------------------------------------------

auto csim::city_plan_create(
	CityPlanCreateInfo const & createInfo,
	std::source_location const loc
) -> CityPlan
{
	ImplCityPlanData data {};
	data.info = createInfo;

	// -- the land, its roads and its lots
	data.fields = city_fields_create(
		CityFieldsCreateInfo {
			.seed = createInfo.seed,
			.dim = createInfo.dim,
			.center = createInfo.center,
			.reach = createInfo.reach,
			.villages = createInfo.villages,
		}
	);
	data.roads = city_roads_create(
		CityRoadsCreateInfo {
			.seed = createInfo.seed,
			.dim = createInfo.dim,
			.center = createInfo.center,
			.fields = &data.fields,
		}
	);
	data.lots = city_lots_create(
		CityLotsCreateInfo {
			.seed = createInfo.seed,
			.roads = &data.roads,
			.fields = &data.fields,
		}
	);

	// -- what goes where
	data.placements = city_program_assign(
		CityProgramInfo {
			.seed = createInfo.seed,
			.lots = &data.lots,
			.roads = &data.roads,
			.fields = &data.fields,
			.center = createInfo.center,
			.peopleMax = createInfo.peopleMax,
		}
	);
	impl_city_streets_name(data);
	impl_city_addresses_number(data);

	// -- every building, laid out on its lot
	for (usize index = 0u; index < data.lots.size(); ++index) {
		CityLot const & lot = data.lots[index];
		CityPlacement const & placement = data.placements[index];
		CityRoad const & road = data.roads.roads[lot.road];
		std::string const name = (
			placement.use == CityUse::House
			? std::format("{} {}", data.addresses[index].number, data.streets[lot.road].name)
			: placement.name
		);
		CityBuilding building = city_template_build(
			CityTemplateInfo {
				.seed = createInfo.seed,
				.lotIndex = static_cast<u32>(index),
				.lot = &lot,
				.use = placement.use,
				.name = name,
				.address = std::format(
					"{} {}",
					data.addresses[index].number,
					data.streets[lot.road].name
				),
				.sidewalk = road.sidewalk,
				.faith = placement.faith,
				.groundUse = placement.groundUse,
				.groundName = placement.groundName,
				.newsstand = placement.newsstand,
				.newsstandName = placement.newsstandName,
				.venueSize = 2u,
			}
		);
		city_building_place(building, lot);
		data.buildings.emplace_back(std::move(building));
	}

	// -- no more people than the town is built for, and trams along the avenues
	impl_city_homes_empty(data);
	impl_city_transit_plan(data);
	impl_city_trees_clear(data);
	return impl_city_plan_pool().allocate(std::move(data), loc);
}

auto csim::city_plan_destroy(CityPlan const plan) -> void
{
	impl_city_plan_pool().free(plan);
}

auto csim::city_plan_info(CityPlan const plan) -> CityPlanCreateInfo const &
{
	return impl_city_plan_data(plan).info;
}

auto csim::city_plan_fields(CityPlan const plan) -> CityFields const &
{
	return impl_city_plan_data(plan).fields;
}

auto csim::city_plan_roads(CityPlan const plan) -> CityRoads const &
{
	return impl_city_plan_data(plan).roads;
}

auto csim::city_plan_lots(CityPlan const plan) -> srat::slice<CityLot const>
{
	return impl_city_slice(impl_city_plan_data(plan).lots);
}

auto csim::city_plan_placements(
	CityPlan const plan
) -> srat::slice<CityPlacement const>
{
	return impl_city_slice(impl_city_plan_data(plan).placements);
}

auto csim::city_plan_buildings(
	CityPlan const plan
) -> srat::slice<CityBuilding const>
{
	return impl_city_slice(impl_city_plan_data(plan).buildings);
}

auto csim::city_plan_streets(CityPlan const plan) -> srat::slice<CityStreet const>
{
	return impl_city_slice(impl_city_plan_data(plan).streets);
}

auto csim::city_plan_addresses(
	CityPlan const plan
) -> srat::slice<CityAddress const>
{
	return impl_city_slice(impl_city_plan_data(plan).addresses);
}

auto csim::city_plan_transit(
	CityPlan const plan
) -> srat::slice<CityTransitLine const>
{
	return impl_city_slice(impl_city_plan_data(plan).transit);
}

auto csim::city_plan_lot_at(
	CityPlan const plan,
	i32v2 const tile
) -> std::optional<u32>
{
	std::vector<CityLot> const & lots = impl_city_plan_data(plan).lots;
	for (usize index = 0u; index < lots.size(); ++index) {
		i32bbox2 const box = lots[index].bounds;
		bool const inside = (
			tile.x >= box.min.x && tile.x <= box.max.x
			&& tile.y >= box.min.y && tile.y <= box.max.y
		);
		if (inside) { return static_cast<u32>(index); }
	}
	return std::nullopt;
}

auto csim::city_plan_address_text(
	CityPlan const plan,
	u32 const lot
) -> std::string
{
	ImplCityPlanData const & data = impl_city_plan_data(plan);
	CityAddress const & address = data.addresses[lot];
	return std::format("{} {}", address.number, data.streets[address.road].name);
}
