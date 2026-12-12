#include <sim/delivery.hpp>

#include <sim/house.hpp>
#include <sim/traffic.hpp>
#include <sim/zone.hpp>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <limits>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how fast vans go, speed up and brake, in sixteenths of a tile per tick
static constexpr u32 skImplDeliveryVanSpeed = 12u * csim::skVehicleSpeedUnit;
static constexpr u32 skImplDeliveryVanAcceleration = 3u * csim::skVehicleSpeedUnit;
static constexpr u32 skImplDeliveryVanBraking = 6u * csim::skVehicleSpeedUnit;

// how deep the sidewalk beside a stopped van is that people get in and out on
static constexpr i32 skImplDeliveryCurbDepth = 2;

struct ImplDeliveryStreets {
	csim::Zone zone;
	u32v2 dim;
	// one where a van fits with its top left tile there
	std::vector<u8> fits;
	// by site id
	std::unordered_map<u64, csim::DeliveryStop> stops;
	std::vector<csim::ZoneRegion> curbs;
};

static
auto impl_delivery_streets() -> ImplDeliveryStreets &
{
	static ImplDeliveryStreets sStreets {};
	return sStreets;
}

struct ImplDeliveryDepot {
	csim::DeliveryDepotCreateInfo info;
	std::vector<csim::Vehicle> vans;
	std::vector<csim::DeliveryOrder> orders;
	// the first message in the order channel not yet looked at
	csim::CommsMessageIndex ordersRead { 0u };
};

struct ImplDeliveryVan {
	csim::DeliveryDepot depot;
	entt::entity driver;
};

struct ImplDeliveryDepots {
	std::vector<csim::DeliveryDepot> depots;
	std::vector<ImplDeliveryDepot> data;
	// by vehicle id
	std::unordered_map<u64, ImplDeliveryVan> vans;
	csim::DeliveryStats stats;
};

static
auto impl_delivery_depots() -> ImplDeliveryDepots &
{
	static ImplDeliveryDepots sDepots {};
	return sDepots;
}

static
auto impl_delivery_depot(csim::DeliveryDepot const depot) -> ImplDeliveryDepot &
{
	return impl_delivery_depots().data[depot.id - 1u];
}

static
auto impl_delivery_index(ImplDeliveryStreets const & streets, i32v2 const at)
	-> usize
{
	return (
		static_cast<usize>(at.y) * streets.dim.x + static_cast<usize>(at.x)
	);
}

static
auto impl_delivery_inside(
	ImplDeliveryStreets const & streets,
	i32v2 const at
) -> bool
{
	return (
		at.x >= 0 && at.y >= 0
		&& at.x < static_cast<i32>(streets.dim.x)
		&& at.y < static_cast<i32>(streets.dim.y)
	);
}

// returns true if a van fits with its top left tile there
static
auto impl_delivery_fits(
	ImplDeliveryStreets const & streets,
	i32v2 const at
) -> bool
{
	return (
		impl_delivery_inside(streets, at)
		&& streets.fits[impl_delivery_index(streets, at)] != 0u
	);
}

// returns true if every tile of the box is the kind wanted
template <typename Fn>
static
auto impl_delivery_box_all(
	csim::Zone const zone,
	i32bbox2 const box,
	Fn const & wanted
) -> bool
{
	for (i32 y = box.min.y; y <= box.max.y; ++y) {
		for (i32 x = box.min.x; x <= box.max.x; ++x) {
			if (!wanted(csim::zone_tile(zone, { x, y }))) { return false; }
		}
	}
	return true;
}

static
auto impl_delivery_drivable(csim::Tile const & tile) -> bool
{
	return (
		csim::tile_road(tile)
		|| tile.material == csim::TileMaterial::Crosswalk
		|| tile.material == csim::TileMaterial::Parking
	);
}

// the sidewalk on each side of a van standing there, if all of it can be
//   stood on
static
auto impl_delivery_curbs(
	csim::Zone const zone,
	i32v2 const at
) -> std::vector<i32bbox2>
{
	i32 const size = csim::skVehicleCarSize;
	i32 const depth = skImplDeliveryCurbDepth;
	srat::array<i32bbox2, 4> const sides {{
		{ at + i32v2 { 0, -depth }, at + i32v2 { size - 1, -1 } },
		{ at + i32v2 { 0, size }, at + i32v2 { size - 1, size + depth - 1 } },
		{ at + i32v2 { -depth, 0 }, at + i32v2 { -1, size - 1 } },
		{ at + i32v2 { size, 0 }, at + i32v2 { size + depth - 1, size - 1 } },
	}};
	std::vector<i32bbox2> curbs {};
	for (i32bbox2 const & side : sides) {
		if (impl_delivery_box_all(zone, side, csim::tile_standable)) {
			curbs.emplace_back(side);
		}
	}
	return curbs;
}

