#include <sim/traffic.hpp>

#include <sim/crosswalk.hpp>
#include <sim/sampler.hpp>
#include <sim/transit-line.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// tiles kept clear to whatever is ahead
static constexpr u32 skImplTrafficGap = 3u;

// tiles ahead that gates are asked for at the least
static constexpr u32 skImplTrafficGateLookahead = 24u;

// something a vehicle may only pass when it lets it
enum struct ImplTrafficGateKind : u8 {
	// a crosswalk, once nobody is on it
	Crosswalk,
	// where routes cross, one vehicle at a time
	Junction,
};

struct ImplTrafficGate {
	ImplTrafficGateKind kind;
	// the crosswalk's, or the junction's
	u64 id;
};

// where a route goes through a gate
struct ImplTrafficCrossing {
	ImplTrafficGate gate;
	// points of the route from where the front car first touches it to where
	//   the last car leaves it
	u32 enter;
	u32 length;
};

// what traffic knows of a vehicle
struct ImplTrafficVehicle {
	u32 routeVersion;
	u64 junctionsVersion;
	std::vector<ImplTrafficCrossing> crossings;
};

// which vehicle is on each tile of a zone
struct ImplTrafficGrid {
	u32v2 dim;
	// zero where there is none
	std::vector<u64> owners;
};

static
auto impl_traffic_vehicles() -> std::unordered_map<u64, ImplTrafficVehicle> &
{
	static std::unordered_map<u64, ImplTrafficVehicle> sVehicles {};
	return sVehicles;
}

static
auto impl_traffic_grids() -> std::unordered_map<u64, ImplTrafficGrid> &
{
	static std::unordered_map<u64, ImplTrafficGrid> sGrids {};
	return sGrids;
}

// where routes cross, worked out for the routes there are
struct ImplTrafficJunctions {
	// what the routes were, and counts how often they changed
	u64 key;
	u64 version;
	// the junction of each tile, by zone id, zero where there is none
	std::unordered_map<u64, std::vector<u64>> tiles;
	std::unordered_map<u64, u32v2> dims;
	// the vehicle in each junction, by junction
	std::unordered_map<u64, u64> holders;
};

static
auto impl_traffic_junctions() -> ImplTrafficJunctions &
{
	static ImplTrafficJunctions sJunctions {};
	return sJunctions;
}

static
auto impl_traffic_contacts() -> std::vector<csim::TrafficContact> &
{
	static std::vector<csim::TrafficContact> sContacts {};
	return sContacts;
}

// returns how far the route goes from one point to another, going forward
static
auto impl_traffic_ahead(
	csim::VehicleData const & data,
	u32 const from,
	u32 const to
) -> u32
{
	if (!data.route.loops) { return to >= from ? to - from : UINT32_MAX; }
	u32 const length = static_cast<u32>(data.route.tiles.size());
	return (to + length - from % length) % length;
}

