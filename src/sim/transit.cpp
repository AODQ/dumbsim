#include <sim/transit.hpp>

#include <sim/comms.hpp>
#include <sim/crosswalk.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <format>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// tiles of road ahead that crosswalks are locked at
static constexpr u32 skImplTransitLookahead = 24u;

// tiles kept clear to the vehicle ahead
static constexpr u32 skImplTransitGap = 3u;

// a crosswalk along a line's route
struct ImplTransitCrossing {
	csim::Crosswalk crosswalk;
	// route indices of the front car from where it first touches it to where
	//   the last car leaves it
	u32 enter;
	u32 length;
};

struct ImplTransitLineData {
	csim::TransitLineCreateInfo info;
	std::vector<csim::TransitVehicle> vehicles;
	std::vector<ImplTransitCrossing> crossings;
	// how long the last few laps took, in ticks, latest last
	std::vector<u64> laps;
	// how long a lap takes, as last posted
	u64 lapTime;
	u32 running;
	u32 wanted;
	// when a vehicle last left the depot, if any did yet
	std::optional<csim::CalendarTimestamp> sentAt;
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

// the vehicle each zone is the inside of, by zone id
static
auto impl_transit_zones() -> std::unordered_map<u64, csim::TransitVehicle> &
{
	static std::unordered_map<u64, csim::TransitVehicle> sZones {};
	return sZones;
}

// a way to reach a stop by riding
struct ImplTransitArrival {
	u64 time;
	// the part of the time spent walking between lines
	u64 walking;
	std::vector<csim::TransitRide> rides;
};

// a call of any line
struct ImplTransitStop {
	csim::TransitLine line;
	u32 call;
	csim::ZonePosition platform;
	// the quickest way to every other stop by riding, in the order of stops
	std::vector<ImplTransitArrival> ways;
};

// every call of every line, rebuilt as lines come and go
static
auto impl_transit_stops() -> std::vector<ImplTransitStop> &
{
	static std::vector<ImplTransitStop> sStops {};
	return sStops;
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

static
auto impl_transit_vehicle_data(
	csim::TransitVehicle const vehicle
) -> csim::TransitVehicleData &
{
	csim::TransitVehicleData * const data = (
		impl_transit_vehicle_pool().get(vehicle)
	);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// returns the middle of the region
static
auto impl_transit_middle(csim::ZoneRegion const region) -> csim::ZonePosition
{
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	return {
		.zone = csim::zone_region_zone(region),
		.position = {
			(bounds.min.x + bounds.max.x) / 2,
			(bounds.min.y + bounds.max.y) / 2,
		},
	};
}

// returns how far the route goes from one point to another, going forward
static
auto impl_transit_ahead(
	u32 const routeLength,
	u32 const from,
	u32 const to
) -> u32
{
	return (to + routeLength - from) % routeLength;
}

// finds where the route passes over crosswalks
static
auto impl_transit_crossings_find(
	csim::TransitLineCreateInfo const & info
) -> std::vector<ImplTransitCrossing>
{
	// -- crosswalks under the front car at each point
	u32 const length = static_cast<u32>(info.route.size());
	u32 const tail = static_cast<u32>(csim::skTransitCarSize) * (info.cars - 1u);
	std::vector<ImplTransitCrossing> crossings {};
	auto const touches = [&](csim::Crosswalk const crosswalk, u32 const at) {
		i32bbox2 const box = csim::crosswalk_info(crosswalk).bounds;
		i32v2 const min = info.route[at % length];
		i32 const reach = csim::skTransitCarSize - 1;
		return (
			min.x <= box.max.x && min.x + reach >= box.min.x
			&& min.y <= box.max.y && min.y + reach >= box.min.y
		);
	};
	for (csim::Crosswalk const crosswalk : csim::crosswalks()) {
		if (csim::crosswalk_info(crosswalk).zone.id != info.zone.id) { continue; }
		for (u32 at = 0u; at < length; ++at) {
			bool const enters = (
				touches(crosswalk, at) && !touches(crosswalk, at + length - 1u)
			);
			if (!enters) { continue; }
			u32 over = 1u;
			while (over < length && touches(crosswalk, at + over)) { over += 1u; }
			crossings.emplace_back(
				ImplTransitCrossing {
					.crosswalk = crosswalk,
					.enter = at,
					.length = over + tail,
				}
			);
		}
	}
	return crossings;
}

// returns about how long a lap takes before any was measured, stopping at
//   half the calls
static
auto impl_transit_lap_guess(csim::TransitLineCreateInfo const & info) -> u64
{
	u64 const driving = info.route.size() / info.speed + 1u;
	return driving + info.calls.size() * info.dwell.ticks / 2u;
}

// returns the ticks a path cost takes to walk, with a quarter more for
//   crowds and detours
static
auto impl_transit_walk_ticks(u32 const cost, u32 const speed) -> u64
{
	u64 const ticks = (cost + speed - 1u) / std::max(speed, 1u);
	return ticks + ticks / 4u;
}

// most rides in one trip
static constexpr u32 skImplTransitRidesMax = 3u;

// furthest walk to change between lines, in ticks
static constexpr u64 skImplTransitChangeMax = 100u;

// walking speed used to plan changes between lines
static constexpr u32 skImplTransitChangeSpeed = 19u;

// finds the quickest way from one stop to all the others by riding
static
auto impl_transit_ways_find(
	std::vector<ImplTransitStop> const & stops,
	usize const from
) -> std::vector<ImplTransitArrival>
{
	ImplTransitArrival const never {
		.time = UINT64_MAX,
		.walking = 0u,
		.rides = {},
	};
	std::vector<ImplTransitArrival> best(stops.size(), never);

	// -- waiting at stops, starting with the one
	std::vector<ImplTransitArrival> boards(stops.size(), never);
	boards[from].time = 0u;
	for (u32 ride = 0u; ride < skImplTransitRidesMax; ++ride) {
		// -- ride to the others of the line
		std::vector<ImplTransitArrival> arrivals(stops.size(), never);
		for (usize on = 0u; on < stops.size(); ++on) {
			if (boards[on].time == UINT64_MAX) { continue; }
			csim::TransitLine const line = stops[on].line;
			u64 const wait = csim::transit_line_headway(line).ticks / 2u;
			for (usize off = 0u; off < stops.size(); ++off) {
				if (off == on || stops[off].line != line) { continue; }
				std::optional<csim::CalendarDuration> const riding = (
					csim::transit_line_ride_time(
						line,
						stops[on].call,
						stops[off].call
					)
				);
				if (!riding) { continue; }
				u64 const time = boards[on].time + wait + riding->ticks;
				if (time >= arrivals[off].time) { continue; }
				arrivals[off] = boards[on];
				arrivals[off].time = time;
				arrivals[off].rides.emplace_back(
					csim::TransitRide {
						.line = line,
						.boardCall = stops[on].call,
						.alightCall = stops[off].call,
					}
				);
			}
		}
		for (usize off = 0u; off < stops.size(); ++off) {
			if (arrivals[off].time < best[off].time) { best[off] = arrivals[off]; }
		}

		// -- walk to other lines
		boards.assign(stops.size(), never);
		for (usize off = 0u; off < stops.size(); ++off) {
			if (arrivals[off].time == UINT64_MAX) { continue; }
			for (usize on = 0u; on < stops.size(); ++on) {
				if (stops[on].line == stops[off].line) { continue; }
				u64 const walk = impl_transit_walk_ticks(
					csim::path_walk_estimate(
						stops[off].platform,
						stops[on].platform
					),
					skImplTransitChangeSpeed
				);
				if (walk > skImplTransitChangeMax) { continue; }
				u64 const time = arrivals[off].time + walk;
				if (time >= boards[on].time) { continue; }
				boards[on] = arrivals[off];
				boards[on].time = time;
				boards[on].walking += walk;
			}
		}
	}
	return best;
}

static
auto impl_transit_stops_rebuild() -> void
{
	// -- every call
	std::vector<ImplTransitStop> & stops = impl_transit_stops();
	stops.clear();
	for (csim::TransitLine const line : impl_transit_lines()) {
		csim::TransitLineCreateInfo const & info = (
			impl_transit_line_data(line).info
		);
		for (u32 call = 0u; call < info.calls.size(); ++call) {
			stops.emplace_back(
				ImplTransitStop {
					.line = line,
					.call = call,
					.platform = impl_transit_middle(info.calls[call].platform),
					.ways = {},
				}
			);
		}
	}

	// -- and the ways between them
	for (usize from = 0u; from < stops.size(); ++from) {
		stops[from].ways = impl_transit_ways_find(stops, from);
	}
}

// keeps the vehicle's zone about where the vehicle is
static
auto impl_transit_zone_place(csim::TransitVehicleData const & data) -> void
{
	u32 const last = impl_transit_line_data(data.line).info.cars - 1u;
	csim::zone_world_origin_set(
		data.zone,
		csim::zone_local_to_world(
			impl_transit_line_data(data.line).info.zone,
			csim::transit_line_car_position(data.line, data.cursor, last)
		)
	);
}

// -----------------------------------------------------------------------------
// -- transit line
// -----------------------------------------------------------------------------

// creates one of the line's vehicles, in the depot
static
auto impl_transit_vehicle_create(
	csim::TransitLine const line,
	u32 const number
) -> csim::TransitVehicle
{
	// -- inside
	csim::TransitLineCreateInfo const & info = (
		impl_transit_line_data(line).info
	);
	std::string const name = std::format("{} {}", info.name, number);
	u32v2 const dim {
		static_cast<u32>(csim::skTransitCarSize) * info.cars,
		static_cast<u32>(csim::skTransitCarSize),
	};
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = name.c_str(),
			.worldOrigin = { 0, 0 },
			.level = csim::zone_level(info.zone),
			.dim = dim,
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Wood,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	csim::ZoneRegion const inside = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = name.c_str(),
			.zone = zone,
			.bounds = {
				{ 0, 0 },
				{ static_cast<i32>(dim.x) - 1, static_cast<i32>(dim.y) - 1 },
			},
		}
	);
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name.c_str(),
			.kind = csim::WorldSiteKind::Vehicle,
		}
	);
	csim::world_site_area_add(
		site,
		{ .region = inside, .role = csim::WorldSiteAreaRole::General }
	);

	// -- vehicle
	csim::TransitVehicle const vehicle = (
		impl_transit_vehicle_pool().allocate(
			csim::TransitVehicleData {
				.line = line,
				.zone = zone,
				.inside = inside,
				.site = site,
				.cursor = 0u,
				.previousCursor = 0u,
				.call = std::nullopt,
				.departs = {},
				.nextCall = 0u,
				.parked = true,
				.parkedAt = {},
				.leftAt = {},
			}
		)
	);
	impl_transit_zones().emplace(zone.id, vehicle);
	impl_transit_zone_place(impl_transit_vehicle_data(vehicle));
	return vehicle;
}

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
				.crossings = impl_transit_crossings_find(createInfo),
				.laps = {},
				.lapTime = impl_transit_lap_guess(createInfo),
				.running = 0u,
				.wanted = 1u,
				.sentAt = std::nullopt,
			},
			loc
		)
	);
	impl_transit_lines().emplace_back(line);
	impl_transit_stops_rebuild();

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
		TransitVehicleData const data = impl_transit_vehicle_data(vehicle);
		for (ImplTransitCrossing const & crossing : lineData.crossings) {
			crosswalk_unlock(crossing.crosswalk, vehicle.id, {});
		}
		world_site_destroy(data.site);
		zone_region_destroy(data.inside);
		impl_transit_zones().erase(data.zone.id);
		zone_destroy(data.zone);
		impl_transit_vehicle_pool().free(vehicle);
	}

	// -- line
	std::erase(impl_transit_lines(), line);
	impl_transit_line_pool().free(line);
	impl_transit_stops_rebuild();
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
	return CalendarDuration { (data.lapTime * tiles + length - 1u) / length };
}