static
auto impl_delivery_box_middle(i32bbox2 const box) -> i32v2
{
	return i32v2 {
		(box.min.x + box.max.x) / 2,
		(box.min.y + box.max.y) / 2,
	};
}

// returns the middle of the region, on the ground of the zone
static
auto impl_delivery_region_middle(
	csim::Zone const zone,
	csim::ZoneRegion const region
) -> i32v2
{
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	i32v2 const local = impl_delivery_box_middle(bounds);
	i32v2 const world = (
		csim::zone_world_origin(csim::zone_region_zone(region)) + local
	);
	return csim::zone_world_to_local(zone, world);
}

static
auto impl_delivery_distance(i32v2 const a, i32v2 const b) -> i32
{
	return std::abs(a.x - b.x) + std::abs(a.y - b.y);
}

// -----------------------------------------------------------------------------
// -- delivery streets
// -----------------------------------------------------------------------------

auto csim::delivery_streets_create(Zone const zone) -> void
{
	// -- everywhere a van fits
	delivery_streets_clear();
	ImplDeliveryStreets & streets = impl_delivery_streets();
	streets.zone = zone;
	streets.dim = zone_dim(zone);
	streets.fits.assign(
		static_cast<usize>(streets.dim.x) * streets.dim.y,
		0u
	);
	i32 const size = skVehicleCarSize;
	struct Candidate { i32v2 at; i32bbox2 curb; };
	std::vector<Candidate> candidates {};
	for (i32 y = 0; y + size <= static_cast<i32>(streets.dim.y); ++y) {
		for (i32 x = 0; x + size <= static_cast<i32>(streets.dim.x); ++x) {
			i32v2 const at { x, y };
			i32bbox2 const body { at, at + i32v2 { size - 1, size - 1 } };
			if (!impl_delivery_box_all(zone, body, impl_delivery_drivable)) {
				continue;
			}
			streets.fits[impl_delivery_index(streets, at)] = 1u;

			// -- pulling up there, off any crosswalk
			bool const road = impl_delivery_box_all(zone, body, tile_road);
			if (!road) { continue; }
			for (i32bbox2 const & curb : impl_delivery_curbs(zone, at)) {
				candidates.emplace_back(Candidate { .at = at, .curb = curb });
			}
		}
	}
	if (candidates.empty()) { return; }

	// -- the closest to where things are left at every site
	std::unordered_map<usize, ZoneRegion> curbs {};
	for (WorldSite const site : world_sites()) {
		if (world_site_kind(site) == WorldSiteKind::Vehicle) { continue; }
		if (world_site_areas(site).empty()) { continue; }
		i32v2 const target = (
			impl_delivery_region_middle(zone, delivery_drop_region(site))
		);
		usize best = 0u;
		i32 bestDistance = std::numeric_limits<i32>::max();
		for (usize index = 0u; index < candidates.size(); ++index) {
			i32bbox2 const & curb = candidates[index].curb;
			i32 const distance = (
				impl_delivery_distance(impl_delivery_box_middle(curb), target)
			);
			if (distance >= bestDistance) { continue; }
			best = index;
			bestDistance = distance;
		}
		auto [found, fresh] = curbs.try_emplace(best, ZoneRegion {});
		if (fresh) {
			found->second = zone_region_create(
				ZoneRegionCreateInfo {
					.name = "curb",
					.zone = zone,
					.bounds = candidates[best].curb,
				}
			);
			streets.curbs.emplace_back(found->second);
		}
		streets.stops.emplace(
			site.id,
			DeliveryStop { .at = candidates[best].at, .curb = found->second }
		);
	}
}

auto csim::delivery_streets_clear() -> void
{
	ImplDeliveryStreets & streets = impl_delivery_streets();
	for (ZoneRegion const curb : streets.curbs) { zone_region_destroy(curb); }
	streets = {};
}

auto csim::delivery_streets_zone() -> Zone
{
	return impl_delivery_streets().zone;
}