// works out where routes cross again, whenever any of them changed, returns
//   true if it did
static
auto impl_traffic_junctions_update() -> bool
{
	// -- check if anything changed
	ImplTrafficJunctions & junctions = impl_traffic_junctions();
	u64 key = 0u;
	for (csim::Vehicle const vehicle : csim::vehicles()) {
		key = csim::hash_u64_combine(key, vehicle.id);
		key = csim::hash_u64_combine(key, csim::vehicle_data(vehicle).routeVersion);
	}
	if (key == junctions.key && junctions.version != 0u) { return false; }
	junctions.key = key;
	junctions.version += 1u;
	junctions.tiles.clear();
	junctions.dims.clear();
	junctions.holders.clear();

	// -- every route once, by what it is like
	struct Route { u64 zone; u64 hash; csim::Vehicle vehicle; };
	std::vector<Route> routes {};
	for (csim::Vehicle const vehicle : csim::vehicles()) {
		csim::VehicleData const & data = csim::vehicle_data(vehicle);
		u64 hash = data.info.zone.id;
		for (i32v2 const tile : data.route.tiles) {
			hash = csim::hash_u64_combine(
				hash,
				static_cast<u32>(tile.x) | static_cast<u64>(tile.y) << 32u
			);
		}
		bool const known = std::ranges::any_of(
			routes,
			[hash](Route const & route) { return route.hash == hash; }
		);
		if (known || data.route.tiles.empty()) { continue; }
		routes.emplace_back(
			Route { .zone = data.info.zone.id, .hash = hash, .vehicle = vehicle }
		);
	}

	// -- tiles swept by more than one of them
	std::unordered_map<u64, std::vector<u32>> counts {};
	for (Route const & route : routes) {
		csim::VehicleData const & data = csim::vehicle_data(route.vehicle);
		u32v2 const dim = csim::zone_dim(data.info.zone);
		junctions.dims[route.zone] = dim;
		std::vector<u32> & count = counts[route.zone];
		count.resize(static_cast<usize>(dim.x) * dim.y, 0u);
		std::vector<u8> swept(count.size(), 0u);
		i32 const size = csim::skVehicleCarSize;
		for (i32v2 const min : data.route.tiles) {
			for (i32 y = min.y; y < min.y + size; ++y) {
				for (i32 x = min.x; x < min.x + size; ++x) {
					bool const inside = (
						x >= 0 && y >= 0
						&& x < static_cast<i32>(dim.x)
						&& y < static_cast<i32>(dim.y)
					);
					if (!inside) { continue; }
					swept[static_cast<usize>(y) * dim.x + static_cast<usize>(x)] = 1u;
				}
			}
		}
		for (usize index = 0u; index < swept.size(); ++index) {
			count[index] += swept[index];
		}
	}

	// -- each patch of them one junction
	u64 next = 1u;
	for (Route const & route : routes) {
		if (junctions.tiles.contains(route.zone)) { continue; }
		std::vector<u32> const & count = counts[route.zone];
		u32v2 const dim = junctions.dims[route.zone];
		std::vector<u64> & tiles = junctions.tiles[route.zone];
		tiles.assign(count.size(), 0u);
		for (usize start = 0u; start < count.size(); ++start) {
			if (count[start] < 2u || tiles[start] != 0u) { continue; }
			std::vector<usize> open { start };
			tiles[start] = next;
			while (!open.empty()) {
				usize const at = open.back();
				open.pop_back();
				i32 const ax = static_cast<i32>(at % dim.x);
				i32 const ay = static_cast<i32>(at / dim.x);
				for (i32 dy = -1; dy <= 1; ++dy) {
					for (i32 dx = -1; dx <= 1; ++dx) {
						i32 const x = ax + dx;
						i32 const y = ay + dy;
						bool const inside = (
							x >= 0 && y >= 0
							&& x < static_cast<i32>(dim.x)
							&& y < static_cast<i32>(dim.y)
						);
						if (!inside) { continue; }
						usize const index = (
							static_cast<usize>(y) * dim.x + static_cast<usize>(x)
						);
						if (count[index] < 2u || tiles[index] != 0u) { continue; }
						tiles[index] = next;
						open.emplace_back(index);
					}
				}
			}
			next += 1u;
		}
	}
	return true;
}

// returns the junctions under the front car at a point of the route
static
auto impl_traffic_junctions_at(
	csim::VehicleData const & data,
	i32v2 const min
) -> std::vector<u64>
{
	ImplTrafficJunctions const & junctions = impl_traffic_junctions();
	auto const found = junctions.tiles.find(data.info.zone.id);
	if (found == junctions.tiles.end()) { return {}; }
	u32v2 const dim = junctions.dims.at(data.info.zone.id);
	std::vector<u64> under {};
	i32 const size = csim::skVehicleCarSize;
	for (i32 y = min.y; y < min.y + size; ++y) {
		for (i32 x = min.x; x < min.x + size; ++x) {
			bool const inside = (
				x >= 0 && y >= 0
				&& x < static_cast<i32>(dim.x) && y < static_cast<i32>(dim.y)
			);
			if (!inside) { continue; }
			u64 const junction = found->second[
				static_cast<usize>(y) * dim.x + static_cast<usize>(x)
			];
			if (junction == 0u || std::ranges::contains(under, junction)) {
				continue;
			}
			under.emplace_back(junction);
		}
	}
	return under;
}

