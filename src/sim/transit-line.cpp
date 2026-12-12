#include <sim/transit-line.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <format>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplTransitLineData {
	csim::TransitLineCreateInfo info;
	std::vector<csim::TransitVehicle> vehicles;
	csim::TransitLineService service;
};

static constexpr u32 skImplTransitLineMaxCount = 1u << 8u;
static constexpr u32 skImplTransitVehicleMaxCount = 1u << 12u;

using ImplTransitLinePool = // (
	srat::HandlePool<csim::TransitLine, ImplTransitLineData>
; // )

using ImplTransitVehiclePool = // (
	srat::HandlePool<csim::TransitVehicle, csim::TransitVehicleData>
; // )

static
auto impl_transit_line_pool() -> ImplTransitLinePool &
{
	static ImplTransitLinePool sPool = (
		ImplTransitLinePool::create(skImplTransitLineMaxCount, "transit-line")
	);
	return sPool;
}

static
auto impl_transit_vehicle_pool() -> ImplTransitVehiclePool &
{
	static ImplTransitVehiclePool sPool = (
		ImplTransitVehiclePool::create(
			skImplTransitVehicleMaxCount,
			"transit-vehicle"
		)
	);
	return sPool;
}

// every live line, in creation order
static
auto impl_transit_lines() -> std::vector<csim::TransitLine> &
{
	static std::vector<csim::TransitLine> sLines {};
	return sLines;
}

static
auto impl_transit_lines_version() -> u64 &
{
	static u64 sVersion = 0u;
	return sVersion;
}

// the line's vehicle each vehicle is, by vehicle id
static
auto impl_transit_vehicles() -> std::unordered_map<u64, csim::TransitVehicle> &
{
	static std::unordered_map<u64, csim::TransitVehicle> sVehicles {};
	return sVehicles;
}