auto csim::delivery_stop_of_site(
	WorldSite const site
) -> std::optional<DeliveryStop>
{
	ImplDeliveryStreets const & streets = impl_delivery_streets();
	auto const found = streets.stops.find(site.id);
	if (found == streets.stops.end()) { return std::nullopt; }
	return found->second;
}

auto csim::delivery_drop_region(WorldSite const site) -> ZoneRegion
{
	House const * const house = house_of_site(site);
	if (house) { return house->doorstep; }
	return world_site_areas(site)[0].region;
}

auto csim::delivery_route(
	i32v2 const from,
	i32v2 const to,
	srat::slice<i32v2 const> const avoid
) -> std::vector<i32v2>
{
	// -- breadth first from the start, around anything to keep clear of
	ImplDeliveryStreets const & streets = impl_delivery_streets();
	i32 const size = skVehicleCarSize;
	auto const passable = [&](i32v2 const at) {
		if (!impl_delivery_fits(streets, at)) { return false; }
		return std::ranges::none_of(avoid, [&](i32v2 const other) {
			return (
				std::abs(other.x - at.x) < size && std::abs(other.y - at.y) < size
			);
		});
	};
	if (!impl_delivery_fits(streets, from) || !passable(to)) { return {}; }
	usize const count = streets.fits.size();
	std::vector<i64> before(count, -1);
	usize const start = impl_delivery_index(streets, from);
	usize const goal = impl_delivery_index(streets, to);
	before[start] = static_cast<i64>(start);
	std::vector<i32v2> open { from };
	srat::array<i32v2, 4> const steps {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	}};
	for (usize next = 0u; next < open.size() && before[goal] < 0; ++next) {
		i32v2 const at = open[next];
		for (i32v2 const step : steps) {
			i32v2 const ahead = at + step;
			if (!passable(ahead)) { continue; }
			usize const index = impl_delivery_index(streets, ahead);
			if (before[index] >= 0) { continue; }
			before[index] = static_cast<i64>(impl_delivery_index(streets, at));
			open.emplace_back(ahead);
		}
	}
	if (before[goal] < 0) { return {}; }

	// -- and back from the end
	std::vector<i32v2> route {};
	for (usize at = goal; ; at = static_cast<usize>(before[at])) {
		route.emplace_back(
			i32v2 {
				static_cast<i32>(at % streets.dim.x),
				static_cast<i32>(at / streets.dim.x),
			}
		);
		if (at == start) { break; }
	}
	std::ranges::reverse(route);
	return route;
}

// -----------------------------------------------------------------------------
// -- delivery depot
// -----------------------------------------------------------------------------

auto csim::delivery_depot_create(
	DeliveryDepotCreateInfo const & createInfo,
	std::source_location const
) -> DeliveryDepot
{
	ImplDeliveryDepots & depots = impl_delivery_depots();
	DeliveryDepot const depot { depots.depots.size() + 1u };
	depots.depots.emplace_back(depot);
	ImplDeliveryDepot & data = depots.data.emplace_back(
		ImplDeliveryDepot {
			.info = createInfo,
			.vans = {},
			.orders = {},
			.ordersRead = 0u,
		}
	);
	for (u32 number = 1u; number <= createInfo.vans; ++number) {
		Vehicle const van = vehicle_create(
			VehicleCreateInfo {
				.name = std::format("{} van {}", createInfo.name, number),
				.zone = delivery_streets_zone(),
				.cars = 1u,
				.topSpeed = skImplDeliveryVanSpeed,
				.acceleration = skImplDeliveryVanAcceleration,
				.braking = skImplDeliveryVanBraking,
				.turnsInPlace = true,
			}
		);
		vehicle_route_set(
			van,
			VehicleRoute { .tiles = { createInfo.garage.at }, .loops = false },
			0u
		);
		vehicle_store(van, true);
		data.vans.emplace_back(van);
		depots.vans.emplace(
			van.id,
			ImplDeliveryVan { .depot = depot, .driver = entt::null }
		);
	}
	return depot;
}

auto csim::delivery_depots_clear() -> void
{
	ImplDeliveryDepots & depots = impl_delivery_depots();
	for (ImplDeliveryDepot const & data : depots.data) {
		for (Vehicle const van : data.vans) { vehicle_destroy(van); }
	}
	depots = {};
}

auto csim::delivery_depots() -> srat::slice<DeliveryDepot const>
{
	std::vector<DeliveryDepot> const & depots = impl_delivery_depots().depots;
	return { depots.data(), depots.size() };
}