// finds where the vehicle's route passes through gates
static
auto impl_traffic_crossings_find(
	csim::Vehicle const vehicle
) -> std::vector<ImplTrafficCrossing>
{
	// -- crosswalks under the front car at each point
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	std::vector<i32v2> const & route = data.route.tiles;
	u32 const length = static_cast<u32>(route.size());
	u32 const tail = (
		static_cast<u32>(csim::skVehicleCarSize) * (data.info.cars - 1u)
	);
	std::vector<ImplTrafficCrossing> crossings {};
	auto const touches = [&](csim::Crosswalk const crosswalk, u32 const at) {
		i32bbox2 const box = csim::crosswalk_info(crosswalk).bounds;
		i32v2 const min = route[at % length];
		i32 const reach = csim::skVehicleCarSize - 1;
		return (
			min.x <= box.max.x && min.x + reach >= box.min.x
			&& min.y <= box.max.y && min.y + reach >= box.min.y
		);
	};
	for (csim::Crosswalk const crosswalk : csim::crosswalks()) {
		if (csim::crosswalk_info(crosswalk).zone.id != data.info.zone.id) {
			continue;
		}
		for (u32 at = 0u; at < length; ++at) {
			bool const enters = (
				touches(crosswalk, at) && !touches(crosswalk, at + length - 1u)
			);
			if (!enters) { continue; }
			u32 over = 1u;
			while (over < length && touches(crosswalk, at + over)) { over += 1u; }
			crossings.emplace_back(
				ImplTrafficCrossing {
					.gate = {
						.kind = ImplTrafficGateKind::Crosswalk,
						.id = crosswalk.id,
					},
					.enter = at,
					.length = over + tail,
				}
			);
		}
	}

	// -- and where it crosses other routes
	std::vector<std::vector<u64>> under(length);
	for (u32 at = 0u; at < length; ++at) {
		under[at] = impl_traffic_junctions_at(data, route[at]);
	}
	for (u32 at = 0u; at < length; ++at) {
		for (u64 const junction : under[at]) {
			bool const before = std::ranges::contains(
				under[(at + length - 1u) % length],
				junction
			);
			if (before) { continue; }
			u32 over = 1u;
			while (
				over < length
				&& std::ranges::contains(under[(at + over) % length], junction)
			) {
				over += 1u;
			}
			crossings.emplace_back(
				ImplTrafficCrossing {
					.gate = {
						.kind = ImplTrafficGateKind::Junction,
						.id = junction,
					},
					.enter = at,
					.length = over + tail,
				}
			);
		}
	}
	return crossings;
}

// asks the gate to let the vehicle in, holding on to it if it does
static
auto impl_traffic_gate_enter(
	ImplTrafficGate const gate,
	u64 const vehicle,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	switch (gate.kind) {
		case ImplTrafficGateKind::Crosswalk: {
			csim::Crosswalk const crosswalk { gate.id };
			return (
				csim::crosswalk_lock(crosswalk, vehicle, timestamp)
				&& csim::crosswalk_clear(crosswalk)
			);
		}
		case ImplTrafficGateKind::Junction: {
			auto & holders = impl_traffic_junctions().holders;
			auto const [it, free] = holders.try_emplace(gate.id, vehicle);
			return free || it->second == vehicle;
		}
	}
	return false;
}