auto csim::transit_line_headway(TransitLine const line) -> CalendarDuration
{
	ImplTransitLineData const & data = impl_transit_line_data(line);
	return { data.lapTime / std::max(data.running, 1u) };
}

auto csim::transit_line_status(TransitLine const line) -> TransitLineStatus
{
	ImplTransitLineData const & data = impl_transit_line_data(line);
	return {
		.running = data.running,
		.wanted = data.wanted,
		.lap = { data.lapTime },
	};
}

// -----------------------------------------------------------------------------
// -- transit vehicle
// -----------------------------------------------------------------------------

auto csim::transit_vehicle_data(
	TransitVehicle const vehicle
) -> TransitVehicleData const &
{
	return impl_transit_vehicle_data(vehicle);
}

auto csim::transit_vehicle_of_zone(
	Zone const zone
) -> std::optional<TransitVehicle>
{
	auto const found = impl_transit_zones().find(zone.id);
	if (found == impl_transit_zones().end()) { return std::nullopt; }
	return found->second;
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

// returns how far ahead the next vehicle out on the line is, in tiles, or the
//   whole route when it is the first
static
auto impl_transit_vehicle_gap(
	ImplTransitLineData const & line,
	csim::TransitVehicle const vehicle
) -> u32
{
	u32 const cursor = impl_transit_vehicle_data(vehicle).cursor;
	u32 gap = static_cast<u32>(line.info.route.size());
	for (csim::TransitVehicle const other : line.vehicles) {
		csim::TransitVehicleData const & data = impl_transit_vehicle_data(other);
		if (other == vehicle || data.parked) { continue; }
		if (data.cursor < cursor) { continue; }
		gap = std::min(gap, data.cursor - cursor);
	}
	return gap;
}

// returns where the front car is once the last one is in the depot
static
auto impl_transit_route_end(csim::TransitLineCreateInfo const & info) -> u32
{
	u32 const behind = (
		static_cast<u32>(csim::skTransitCarSize) * (info.cars - 1u)
	);
	return static_cast<u32>(info.route.size()) + behind;
}

// returns how far the vehicle may go this tick, stops aside
static
auto impl_transit_vehicle_reach(
	ImplTransitLineData const & line,
	csim::TransitVehicle const vehicle,
	csim::CalendarTimestamp const timestamp
) -> u32
{
	// -- as far as all of it into the depot
	csim::TransitVehicleData const & data = impl_transit_vehicle_data(vehicle);
	u32 const length = static_cast<u32>(line.info.route.size());
	u32 reach = std::min(
		line.info.speed,
		impl_transit_route_end(line.info) - data.cursor
	);

	// -- behind the vehicle ahead
	u32 const body = (
		line.info.cars * static_cast<u32>(csim::skTransitCarSize)
		+ skImplTransitGap
	);
	u32 const gap = impl_transit_vehicle_gap(line, vehicle);
	u32 const room = gap > body ? gap - body : 0u;
	reach = std::min(reach, room);

	// -- before crosswalks that aren't clear
	u32 const lookahead = line.info.speed + skImplTransitLookahead;
	for (ImplTransitCrossing const & crossing : line.crossings) {
		u32 const past = (
			impl_transit_ahead(length, crossing.enter, data.cursor)
		);
		if (past < crossing.length) { continue; }
		u32 const ahead = (
			impl_transit_ahead(length, data.cursor, crossing.enter)
		);
		if (ahead > lookahead) { continue; }

		// only entered with room to leave it again on the other side
		bool const held = (
			ahead + crossing.length <= room
			&& csim::crosswalk_lock(crossing.crosswalk, vehicle.id, timestamp)
		);
		bool const clear = held && csim::crosswalk_clear(crossing.crosswalk);
		if (!clear) { reach = std::min(reach, ahead - 1u); }
	}
	return reach;
}

// lets go of the crosswalks the vehicle is past
static
auto impl_transit_crosswalks_release(
	ImplTransitLineData const & line,
	csim::TransitVehicle const vehicle,
	csim::CalendarTimestamp const timestamp
) -> void
{
	csim::TransitVehicleData const & data = impl_transit_vehicle_data(vehicle);
	u32 const length = static_cast<u32>(line.info.route.size());
	for (ImplTransitCrossing const & crossing : line.crossings) {
		u32 const past = (
			impl_transit_ahead(length, crossing.enter, data.cursor)
		);
		bool const over = past < crossing.length;
		bool const near = (
			length - past <= line.info.speed + skImplTransitLookahead
		);
		if (over || near) { continue; }
		csim::crosswalk_unlock(crossing.crosswalk, vehicle.id, timestamp);
	}
}

// share of an even spacing a vehicle keeps to the one ahead, out of 100, and
//   the longest it waits for that at a stop
static constexpr u32 skImplTransitSpacing = 40u;
static constexpr csim::CalendarDuration skImplTransitHoldMax { 10u };

// people waiting or riding that call for one more vehicle
static constexpr u32 skImplTransitPeoplePerVehicle = 12u;

// vehicles out by day at the least, and the hours the day starts and ends
static constexpr u32 skImplTransitDayVehicles = 2u;
static constexpr u32 skImplTransitDayStart = 6u;
static constexpr u32 skImplTransitDayEnd = 22u;

// returns true if the vehicle standing at a call should go
static
auto impl_transit_vehicle_leaves(
	ImplTransitLineData const & line,
	csim::TransitVehicle const vehicle,
	csim::TransitVehiclesMoveInfo const & moveInfo
) -> bool
{
	// -- once everyone had time to get on and off
	csim::TransitVehicleData const & data = impl_transit_vehicle_data(vehicle);
	if (moveInfo.timestamp < data.departs) { return false; }

	// -- empty after the last call
	auto const aboard = moveInfo.demand.aboard.find(vehicle.id);
	bool const anyone = (
		aboard != moveInfo.demand.aboard.end() && aboard->second.count > 0u
	);
	bool const last = data.nextCall + 1u >= line.info.calls.size();
	if (last && anyone) { return false; }

	// -- not too close to the one ahead
	u32 const even = (
		static_cast<u32>(line.info.route.size()) / std::max(line.running, 1u)
	);
	u32 const gap = impl_transit_vehicle_gap(line, vehicle);
	bool const tooClose = gap < even * skImplTransitSpacing / 100u;
	return (
		!tooClose || moveInfo.timestamp >= data.departs + skImplTransitHoldMax
	);
}

// returns true if anyone gets on or off the vehicle at the call
static
auto impl_transit_call_wanted(
	ImplTransitLineData const & line,
	csim::TransitVehicle const vehicle,
	u32 const call,
	csim::TransitDemand const & demand
) -> bool
{
	// -- off
	u32 count = 0u;
	auto const aboard = demand.aboard.find(vehicle.id);
	if (aboard != demand.aboard.end()) {
		count = aboard->second.count;
		if (aboard->second.alighting[call] > 0u) { return true; }
		if (call + 1u == line.info.calls.size() && count > 0u) { return true; }
	}

	// -- on, if there is room
	auto const waiting = (
		demand.waiting.find(impl_transit_vehicle_data(vehicle).line.id)
	);
	return (
		count < line.info.seats
		&& waiting != demand.waiting.end()
		&& waiting->second[call] > 0u
	);
}

// laps the manager goes by to tell how long the next one takes
static constexpr usize skImplTransitLapsKept = 4u;

// puts the vehicle away at the end of its lap
static
auto impl_transit_vehicle_park(
	ImplTransitLineData & line,
	csim::TransitVehicle const vehicle,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- how long it took
	csim::TransitVehicleData & data = impl_transit_vehicle_data(vehicle);
	line.laps.emplace_back((timestamp - data.leftAt).ticks);
	if (line.laps.size() > skImplTransitLapsKept) {
		line.laps.erase(line.laps.begin());
	}

	// -- into the depot, with nothing left locked
	for (ImplTransitCrossing const & crossing : line.crossings) {
		csim::crosswalk_unlock(crossing.crosswalk, vehicle.id, timestamp);
	}
	data.cursor = 0u;
	data.previousCursor = 0u;
	data.call.reset();
	data.nextCall = 0u;
	data.parked = true;
	data.parkedAt = timestamp;
	line.running -= 1u;
}

// sends the vehicle out, posting how long its lap should take
static
auto impl_transit_vehicle_send(
	ImplTransitLineData & line,
	csim::TransitVehicle const vehicle,
	csim::TransitVehiclesMoveInfo const & moveInfo
) -> void
{
	// -- out of the depot
	csim::TransitVehicleData & data = impl_transit_vehicle_data(vehicle);
	data.parked = false;
	data.leftAt = moveInfo.timestamp;
	line.sentAt = moveInfo.timestamp;
	line.running += 1u;

	// -- about as long as the last few
	if (!line.laps.empty()) {
		u64 total = 0u;
		for (u64 const lap : line.laps) { total += lap; }
		line.lapTime = std::max<u64>(total / line.laps.size(), 1u);
	}
	csim::CommsChannel const channel { line.info.lapChannel };
	if (channel.id == 0u || !csim::comms_channel_valid(channel)) { return; }
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = channel,
			.message = csim::CommsMessage {
				.content = {
					.kind = csim::CommunicationKind::TransitLap,
					.plan = {},
					.lap = { .line = data.line, .time = { line.lapTime } },
				},
				.sender = entt::null,
				.timestamp = moveInfo.timestamp,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = moveInfo.worker,
		}
	);
}