static
auto impl_transit_line_data(
	csim::TransitLine const line
) -> ImplTransitLineData &
{
	ImplTransitLineData * const data = impl_transit_line_pool().get(line);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// returns about how long a lap takes before any was measured, stopping at
//   half the calls
static
auto impl_transit_lap_guess(csim::TransitLineCreateInfo const & info) -> u64
{
	u64 const driving = info.route.size() / info.speed + 1u;
	return driving + info.calls.size() * info.dwell.ticks / 2u;
}

// share of the top speed a vehicle gains and loses each tick, out of 100
// all of it, as a tick is a long time for a vehicle on rails
static constexpr u32 skImplTransitAcceleration = 100u;
static constexpr u32 skImplTransitBraking = 100u;

// creates one of the line's vehicles, in the depot
static
auto impl_transit_vehicle_create(
	csim::TransitLine const line,
	u32 const number
) -> csim::TransitVehicle
{
	// -- what moves
	csim::TransitLineCreateInfo const & info = (
		impl_transit_line_data(line).info
	);
	u32 const top = info.speed * csim::skVehicleSpeedUnit;
	csim::Vehicle const vehicle = csim::vehicle_create(
		csim::VehicleCreateInfo {
			.name = std::format("{} {}", info.name, number),
			.zone = info.zone,
			.cars = info.cars,
			.topSpeed = top,
			.acceleration = std::max(top * skImplTransitAcceleration / 100u, 1u),
			.braking = std::max(top * skImplTransitBraking / 100u, 1u),
			.turnsInPlace = false,
		}
	);
	csim::vehicle_route_set(
		vehicle,
		csim::VehicleRoute { .tiles = info.route, .loops = true },
		0u
	);

	// -- serving the line
	csim::TransitVehicle const serving = impl_transit_vehicle_pool().allocate(
		csim::TransitVehicleData {
			.line = line,
			.vehicle = vehicle,
			.call = std::nullopt,
			.departs = {},
			.nextCall = 0u,
			.parked = true,
			.parkedAt = {},
			.leftAt = {},
			.driver = entt::null,
		}
	);
	impl_transit_vehicles().emplace(vehicle.id, serving);
	return serving;
}

// -----------------------------------------------------------------------------
// -- transit line
// -----------------------------------------------------------------------------

auto csim::transit_line_create(
	TransitLineCreateInfo const & createInfo,
	std::source_location const loc
) -> TransitLine
{
	SRAT_ASSERT(!createInfo.route.empty() && !createInfo.calls.empty());
	SRAT_ASSERT(createInfo.vehicleCount > 0u && createInfo.cars > 0u);
	SRAT_ASSERT(createInfo.speed > 0u);

	// -- line
	TransitLine const line = (
		impl_transit_line_pool().allocate(
			ImplTransitLineData {
				.info = createInfo,
				.vehicles = {},
				.service = {
					.laps = {},
					.lapTime = impl_transit_lap_guess(createInfo),
					.running = 0u,
					.wanted = 1u,
					.sentAt = std::nullopt,
				},
			},
			loc
		)
	);
	impl_transit_lines().emplace_back(line);
	impl_transit_lines_version() += 1u;

	// -- vehicles
	for (u32 index = 0u; index < createInfo.vehicleCount; ++index) {
		TransitVehicle const vehicle = (
			impl_transit_vehicle_create(line, index + 1u)
		);
		impl_transit_line_data(line).vehicles.emplace_back(vehicle);
	}
	return line;
}

auto csim::transit_line_destroy(TransitLine const line) -> void
{
	// -- vehicles
	ImplTransitLineData & lineData = impl_transit_line_data(line);
	for (TransitVehicle const vehicle : lineData.vehicles) {
		Vehicle const moving = transit_vehicle_data(vehicle).vehicle;
		impl_transit_vehicles().erase(moving.id);
		vehicle_destroy(moving);
		impl_transit_vehicle_pool().free(vehicle);
	}

	// -- line
	std::erase(impl_transit_lines(), line);
	impl_transit_line_pool().free(line);
	impl_transit_lines_version() += 1u;
}

auto csim::transit_line_valid(TransitLine const line) -> bool
{
	return impl_transit_line_pool().valid(line);
}

auto csim::transit_lines() -> srat::slice<TransitLine const>
{
	std::vector<TransitLine> const & live = impl_transit_lines();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::transit_lines_version() -> u64
{
	return impl_transit_lines_version();
}

auto csim::transit_line_info(
	TransitLine const line
) -> TransitLineCreateInfo const &
{
	return impl_transit_line_data(line).info;
}

auto csim::transit_line_vehicles(
	TransitLine const line
) -> srat::slice<TransitVehicle const>
{
	std::vector<TransitVehicle> const & vehicles = (
		impl_transit_line_data(line).vehicles
	);
	return { vehicles.data(), vehicles.size() };
}

auto csim::transit_line_ride_time(
	TransitLine const line,
	u32 const fromCall,
	u32 const toCall
) -> std::optional<CalendarDuration>
{
	// -- everyone gets off before the depot
	ImplTransitLineData const & data = impl_transit_line_data(line);
	std::vector<TransitCall> const & calls = data.info.calls;
	if (toCall <= fromCall || toCall >= calls.size()) { return std::nullopt; }

	// -- as much of a lap as it is of the route
	u64 const tiles = calls[toCall].routeIndex - calls[fromCall].routeIndex;
	u64 const length = data.info.route.size();
	u64 const lap = data.service.lapTime;
	return CalendarDuration { (lap * tiles + length - 1u) / length };
}

auto csim::transit_line_headway(TransitLine const line) -> CalendarDuration
{
	TransitLineService const & service = impl_transit_line_data(line).service;
	return { service.lapTime / std::max(service.running, 1u) };
}

auto csim::transit_line_status(TransitLine const line) -> TransitLineStatus
{
	TransitLineService const & service = impl_transit_line_data(line).service;
	return {
		.running = service.running,
		.wanted = service.wanted,
		.lap = { service.lapTime },
	};
}

auto csim::transit_line_car_position(
	TransitLine const line,
	u32 const cursor,
	u32 const car
) -> i32v2
{
	std::vector<i32v2> const & route = impl_transit_line_data(line).info.route;
	u32 const length = static_cast<u32>(route.size());
	u32 const back = car * static_cast<u32>(skTransitCarSize) % length;
	return route[(cursor + length - back) % length];
}

// -----------------------------------------------------------------------------
// -- transit vehicle
// -----------------------------------------------------------------------------

auto csim::transit_vehicle_data(
	TransitVehicle const vehicle
) -> TransitVehicleData const &
{
	return transit_vehicle_data_mut(vehicle);
}

auto csim::transit_vehicle_data_mut(
	TransitVehicle const vehicle
) -> TransitVehicleData &
{
	TransitVehicleData * const data = impl_transit_vehicle_pool().get(vehicle);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

auto csim::transit_vehicle_of_zone(
	Zone const zone
) -> std::optional<TransitVehicle>
{
	std::optional<Vehicle> const vehicle = vehicle_of_zone(zone);
	if (!vehicle) { return std::nullopt; }
	auto const found = impl_transit_vehicles().find(vehicle->id);
	if (found == impl_transit_vehicles().end()) { return std::nullopt; }
	return found->second;
}

auto csim::transit_line_service(TransitLine const line) -> TransitLineService &
{
	return impl_transit_line_data(line).service;
}