// lets go of the gate, if the vehicle has it, a crosswalk then staying open a
//   while unless handed straight back
static
auto impl_traffic_gate_leave(
	ImplTrafficGate const gate,
	u64 const vehicle,
	csim::CalendarTimestamp const timestamp,
	bool const handBack = false
) -> void
{
	switch (gate.kind) {
		case ImplTrafficGateKind::Crosswalk:
			if (handBack) {
				csim::crosswalk_lock_return({ gate.id }, vehicle);
				return;
			}
			csim::crosswalk_unlock({ gate.id }, vehicle, timestamp);
			return;
		case ImplTrafficGateKind::Junction: {
			auto & holders = impl_traffic_junctions().holders;
			auto const it = holders.find(gate.id);
			if (it != holders.end() && it->second == vehicle) { holders.erase(it); }
			return;
		}
	}
}

// returns what traffic knows of the vehicle, up to date with its route
static
auto impl_traffic_vehicle(csim::Vehicle const vehicle) -> ImplTrafficVehicle &;

// lets go of crosswalks held for a route vehicles left, and once junctions
//   are worked out again holds on to those vehicles are in
static
auto impl_traffic_gates_sync(csim::CalendarTimestamp const timestamp) -> void
{
	// -- routes that changed
	bool const junctions = impl_traffic_junctions_update();
	for (csim::Vehicle const vehicle : csim::vehicles()) {
		auto const known = impl_traffic_vehicles().find(vehicle.id);
		if (known == impl_traffic_vehicles().end()) { continue; }
		u32 const version = csim::vehicle_data(vehicle).routeVersion;
		if (known->second.routeVersion == version) { continue; }
		for (ImplTrafficCrossing const & crossing : known->second.crossings) {
			if (crossing.gate.kind != ImplTrafficGateKind::Crosswalk) { continue; }
			impl_traffic_gate_leave(crossing.gate, vehicle.id, timestamp);
		}
	}
	if (!junctions) { return; }

	// -- junctions anyone is in
	auto & holders = impl_traffic_junctions().holders;
	for (csim::Vehicle const vehicle : csim::vehicles()) {
		csim::VehicleData const & data = csim::vehicle_data(vehicle);
		if (data.stored || data.route.tiles.empty()) { continue; }
		for (
			ImplTrafficCrossing const & crossing
			: impl_traffic_vehicle(vehicle).crossings
		) {
			if (crossing.gate.kind != ImplTrafficGateKind::Junction) { continue; }
			u32 const past = impl_traffic_ahead(data, crossing.enter, data.cursor);
			if (past < crossing.length) {
				holders.try_emplace(crossing.gate.id, vehicle.id);
			}
		}
	}
}

static
auto impl_traffic_vehicle(csim::Vehicle const vehicle) -> ImplTrafficVehicle &
{
	u32 const version = csim::vehicle_data(vehicle).routeVersion;
	u64 const junctions = impl_traffic_junctions().version;
	auto [it, added] = impl_traffic_vehicles().try_emplace(vehicle.id);
	bool const stale = (
		it->second.routeVersion != version
		|| it->second.junctionsVersion != junctions
	);
	if (added || stale) {
		it->second.routeVersion = version;
		it->second.junctionsVersion = junctions;
		it->second.crossings = impl_traffic_crossings_find(vehicle);
	}
	return it->second;
}

// -----------------------------------------------------------------------------
// -- occupancy
// -----------------------------------------------------------------------------