// decides how many vehicles should be out, and sends one when it is time
static
auto impl_transit_depot_manage(
	ImplTransitLineData & line,
	csim::TransitLine const handle,
	csim::TransitVehiclesMoveInfo const & moveInfo
) -> void
{
	// -- everyone waiting for the line or riding it
	u32 people = 0u;
	auto const waiting = moveInfo.demand.waiting.find(handle.id);
	if (waiting != moveInfo.demand.waiting.end()) {
		for (u32 const count : waiting->second) { people += count; }
	}
	for (csim::TransitVehicle const vehicle : line.vehicles) {
		auto const aboard = moveInfo.demand.aboard.find(vehicle.id);
		if (aboard == moveInfo.demand.aboard.end()) { continue; }
		people += aboard->second.count;
	}

	// -- vehicles for all of them
	u32 const fleet = static_cast<u32>(line.vehicles.size());
	u32 const hour = csim::calendar_date(moveInfo.timestamp).hour;
	bool const day = hour >= skImplTransitDayStart && hour < skImplTransitDayEnd;
	u32 const least = day ? skImplTransitDayVehicles : 1u;
	u32 const busy = 1u + people / skImplTransitPeoplePerVehicle;
	line.wanted = std::min(std::max(least, busy), fleet);

	// -- send whichever waited longest, spread evenly over a lap
	if (line.running >= line.wanted) { return; }
	csim::CalendarDuration const apart { line.lapTime / line.wanted };
	bool const tooSoon = (
		line.sentAt && moveInfo.timestamp < *line.sentAt + apart
	);
	if (tooSoon) { return; }
	std::optional<csim::TransitVehicle> next {};
	for (csim::TransitVehicle const vehicle : line.vehicles) {
		csim::TransitVehicleData const & data = (
			impl_transit_vehicle_data(vehicle)
		);
		if (!data.parked) { continue; }
		bool const longer = (
			!next || data.parkedAt < impl_transit_vehicle_data(*next).parkedAt
		);
		if (longer) { next = vehicle; }
	}
	if (next) { impl_transit_vehicle_send(line, *next, moveInfo); }
}

