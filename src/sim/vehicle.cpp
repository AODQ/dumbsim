#include <sim/vehicle.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static constexpr u32 skImplVehicleMaxCount = 1u << 12u;

using ImplVehiclePool = // (
	srat::HandlePool<csim::Vehicle, csim::VehicleData>
; // )

static
auto impl_vehicle_pool() -> ImplVehiclePool &
{
	static ImplVehiclePool sPool = (
		ImplVehiclePool::create(skImplVehicleMaxCount, "vehicle")
	);
	return sPool;
}

// every live vehicle, in creation order
static
auto impl_vehicles() -> std::vector<csim::Vehicle> &
{
	static std::vector<csim::Vehicle> sVehicles {};
	return sVehicles;
}

// the vehicle each zone is the inside of, by zone id
static
auto impl_vehicle_zones() -> std::unordered_map<u64, csim::Vehicle> &
{
	static std::unordered_map<u64, csim::Vehicle> sZones {};
	return sZones;
}

static
auto impl_vehicle_data(csim::Vehicle const vehicle) -> csim::VehicleData &
{
	csim::VehicleData * const data = impl_vehicle_pool().get(vehicle);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// keeps the inside about where the vehicle is
static
auto impl_vehicle_inside_place(csim::Vehicle const vehicle) -> void
{
	csim::VehicleData const & data = impl_vehicle_data(vehicle);
	if (data.route.tiles.empty()) { return; }
	csim::zone_world_origin_set(
		data.inside,
		csim::zone_local_to_world(
			data.info.zone,
			csim::vehicle_car_position(
				vehicle,
				data.cursor,
				data.info.cars - 1u
			)
		)
	);
}

// -----------------------------------------------------------------------------
// -- vehicle
// -----------------------------------------------------------------------------

auto csim::vehicle_create(
	VehicleCreateInfo const & createInfo,
	std::source_location const loc
) -> Vehicle
{
	SRAT_ASSERT(createInfo.cars > 0u);

	// -- inside
	u32v2 const dim {
		static_cast<u32>(skVehicleCarSize) * createInfo.cars,
		static_cast<u32>(skVehicleCarSize),
	};
	Zone const inside = zone_create(
		ZoneCreateInfo {
			.debugName = createInfo.name.c_str(),
			.worldOrigin = { 0, 0 },
			.level = zone_level(createInfo.zone),
			.dim = dim,
			.fill = {
				.kind = TileKind::Floor,
				.material = TileMaterial::Wood,
				.height = TileHeight::Flat,
			},
		}
	);
	ZoneRegion const insideRegion = zone_region_create(
		ZoneRegionCreateInfo {
			.name = createInfo.name.c_str(),
			.zone = inside,
			.bounds = {
				{ 0, 0 },
				{ static_cast<i32>(dim.x) - 1, static_cast<i32>(dim.y) - 1 },
			},
		}
	);
	WorldSite const site = world_site_create(
		WorldSiteCreateInfo {
			.name = createInfo.name.c_str(),
			.kind = WorldSiteKind::Vehicle,
		}
	);
	world_site_area_add(
		site,
		{ .region = insideRegion, .role = WorldSiteAreaRole::General }
	);

	// -- vehicle, off the road until it has somewhere to go
	Vehicle const vehicle = impl_vehicle_pool().allocate(
		VehicleData {
			.info = createInfo,
			.inside = inside,
			.insideRegion = insideRegion,
			.site = site,
			.route = {},
			.routeVersion = 0u,
			.cursor = 0u,
			.previousCursor = 0u,
			.speed = 0u,
			.progress = 0u,
			.order = {},
			.condition = VehicleCondition::Working,
			.stored = true,
			.turnedAt = std::nullopt,
			.turning = false,
		},
		loc
	);
	impl_vehicles().emplace_back(vehicle);
	impl_vehicle_zones().emplace(inside.id, vehicle);
	return vehicle;
}

auto csim::vehicle_destroy(Vehicle const vehicle) -> void
{
	VehicleData const data = impl_vehicle_data(vehicle);
	world_site_destroy(data.site);
	zone_region_destroy(data.insideRegion);
	impl_vehicle_zones().erase(data.inside.id);
	zone_destroy(data.inside);
	std::erase(impl_vehicles(), vehicle);
	impl_vehicle_pool().free(vehicle);
}

auto csim::vehicle_valid(Vehicle const vehicle) -> bool
{
	return impl_vehicle_pool().valid(vehicle);
}

auto csim::vehicles() -> srat::slice<Vehicle const>
{
	std::vector<Vehicle> const & live = impl_vehicles();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::vehicle_data(Vehicle const vehicle) -> VehicleData const &
{
	return impl_vehicle_data(vehicle);
}

auto csim::vehicle_of_zone(Zone const zone) -> std::optional<Vehicle>
{
	auto const found = impl_vehicle_zones().find(zone.id);
	if (found == impl_vehicle_zones().end()) { return std::nullopt; }
	return found->second;
}

auto csim::vehicle_route_set(
	Vehicle const vehicle,
	VehicleRoute const & route,
	u32 const cursor
) -> void
{
	SRAT_ASSERT(!route.tiles.empty());
	VehicleData & data = impl_vehicle_data(vehicle);
	data.route = route;
	data.routeVersion += 1u;
	data.cursor = cursor;
	data.previousCursor = cursor;
	data.turnedAt.reset();
	data.turning = false;
	data.progress = 0u;
	impl_vehicle_inside_place(vehicle);
}

auto csim::vehicle_order_set(
	Vehicle const vehicle,
	VehicleOrder const & order
) -> void
{
	impl_vehicle_data(vehicle).order = order;
}

auto csim::vehicle_store(Vehicle const vehicle, bool const stored) -> void
{
	VehicleData & data = impl_vehicle_data(vehicle);
	data.stored = stored;
	data.speed = 0u;
	data.progress = 0u;
}

auto csim::vehicle_condition_set(
	Vehicle const vehicle,
	VehicleCondition const condition
) -> void
{
	impl_vehicle_data(vehicle).condition = condition;
}

auto csim::vehicle_route_end(Vehicle const vehicle) -> u32
{
	VehicleData const & data = impl_vehicle_data(vehicle);
	u32 const behind = (
		static_cast<u32>(skVehicleCarSize) * (data.info.cars - 1u)
	);
	return static_cast<u32>(data.route.tiles.size()) + behind;
}

auto csim::vehicle_car_position(
	Vehicle const vehicle,
	u32 const cursor,
	u32 const car
) -> i32v2
{
	// -- going round, behind the start is the end
	VehicleRoute const & route = impl_vehicle_data(vehicle).route;
	u32 const length = static_cast<u32>(route.tiles.size());
	u32 const back = car * static_cast<u32>(skVehicleCarSize);
	if (route.loops) {
		return route.tiles[(cursor + length - back % length) % length];
	}

	// -- or bunched up at either end
	u32 const at = cursor > back ? cursor - back : 0u;
	return route.tiles[std::min(at, length - 1u)];
}

auto csim::vehicle_move(
	Vehicle const vehicle,
	u32 const cursor,
	u32 const speed,
	u32 const progress
) -> void
{
	VehicleData & data = impl_vehicle_data(vehicle);
	data.previousCursor = data.cursor;
	data.cursor = cursor;
	data.speed = speed;
	data.progress = progress;
	data.turning = false;
	impl_vehicle_inside_place(vehicle);
}

auto csim::vehicle_turn(Vehicle const vehicle, bool const turning) -> void
{
	VehicleData & data = impl_vehicle_data(vehicle);
	data.turning = turning;
	if (turning) { data.turnedAt = data.cursor; }
}

auto csim::vehicle_route_turns_at(Vehicle const vehicle, u32 const at) -> bool
{
	VehicleData const & data = impl_vehicle_data(vehicle);
	std::vector<i32v2> const & tiles = data.route.tiles;
	if (at == 0u || at + 1u >= tiles.size()) { return false; }
	i32v2 const before = tiles[at] - tiles[at - 1u];
	i32v2 const after = tiles[at + 1u] - tiles[at];
	return before != after;
}