// marks every tile under the vehicle's cars as its own, or as nobody's
static
auto impl_traffic_body_mark(
	csim::Vehicle const vehicle,
	u64 const owner
) -> void
{
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	u32v2 const dim = csim::zone_dim(data.info.zone);
	ImplTrafficGrid & grid = impl_traffic_grids()[data.info.zone.id];
	if (grid.owners.empty()) {
		grid.dim = dim;
		grid.owners.assign(static_cast<usize>(dim.x) * dim.y, 0u);
	}
	i32 const size = csim::skVehicleCarSize;
	for (u32 car = 0u; car < data.info.cars; ++car) {
		i32v2 const min = (
			csim::vehicle_car_position(vehicle, data.cursor, car)
		);
		for (i32 y = min.y; y < min.y + size; ++y) {
			for (i32 x = min.x; x < min.x + size; ++x) {
				bool const inside = (
					x >= 0 && y >= 0
					&& x < static_cast<i32>(dim.x) && y < static_cast<i32>(dim.y)
				);
				if (!inside) { continue; }
				u64 & tile = grid.owners[
					static_cast<usize>(y) * dim.x + static_cast<usize>(x)
				];
				bool const ours = tile == vehicle.id || tile == 0u;
				if (owner == 0u && tile == vehicle.id) { tile = 0u; }
				if (owner != 0u && ours) { tile = owner; }
			}
		}
	}
}

// whatever is in the way of the front car at a point of the route
struct ImplTrafficObstacle {
	// zero for none
	u64 vehicle;
	entt::entity person;
};

static
auto impl_traffic_obstacle_at(
	csim::Vehicle const vehicle,
	u32 const cursor
) -> ImplTrafficObstacle
{
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	ImplTrafficGrid const & grid = impl_traffic_grids()[data.info.zone.id];
	i32v2 const min = csim::vehicle_car_position(vehicle, cursor, 0u);
	i32 const size = csim::skVehicleCarSize;
	for (i32 y = min.y; y < min.y + size; ++y) {
		for (i32 x = min.x; x < min.x + size; ++x) {
			bool const inside = (
				x >= 0 && y >= 0
				&& x < static_cast<i32>(grid.dim.x)
				&& y < static_cast<i32>(grid.dim.y)
			);
			if (!inside) { continue; }
			u64 const owner = grid.owners[
				static_cast<usize>(y) * grid.dim.x + static_cast<usize>(x)
			];
			if (owner != 0u && owner != vehicle.id) {
				return { .vehicle = owner, .person = entt::null };
			}
			csim::Occupant const occupant = (
				csim::zone_occupant(data.info.zone, { x, y })
			);
			if (!(occupant == csim::skOccupantSentinel)) {
				return {
					.vehicle = 0u,
					.person = entt::entity { occupant.entity },
				};
			}
		}
	}
	return { .vehicle = 0u, .person = entt::null };
}

// how far the vehicle can go before anything is in the way
struct ImplTrafficClear {
	u32 tiles;
	ImplTrafficObstacle obstacle;
};

static
auto impl_traffic_clear(
	csim::Vehicle const vehicle,
	u32 const horizon
) -> ImplTrafficClear
{
	u32 const cursor = csim::vehicle_data(vehicle).cursor;
	u32 const end = csim::vehicle_route_end(vehicle);
	for (u32 ahead = 1u; ahead <= horizon; ++ahead) {
		if (cursor + ahead > end) { break; }
		ImplTrafficObstacle const obstacle = (
			impl_traffic_obstacle_at(vehicle, cursor + ahead)
		);
		bool const blocked = (
			obstacle.vehicle != 0u || obstacle.person != entt::null
		);
		if (blocked) { return { .tiles = ahead - 1u, .obstacle = obstacle }; }
	}
	return {
		.tiles = horizon,
		.obstacle = { .vehicle = 0u, .person = entt::null },
	};
}

// -----------------------------------------------------------------------------
// -- braking
// -----------------------------------------------------------------------------

// returns how far the vehicle goes in sixteenths of a tile when moving at the
//   speed this tick and braking every tick after
static
auto impl_traffic_travel(u32 const speed, u32 const braking) -> u64
{
	u64 total = 0u;
	for (u64 now = speed; now > 0u; now -= std::min<u64>(now, braking)) {
		total += now;
	}
	return total;
}