// drives the vehicle for a tick
static
auto impl_transit_vehicle_drive(
	ImplTransitLineData & line,
	csim::TransitVehicle const vehicle,
	csim::TransitVehiclesMoveInfo const & moveInfo
) -> void
{
	// -- put away the tick after it went into the depot
	csim::TransitVehicleData & data = impl_transit_vehicle_data(vehicle);
	if (data.cursor >= impl_transit_route_end(line.info)) {
		impl_transit_vehicle_park(line, vehicle, moveInfo.timestamp);
		impl_transit_zone_place(data);
		return;
	}

	// -- leave once done at a call
	data.previousCursor = data.cursor;
	if (data.call) {
		if (!impl_transit_vehicle_leaves(line, vehicle, moveInfo)) { return; }
		data.call.reset();
		data.nextCall += 1u;
	}

	// -- up to the first call anyone gets on or off at
	u32 const reach = (
		impl_transit_vehicle_reach(line, vehicle, moveInfo.timestamp)
	);
	u32 target = data.cursor + reach;
	std::vector<csim::TransitCall> const & calls = line.info.calls;
	while (data.nextCall < calls.size()) {
		u32 const stopsAt = calls[data.nextCall].routeIndex;
		if (stopsAt > target) { break; }
		bool const wanted = (
			impl_transit_call_wanted(
				line,
				vehicle,
				data.nextCall,
				moveInfo.demand
			)
		);
		if (wanted) {
			target = stopsAt;
			data.call = data.nextCall;
			data.departs = moveInfo.timestamp + line.info.dwell;
			break;
		}
		data.nextCall += 1u;
	}
	data.cursor = target;
	impl_transit_crosswalks_release(line, vehicle, moveInfo.timestamp);
	impl_transit_zone_place(data);
}