auto csim::delivery_depot_info(
	DeliveryDepot const depot
) -> DeliveryDepotCreateInfo const &
{
	return impl_delivery_depot(depot).info;
}

auto csim::delivery_depot_of_workplace(
	Workplace const workplace
) -> std::optional<DeliveryDepot>
{
	for (DeliveryDepot const depot : delivery_depots()) {
		if (impl_delivery_depot(depot).info.workplace.id == workplace.id) {
			return depot;
		}
	}
	return std::nullopt;
}

auto csim::delivery_depot_nearest(
	WorldSite const site
) -> std::optional<DeliveryDepot>
{
	std::optional<DeliveryStop> const stop = delivery_stop_of_site(site);
	if (!stop) { return std::nullopt; }
	std::optional<DeliveryDepot> nearest {};
	i32 nearestDistance = std::numeric_limits<i32>::max();
	for (DeliveryDepot const depot : delivery_depots()) {
		i32 const distance = impl_delivery_distance(
			impl_delivery_depot(depot).info.garage.at,
			stop->at
		);
		if (distance >= nearestDistance) { continue; }
		nearest = depot;
		nearestDistance = distance;
	}
	return nearest;
}

auto csim::delivery_depot_vans(
	DeliveryDepot const depot
) -> srat::slice<Vehicle const>
{
	std::vector<Vehicle> const & vans = impl_delivery_depot(depot).vans;
	return { vans.data(), vans.size() };
}

auto csim::delivery_van_claim(
	DeliveryDepot const depot,
	entt::entity const driver
) -> std::optional<Vehicle>
{
	ImplDeliveryDepots & depots = impl_delivery_depots();
	for (Vehicle const van : impl_delivery_depot(depot).vans) {
		ImplDeliveryVan & data = depots.vans.at(van.id);
		if (data.driver != entt::null) { continue; }
		data.driver = driver;
		return van;
	}
	return std::nullopt;
}

auto csim::delivery_van_release(Vehicle const van) -> void
{
	ImplDeliveryVan & data = impl_delivery_depots().vans.at(van.id);
	vehicle_order_set(van, {});
	vehicle_route_set(
		van,
		VehicleRoute {
			.tiles = { impl_delivery_depot(data.depot).info.garage.at },
			.loops = false,
		},
		0u
	);
	vehicle_store(van, true);
	data.driver = entt::null;
}

auto csim::delivery_van_driver(Vehicle const van) -> entt::entity
{
	return impl_delivery_depots().vans.at(van.id).driver;
}

auto csim::delivery_van_of_zone(Zone const zone) -> std::optional<Vehicle>
{
	std::optional<Vehicle> const vehicle = vehicle_of_zone(zone);
	if (!vehicle || !impl_delivery_depots().vans.contains(vehicle->id)) {
		return std::nullopt;
	}
	return vehicle;
}

auto csim::delivery_garage_clear(DeliveryDepot const depot) -> bool
{
	// -- nobody standing there
	ImplDeliveryDepot const & data = impl_delivery_depot(depot);
	Zone const zone = delivery_streets_zone();
	i32 const size = skVehicleCarSize;
	i32v2 const at = data.info.garage.at;
	for (i32 y = at.y; y < at.y + size; ++y) {
		for (i32 x = at.x; x < at.x + size; ++x) {
			if (!(zone_occupant(zone, { x, y }) == skOccupantSentinel)) {
				return false;
			}
		}
	}

	// -- and no vehicle on the road close enough not to stop for it
	for (Vehicle const vehicle : vehicles()) {
		VehicleData const & other = vehicle_data(vehicle);
		if (other.stored || other.info.zone.id != zone.id) { continue; }
		i32 const room = (
			static_cast<i32>(traffic_stopping_distance(vehicle)) + size * 3
		);
		if (impl_delivery_distance(delivery_van_position(vehicle), at) < room) {
			return false;
		}
	}
	return true;
}

auto csim::delivery_van_drive(
	Vehicle const van,
	std::vector<i32v2> const & route
) -> void
{
	vehicle_store(van, false);
	vehicle_route_set(van, VehicleRoute { .tiles = route, .loops = false }, 0u);
	VehicleData const & data = vehicle_data(van);
	vehicle_order_set(
		van,
		VehicleOrder {
			.speed = data.info.topSpeed,
			.stopAt = static_cast<u32>(route.size() - 1u),
		}
	);
}