// returns the fastest the vehicle may go this tick and still stop within the
//   distance, in sixteenths of a tile
static
auto impl_traffic_speed_within(
	u64 const distance,
	u32 const top,
	u32 const braking
) -> u32
{
	u32 speed = top;
	while (speed > 0u && impl_traffic_travel(speed, braking) > distance) {
		speed -= 1u;
	}
	return speed;
}

// -----------------------------------------------------------------------------
// -- driving
// -----------------------------------------------------------------------------

// returns the furthest the vehicle may go before a gate that won't let it in,
//   holding on to those that do, but none it would wait in or beyond
static
auto impl_traffic_gates(
	csim::Vehicle const vehicle,
	u32 const room,
	u32 const lookahead,
	// how far it sees, which is as far as it can tell there is room
	u32 const horizon,
	csim::CalendarTimestamp const timestamp
) -> u32
{
	// -- the gates ahead, asked in turn
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	struct Ahead { ImplTrafficCrossing crossing; u32 ahead; };
	std::vector<Ahead> asked {};
	u32 limit = UINT32_MAX;
	for (
		ImplTrafficCrossing const & crossing
		: impl_traffic_vehicle(vehicle).crossings
	) {
		// -- in it already, which it waits in for whoever else has it, such as
		//   when it set off from inside of it
		u32 const past = impl_traffic_ahead(data, crossing.enter, data.cursor);
		if (past < crossing.length) {
			bool const waits = (
				crossing.gate.kind == ImplTrafficGateKind::Junction
				&& !impl_traffic_gate_enter(crossing.gate, vehicle.id, timestamp)
			);
			if (waits) { limit = 0u; }
			continue;
		}
		u32 const ahead = impl_traffic_ahead(data, data.cursor, crossing.enter);
		if (ahead > lookahead || ahead == 0u) { continue; }

		// only entered with room to leave it again on the other side
		bool const enters = (
			std::min(ahead + crossing.length, horizon) <= room
			&& impl_traffic_gate_enter(crossing.gate, vehicle.id, timestamp)
		);
		asked.emplace_back(Ahead { .crossing = crossing, .ahead = ahead });
		if (!enters) { limit = std::min(limit, ahead - 1u); }
	}

	// -- let go of any it would stand in, or not reach, while it waits, so
	//   that whoever waits on it can go first
	for (bool changed = limit != UINT32_MAX; changed; ) {
		changed = false;
		for (Ahead const & gate : asked) {
			bool const waitsIn = limit < gate.ahead + gate.crossing.length;
			if (!waitsIn) { continue; }
			impl_traffic_gate_leave(
				gate.crossing.gate,
				vehicle.id,
				timestamp,
				true
			);
			if (gate.ahead - 1u < limit) {
				limit = gate.ahead - 1u;
				changed = true;
			}
		}
	}
	return limit;
}

// lets go of the gates the vehicle is past
static
auto impl_traffic_gates_release(
	csim::Vehicle const vehicle,
	u32 const lookahead,
	csim::CalendarTimestamp const timestamp
) -> void
{
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	for (
		ImplTrafficCrossing const & crossing
		: impl_traffic_vehicle(vehicle).crossings
	) {
		u32 const past = impl_traffic_ahead(data, crossing.enter, data.cursor);
		bool const over = past < crossing.length;
		u32 const ahead = impl_traffic_ahead(data, data.cursor, crossing.enter);
		bool const near = ahead <= lookahead;
		if ((over || near) && !data.stored) { continue; }
		impl_traffic_gate_leave(crossing.gate, vehicle.id, timestamp);
	}
}

// returns how many tiles ahead the vehicle looks
static
auto impl_traffic_horizon(csim::VehicleData const & data) -> u32
{
	// far enough to stop in time, and to see past any gate it comes to
	u64 const stopping = (
		impl_traffic_travel(data.info.topSpeed, data.info.braking)
		/ csim::skVehicleSpeedUnit
	);
	u32 const body = data.info.cars * static_cast<u32>(csim::skVehicleCarSize);
	u32 const braking = static_cast<u32>(stopping) + skImplTrafficGap + 2u;
	return std::max(braking, skImplTrafficGateLookahead) + body * 2u;
}