auto csim::transit_vehicles_move(
	TransitVehiclesMoveInfo const & moveInfo
) -> void
{
	for (TransitLine const line : impl_transit_lines()) {
		// -- those furthest along first, to make room for the rest
		ImplTransitLineData & data = impl_transit_line_data(line);
		std::vector<TransitVehicle> out {};
		for (TransitVehicle const vehicle : data.vehicles) {
			if (impl_transit_vehicle_data(vehicle).parked) { continue; }
			out.emplace_back(vehicle);
		}
		std::ranges::sort(
			out,
			std::greater {},
			[](TransitVehicle const vehicle) {
				return impl_transit_vehicle_data(vehicle).cursor;
			}
		);
		for (TransitVehicle const vehicle : out) {
			impl_transit_vehicle_drive(data, vehicle, moveInfo);
		}
		impl_transit_depot_manage(data, line, moveInfo);
	}
}

// -----------------------------------------------------------------------------
// -- transit trip
// -----------------------------------------------------------------------------

// walks shorter than this are never worth riding
static constexpr u64 skImplTransitWalkShort = 60u;

// share of the time walking that a trip must take at most, out of 100
static constexpr u64 skImplTransitWorthwhile = 85u;

// stops considered at either end of a trip, the closest ones
static constexpr usize skImplTransitStopsNear = 6u;