auto csim::delivery_van_arrived(Vehicle const van) -> bool
{
	VehicleData const & data = vehicle_data(van);
	return (
		!data.stored
		&& data.speed == 0u
		&& data.cursor + 1u >= data.route.tiles.size()
	);
}

auto csim::delivery_van_position(Vehicle const van) -> i32v2
{
	VehicleData const & data = vehicle_data(van);
	return data.route.tiles[
		std::min<usize>(data.cursor, data.route.tiles.size() - 1u)
	];
}

auto csim::delivery_van_detour(Vehicle const van, i32v2 const to) -> bool
{
	VehicleData const & data = vehicle_data(van);
	std::vector<i32v2> others {};
	for (Vehicle const vehicle : vehicles()) {
		VehicleData const & other = vehicle_data(vehicle);
		bool const onRoad = (
			vehicle != van
			&& !other.stored
			&& other.info.zone.id == data.info.zone.id
			&& !other.route.tiles.empty()
		);
		if (onRoad) { others.emplace_back(delivery_van_position(vehicle)); }
	}
	std::vector<i32v2> const route = delivery_route(
		delivery_van_position(van),
		to,
		{ others.data(), others.size() }
	);
	if (route.empty()) { return false; }
	delivery_van_drive(van, route);
	return true;
}

// -----------------------------------------------------------------------------
// -- delivery orders
// -----------------------------------------------------------------------------

auto csim::delivery_order_place(
	DeliveryDepot const depot,
	DeliveryOrder const & order
) -> void
{
	impl_delivery_depot(depot).orders.emplace_back(order);
	impl_delivery_depots().stats.ordered += 1u;
}

auto csim::delivery_orders_receive(DeliveryDepot const depot) -> void
{
	ImplDeliveryDepot & data = impl_delivery_depot(depot);
	CommsChannel const channel = data.info.orders;
	if (channel.id == 0u || !comms_channel_valid(channel)) { return; }
	srat::slice<CommsMessage const> const messages = (
		comms_channel_messages(channel)
	);
	for (usize index = data.ordersRead; index < messages.size(); ++index) {
		CommsMessage const & message = messages[index];
		if (message.content.kind != CommunicationKind::Order) { continue; }
		delivery_order_place(
			depot,
			DeliveryOrder {
				.to = message.content.site,
				.placed = message.timestamp,
			}
		);
	}
	data.ordersRead = static_cast<CommsMessageIndex>(messages.size());
}

auto csim::delivery_orders_return(
	DeliveryDepot const depot,
	std::vector<DeliveryOrder> const & orders
) -> void
{
	std::vector<DeliveryOrder> & waiting = impl_delivery_depot(depot).orders;
	waiting.insert(waiting.begin(), orders.begin(), orders.end());
}

auto csim::delivery_orders(
	DeliveryDepot const depot
) -> srat::slice<DeliveryOrder const>
{
	std::vector<DeliveryOrder> const & orders = impl_delivery_depot(depot).orders;
	return { orders.data(), orders.size() };
}

auto csim::delivery_orders_take(
	DeliveryDepot const depot,
	u32 const count
) -> std::vector<DeliveryOrder>
{
	// -- the oldest
	ImplDeliveryDepot & data = impl_delivery_depot(depot);
	usize const taken = std::min<usize>(count, data.orders.size());
	std::vector<DeliveryOrder> left {
		data.orders.begin(),
		data.orders.begin() + static_cast<std::ptrdiff_t>(taken),
	};
	data.orders.erase(
		data.orders.begin(),
		data.orders.begin() + static_cast<std::ptrdiff_t>(taken)
	);

	// -- each next the closest to the last
	auto const stopAt = [](DeliveryOrder const & order) {
		std::optional<DeliveryStop> const stop = delivery_stop_of_site(order.to);
		return stop ? stop->at : i32v2 { 0, 0 };
	};
	std::vector<DeliveryOrder> ordered {};
	i32v2 from = data.info.garage.at;
	while (!left.empty()) {
		auto const closest = std::ranges::min_element(
			left,
			{},
			[&](DeliveryOrder const & order) {
				return impl_delivery_distance(stopAt(order), from);
			}
		);
		from = stopAt(*closest);
		ordered.emplace_back(*closest);
		left.erase(closest);
	}
	return ordered;
}

auto csim::delivery_stats() -> DeliveryStats &
{
	return impl_delivery_depots().stats;
}