// moves the vehicle for a tick, the ones it is stuck behind first
static
auto impl_traffic_vehicle_drive(
	csim::Vehicle const vehicle,
	std::unordered_map<u64, u8> & state,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- once, and the one ahead first
	u8 & mark = state[vehicle.id];
	if (mark != 0u) { return; }
	mark = 1u;
	csim::VehicleData const & data = csim::vehicle_data(vehicle);
	u32 const horizon = impl_traffic_horizon(data);
	ImplTrafficClear clear = impl_traffic_clear(vehicle, horizon);
	u64 const ahead = clear.obstacle.vehicle;
	bool const waits = (
		ahead != 0u && state.contains(ahead) && state[ahead] == 0u
	);
	if (waits) {
		impl_traffic_vehicle_drive({ ahead }, state, timestamp);
		clear = impl_traffic_clear(vehicle, horizon);
	}

	// -- as far as it should go
	u32 const end = csim::vehicle_route_end(vehicle);
	u32 const room = (
		clear.obstacle.vehicle != 0u
		? clear.tiles - std::min(clear.tiles, skImplTrafficGap)
		: clear.tiles
	);
	u32 limit = std::min(room, end - std::min(end, data.cursor));
	std::optional<u32> const stopAt = data.order.stopAt;
	if (stopAt && *stopAt >= data.cursor) {
		limit = std::min(limit, *stopAt - data.cursor);
	}
	u32 const lookahead = std::max(
		static_cast<u32>(
			impl_traffic_travel(data.info.topSpeed, data.info.braking)
			/ csim::skVehicleSpeedUnit
		),
		skImplTrafficGateLookahead
	);
	limit = std::min(
		limit,
		impl_traffic_gates(vehicle, room, lookahead, horizon, timestamp)
	);

	// -- a tick spent turning where the route turns, slowing down for it
	bool turns = false;
	if (data.info.turnsInPlace) {
		turns = (
			csim::vehicle_route_turns_at(vehicle, data.cursor)
			&& data.turnedAt != data.cursor
		);
		if (turns) { limit = 0u; }
		u32 const last = data.cursor + limit;
		for (u32 at = data.cursor + 1u; !turns && at <= last; ++at) {
			if (!csim::vehicle_route_turns_at(vehicle, at)) { continue; }
			limit = at - data.cursor;
			break;
		}
	}

	// -- as fast as it may, and can still stop in time
	u32 const braking = data.info.braking;
	u64 const distance = (
		static_cast<u64>(limit) * csim::skVehicleSpeedUnit
		- std::min<u64>(data.progress, limit * csim::skVehicleSpeedUnit)
	);
	u32 const wanted = std::min(
		{ data.order.speed, data.info.topSpeed, data.speed + data.info.acceleration }
	);
	u32 const safe = impl_traffic_speed_within(distance, wanted, braking);
	u32 const hardest = data.speed - std::min(data.speed, braking);
	bool const working = data.condition == csim::VehicleCondition::Working;
	u32 const speed = working && !turns ? std::max(safe, hardest) : 0u;

	// -- unless something is in the way after all
	u32 const units = data.progress + speed;
	u32 tiles = units / csim::skVehicleSpeedUnit;
	u32 progress = units % csim::skVehicleSpeedUnit;
	u32 moved = speed;
	bool const blocked = (
		clear.obstacle.vehicle != 0u || clear.obstacle.person != entt::null
	);
	if (blocked && tiles > clear.tiles) {
		impl_traffic_contacts().emplace_back(
			csim::TrafficContact {
				.vehicle = vehicle,
				.other = { clear.obstacle.vehicle },
				.person = clear.obstacle.person,
				.position = {
					.zone = data.info.zone,
					.position = csim::vehicle_car_position(
						vehicle,
						data.cursor + clear.tiles + 1u,
						0u
					),
				},
				.speed = speed,
				.timestamp = timestamp,
			}
		);
		tiles = clear.tiles;
		progress = 0u;
		moved = 0u;
	}
	if (tiles == 0u && speed == 0u) { progress = 0u; }

	// -- there, standing still once where it should stop
	u32 const cursor = std::min(data.cursor + tiles, end);
	if (stopAt && cursor == *stopAt) {
		moved = 0u;
		progress = 0u;
	}
	impl_traffic_body_mark(vehicle, 0u);
	csim::vehicle_move(vehicle, cursor, moved, progress);
	if (turns) { csim::vehicle_turn(vehicle, true); }
	impl_traffic_body_mark(vehicle, vehicle.id);
	impl_traffic_gates_release(vehicle, lookahead, timestamp);
}