// returns how long the way takes, going by recent laps
static
auto impl_transit_way_time(ImplTransitArrival const & way) -> u64
{
	u64 time = way.walking;
	for (csim::TransitRide const & ride : way.rides) {
		std::optional<csim::CalendarDuration> const riding = (
			csim::transit_line_ride_time(
				ride.line,
				ride.boardCall,
				ride.alightCall
			)
		);
		SRAT_ASSERT(riding.has_value());
		time += riding->ticks + csim::transit_line_headway(ride.line).ticks / 2u;
	}
	return time;
}

// a stop and how many ticks it is away
struct ImplTransitNear {
	u64 walk;
	usize stop;
};

// returns the stops closest to the position on foot
static
auto impl_transit_stops_near(
	csim::ZonePosition const & position,
	u32 const speed
) -> std::vector<ImplTransitNear>
{
	std::vector<ImplTransitStop> const & stops = impl_transit_stops();
	std::vector<ImplTransitNear> near {};
	near.reserve(stops.size());
	for (usize stop = 0u; stop < stops.size(); ++stop) {
		u32 const cost = csim::path_walk_estimate(
			position,
			stops[stop].platform
		);
		near.emplace_back(
			ImplTransitNear {
				.walk = impl_transit_walk_ticks(cost, speed),
				.stop = stop,
			}
		);
	}
	usize const kept = std::min(near.size(), skImplTransitStopsNear);
	std::ranges::partial_sort(
		near,
		near.begin() + static_cast<std::ptrdiff_t>(kept),
		{},
		[](ImplTransitNear const & entry) {
			return std::pair { entry.walk, entry.stop };
		}
	);
	near.resize(kept);
	return near;
}

// returns where to get off the vehicle already riding in, and any rides after
static
auto impl_transit_riding_plan(
	csim::TransitTripPlanInfo const & planInfo,
	csim::TransitVehicleData const & vehicle,
	std::vector<ImplTransitNear> const & ends
) -> csim::TransitTrip
{
	std::vector<ImplTransitStop> const & stops = impl_transit_stops();
	csim::ZonePosition const to = impl_transit_middle(planInfo.to);
	csim::TransitTrip best {};
	u64 bestTime = UINT64_MAX;
	for (ImplTransitStop const & off : stops) {
		// -- to each stop of the line
		if (off.line != vehicle.line) { continue; }
		csim::TransitRide const ride {
			.line = vehicle.line,
			.boardCall = vehicle.nextCall,
			.alightCall = off.call,
		};
		std::optional<csim::CalendarDuration> const riding = (
			csim::transit_line_ride_time(
				vehicle.line,
				vehicle.nextCall,
				off.call
			)
		);
		bool const here = off.call == vehicle.nextCall;
		if (!riding && !here) { continue; }
		u64 const there = riding ? riding->ticks : 0u;

		// -- and on foot from there
		u64 const walk = there + impl_transit_walk_ticks(
			csim::path_walk_estimate(off.platform, to),
			planInfo.speed
		);
		if (walk < bestTime) {
			bestTime = walk;
			best = { .rides = { ride }, .time = { walk }, .spare = {} };
		}

		// -- or with further rides
		for (ImplTransitNear const & end : ends) {
			ImplTransitArrival const & way = off.ways[end.stop];
			if (way.time == UINT64_MAX) { continue; }
			u64 const total = there + impl_transit_way_time(way) + end.walk;
			if (total >= bestTime) { continue; }
			bestTime = total;
			best = { .rides = { ride }, .time = { total }, .spare = {} };
			best.rides.insert(
				best.rides.end(),
				way.rides.begin(),
				way.rides.end()
			);
		}
	}
	return best;
}