// -----------------------------------------------------------------------------
// -- traffic
// -----------------------------------------------------------------------------

auto csim::traffic_drive(TrafficDriveInfo const & driveInfo) -> void
{
	// -- where routes cross, and everything on the road is
	impl_traffic_gates_sync(driveInfo.timestamp);
	for (auto & [zone, grid] : impl_traffic_grids()) {
		std::ranges::fill(grid.owners, 0u);
	}
	std::vector<Vehicle> moving {};
	for (Vehicle const vehicle : vehicles()) {
		VehicleData const & data = vehicle_data(vehicle);
		if (data.route.tiles.empty()) { continue; }
		if (data.stored) {
			impl_traffic_gates_release(vehicle, 0u, driveInfo.timestamp);
			continue;
		}
		impl_traffic_body_mark(vehicle, vehicle.id);
		moving.emplace_back(vehicle);
	}

	// -- and where it goes, in id order unless stuck behind another
	std::unordered_map<u64, u8> state {};
	for (Vehicle const vehicle : moving) { state[vehicle.id] = 0u; }
	for (Vehicle const vehicle : moving) {
		impl_traffic_vehicle_drive(vehicle, state, driveInfo.timestamp);
	}
}

auto csim::traffic_clear_ahead(Vehicle const vehicle) -> u32
{
	VehicleData const & data = vehicle_data(vehicle);
	return impl_traffic_clear(vehicle, impl_traffic_horizon(data)).tiles;
}

auto csim::traffic_stopping_distance(Vehicle const vehicle) -> u32
{
	VehicleData const & data = vehicle_data(vehicle);
	u32 const braking = data.info.braking;
	u32 const slower = data.speed - std::min(data.speed, braking);
	u64 const units = data.progress + impl_traffic_travel(slower, braking);
	return static_cast<u32>(
		(units + skVehicleSpeedUnit - 1u) / skVehicleSpeedUnit
	);
}

auto csim::traffic_contacts() -> srat::slice<TrafficContact const>
{
	std::vector<TrafficContact> const & contacts = impl_traffic_contacts();
	if (contacts.empty()) { return {}; }
	return { contacts.data(), contacts.size() };
}

auto csim::traffic_clear() -> void
{
	for (auto const & [id, known] : impl_traffic_vehicles()) {
		for (ImplTrafficCrossing const & crossing : known.crossings) {
			impl_traffic_gate_leave(crossing.gate, id, {});
		}
	}
	impl_traffic_vehicles().clear();
	impl_traffic_junctions() = {};
	impl_traffic_grids().clear();
	impl_traffic_contacts().clear();
}

auto csim::traffic_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	// crosswalks are told apart from the people on them by occupants, and
	//   vehicles of lines are vehicles
	srat::array<ScheduleSection, 4> const sections {{
		schedule_section_read<Tile>(),
		schedule_section_write<Vehicle>(),
		schedule_section_write<TransitVehicle>(),
		schedule_section_write<Occupant>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "traffic-drive",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				traffic_drive(TrafficDriveInfo { .timestamp = context.timestamp });
			},
		}
	);
}