auto csim::transit_trip_plan(TransitTripPlanInfo const & planInfo) -> TransitTrip
{
	// -- on foot
	ZonePosition const to = impl_transit_middle(planInfo.to);
	u32 const speed = planInfo.speed;
	u64 const onFoot = (
		impl_transit_walk_ticks(path_walk_estimate(planInfo.from, to), speed)
	);
	TransitTrip const walking {
		.rides = {},
		.time = { onFoot },
		.spare = {},
	};
	std::vector<ImplTransitStop> const & stops = impl_transit_stops();
	if (stops.empty() || planInfo.onFoot) { return walking; }
	bool const tooShort = onFoot < skImplTransitWalkShort;
	if (!planInfo.riding && tooShort) { return walking; }

	// -- on board already
	std::vector<ImplTransitNear> const ends = (
		impl_transit_stops_near(to, speed)
	);
	if (planInfo.riding) {
		return impl_transit_riding_plan(
			planInfo,
			transit_vehicle_data(*planInfo.riding),
			ends
		);
	}

	// -- between stops close to either end
	u64 bestTime = onFoot * skImplTransitWorthwhile / 100u;
	ImplTransitArrival const * best = nullptr;
	for (
		ImplTransitNear const & start
		: impl_transit_stops_near(planInfo.from, speed)
	) {
		for (ImplTransitNear const & end : ends) {
			ImplTransitArrival const & way = stops[start.stop].ways[end.stop];
			if (way.time == UINT64_MAX) { continue; }
			u64 const total = (
				start.walk + impl_transit_way_time(way) + end.walk
			);
			if (total >= bestTime) { continue; }
			bestTime = total;
			best = &way;
		}
	}
	if (best == nullptr) { return walking; }
	return TransitTrip {
		.rides = best->rides,
		.time = { bestTime },
		.spare = { transit_line_headway(best->rides[0].line).ticks / 2u },
	};
}
