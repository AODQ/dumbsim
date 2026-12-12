#include <sim/transit-dispatch.hpp>

#include <sim/comms.hpp>
#include <sim/traffic.hpp>
#include <sim/vehicle.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// a line, as seen by whoever runs it
struct ImplTransitRun {
	csim::TransitLine line;
	csim::TransitLineCreateInfo const & info;
	csim::TransitLineService & service;
};

static
auto impl_transit_run(csim::TransitLine const line) -> ImplTransitRun
{
	return ImplTransitRun {
		.line = line,
		.info = csim::transit_line_info(line),
		.service = csim::transit_line_service(line),
	};
}

static
auto impl_transit_vehicle(
	csim::TransitVehicle const vehicle
) -> csim::TransitVehicleData &
{
	return csim::transit_vehicle_data_mut(vehicle);
}

static
auto impl_transit_cursor(csim::TransitVehicle const vehicle) -> u32
{
	return csim::vehicle_data(impl_transit_vehicle(vehicle).vehicle).cursor;
}

// returns how far ahead the next vehicle out on the line is, in tiles, or the
//   whole route when it is the first
static
auto impl_transit_vehicle_gap(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle
) -> u32
{
	u32 const cursor = impl_transit_cursor(vehicle);
	u32 gap = static_cast<u32>(line.info.route.size());
	for (
		csim::TransitVehicle const other
		: csim::transit_line_vehicles(line.line)
	) {
		if (other == vehicle || impl_transit_vehicle(other).parked) { continue; }
		u32 const at = impl_transit_cursor(other);
		if (at < cursor) { continue; }
		gap = std::min(gap, at - cursor);
	}
	return gap;
}

// -----------------------------------------------------------------------------
// -- calls
// -----------------------------------------------------------------------------

// share of an even spacing a vehicle keeps to the one ahead, out of 100, and
//   the longest it waits for that at a stop
static constexpr u32 skImplTransitSpacing = 40u;
static constexpr csim::CalendarDuration skImplTransitHoldMax { 10u };

// returns true if the vehicle standing at a call should go
static
auto impl_transit_vehicle_leaves(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle,
	csim::TransitLinesRunInfo const & runInfo
) -> bool
{
	// -- once everyone had time to get on and off
	csim::TransitVehicleData const & data = impl_transit_vehicle(vehicle);
	if (runInfo.timestamp < data.departs) { return false; }

	// -- empty after the last call
	auto const aboard = runInfo.demand.aboard.find(vehicle.id);
	bool const anyone = (
		aboard != runInfo.demand.aboard.end() && aboard->second.count > 0u
	);
	bool const last = data.nextCall + 1u >= line.info.calls.size();
	if (last && anyone) { return false; }

	// -- not too close to the one ahead
	u32 const even = (
		static_cast<u32>(line.info.route.size())
		/ std::max(line.service.running, 1u)
	);
	u32 const gap = impl_transit_vehicle_gap(line, vehicle);
	bool const tooClose = gap < even * skImplTransitSpacing / 100u;
	return (
		!tooClose || runInfo.timestamp >= data.departs + skImplTransitHoldMax
	);
}

// returns true if anyone gets on or off the vehicle at the call
static
auto impl_transit_call_wanted(
	ImplTransitRun const & line,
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
	auto const waiting = demand.waiting.find(line.line.id);
	return (
		count < line.info.seats
		&& waiting != demand.waiting.end()
		&& waiting->second[call] > 0u
	);
}

// tells the vehicle where to stop next, and how fast to go until then
static
auto impl_transit_vehicle_order(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle,
	csim::TransitLinesRunInfo const & runInfo
) -> void
{
	// -- calls already passed
	csim::TransitVehicleData & data = impl_transit_vehicle(vehicle);
	csim::VehicleData const & moving = csim::vehicle_data(data.vehicle);
	std::vector<csim::TransitCall> const & calls = line.info.calls;
	while (data.nextCall < calls.size()) {
		bool const passed = calls[data.nextCall].routeIndex < moving.cursor;
		if (!passed) { break; }
		data.nextCall += 1u;
	}

	// -- the first call anyone gets on or off at that it can still stop for
	u32 const stopping = csim::traffic_stopping_distance(data.vehicle);
	std::optional<u32> stopAt {};
	for (u32 call = data.nextCall; call < calls.size(); ++call) {
		u32 const at = calls[call].routeIndex;
		if (at - moving.cursor < stopping) { continue; }
		bool const wanted = (
			impl_transit_call_wanted(line, vehicle, call, runInfo.demand)
		);
		if (!wanted) { continue; }
		stopAt = at;
		break;
	}
	csim::vehicle_order_set(
		data.vehicle,
		csim::VehicleOrder {
			.speed = moving.info.topSpeed,
			.stopAt = stopAt,
		}
	);
}

// -----------------------------------------------------------------------------
// -- depot
// -----------------------------------------------------------------------------

// people waiting or riding that call for one more vehicle
static constexpr u32 skImplTransitPeoplePerVehicle = 12u;

// vehicles out by day at the least, and the hours the day starts and ends
static constexpr u32 skImplTransitDayVehicles = 2u;
static constexpr u32 skImplTransitDayStart = 6u;
static constexpr u32 skImplTransitDayEnd = 22u;

// tiles past a vehicle's length the depot entrance is kept clear for
static constexpr u32 skImplTransitDepotClear = 4u;

// laps the manager goes by to tell how long the next one takes
static constexpr usize skImplTransitLapsKept = 4u;

// puts the vehicle away at the end of its lap
static
auto impl_transit_vehicle_park(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- how long it took
	csim::TransitVehicleData & data = impl_transit_vehicle(vehicle);
	std::vector<u64> & laps = line.service.laps;
	laps.emplace_back((timestamp - data.leftAt).ticks);
	if (laps.size() > skImplTransitLapsKept) { laps.erase(laps.begin()); }

	// -- into the depot
	csim::vehicle_order_set(data.vehicle, {});
	csim::vehicle_route_set(
		data.vehicle,
		csim::vehicle_data(data.vehicle).route,
		0u
	);
	csim::vehicle_store(data.vehicle, true);
	data.call.reset();
	data.nextCall = 0u;
	data.parked = true;
	data.parkedAt = timestamp;
	line.service.running -= 1u;
}

// sends the vehicle out, posting how long its lap should take
static
auto impl_transit_vehicle_send(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle,
	csim::TransitLinesRunInfo const & runInfo
) -> void
{
	// -- out of the depot
	csim::TransitVehicleData & data = impl_transit_vehicle(vehicle);
	csim::TransitLineService & service = line.service;
	csim::vehicle_store(data.vehicle, false);
	data.parked = false;
	impl_transit_vehicle_order(line, vehicle, runInfo);
	data.leftAt = runInfo.timestamp;
	service.sentAt = runInfo.timestamp;
	service.running += 1u;

	// -- about as long as the last few
	if (!service.laps.empty()) {
		u64 total = 0u;
		for (u64 const lap : service.laps) { total += lap; }
		service.lapTime = std::max<u64>(total / service.laps.size(), 1u);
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
					.lap = { .line = data.line, .time = { service.lapTime } },
				},
				.sender = entt::null,
				.timestamp = runInfo.timestamp,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = runInfo.worker,
		}
	);
}

// decides how many vehicles should be out, and sends one when it is time
static
auto impl_transit_depot_manage(
	ImplTransitRun const & line,
	csim::TransitLinesRunInfo const & runInfo
) -> void
{
	// -- everyone waiting for the line or riding it
	u32 people = 0u;
	auto const waiting = runInfo.demand.waiting.find(line.line.id);
	if (waiting != runInfo.demand.waiting.end()) {
		for (u32 const count : waiting->second) { people += count; }
	}
	srat::slice<csim::TransitVehicle const> const fleet = (
		csim::transit_line_vehicles(line.line)
	);
	for (csim::TransitVehicle const vehicle : fleet) {
		auto const aboard = runInfo.demand.aboard.find(vehicle.id);
		if (aboard == runInfo.demand.aboard.end()) { continue; }
		people += aboard->second.count;
	}

	// -- vehicles for all of them
	csim::TransitLineService & service = line.service;
	u32 const hour = csim::calendar_date(runInfo.timestamp).hour;
	bool const day = hour >= skImplTransitDayStart && hour < skImplTransitDayEnd;
	u32 const least = day ? skImplTransitDayVehicles : 1u;
	u32 const busy = 1u + people / skImplTransitPeoplePerVehicle;
	service.wanted = std::min(
		std::max(least, busy),
		static_cast<u32>(fleet.size())
	);

	// -- send whichever waited longest, spread evenly over a lap
	if (service.running >= service.wanted) { return; }
	csim::CalendarDuration const apart { service.lapTime / service.wanted };
	bool const tooSoon = (
		service.sentAt && runInfo.timestamp < *service.sentAt + apart
	);
	if (tooSoon) { return; }

	// -- and nobody in the way, or coming back too fast to stop for it
	u32 const length = static_cast<u32>(line.info.route.size());
	u32 const size = static_cast<u32>(csim::skTransitCarSize);
	u32 const body = line.info.cars * size + skImplTransitDepotClear;
	for (csim::TransitVehicle const vehicle : fleet) {
		csim::TransitVehicleData const & data = impl_transit_vehicle(vehicle);
		if (data.parked) { continue; }
		u32 const cursor = csim::vehicle_data(data.vehicle).cursor;
		u32 const reach = (
			cursor + csim::traffic_stopping_distance(data.vehicle) + size
		);
		bool const leaving = cursor < body;
		bool const there = cursor + body >= length;
		bool const moving = csim::vehicle_data(data.vehicle).speed > 0u;
		bool const coming = moving && reach + body >= length;
		if (leaving || there || coming) { return; }
	}
	// -- with someone to drive it, on a line that needs drivers
	bool const driven = line.service.depot.has_value();
	std::optional<csim::TransitVehicle> next {};
	for (csim::TransitVehicle const vehicle : fleet) {
		csim::TransitVehicleData const & data = impl_transit_vehicle(vehicle);
		if (!data.parked) { continue; }
		if (driven && data.driver == entt::null) { continue; }
		bool const longer = (
			!next || data.parkedAt < impl_transit_vehicle(*next).parkedAt
		);
		if (longer) { next = vehicle; }
	}
	if (next) { impl_transit_vehicle_send(line, *next, runInfo); }
}

// runs the vehicle for a tick, once traffic moved it the tick before
static
auto impl_transit_vehicle_run(
	ImplTransitRun const & line,
	csim::TransitVehicle const vehicle,
	csim::TransitLinesRunInfo const & runInfo
) -> void
{
	// -- put away the tick after it went into the depot
	csim::TransitVehicleData & data = impl_transit_vehicle(vehicle);
	csim::VehicleData const & moving = csim::vehicle_data(data.vehicle);
	if (moving.cursor >= csim::vehicle_route_end(data.vehicle)) {
		impl_transit_vehicle_park(line, vehicle, runInfo.timestamp);
		return;
	}

	// -- pulled in at a call
	std::vector<csim::TransitCall> const & calls = line.info.calls;
	bool const arrived = (
		!data.call
		&& moving.order.stopAt == moving.cursor
		&& moving.speed == 0u
		&& data.nextCall < calls.size()
	);
	if (arrived) {
		while (calls[data.nextCall].routeIndex < moving.cursor) {
			data.nextCall += 1u;
		}
		// it pulled in the tick before, with its doors shut
		data.call = data.nextCall;
		data.departs = (
			runInfo.timestamp
			+ line.info.dwell
			- csim::CalendarDuration { 1u }
		);
		csim::vehicle_order_set(
			data.vehicle,
			csim::VehicleOrder { .speed = 0u, .stopAt = moving.cursor }
		);
		return;
	}

	// -- and leaves once done there
	if (data.call) {
		if (!impl_transit_vehicle_leaves(line, vehicle, runInfo)) { return; }
		data.call.reset();
		data.nextCall += 1u;
	}
	impl_transit_vehicle_order(line, vehicle, runInfo);
}

// -----------------------------------------------------------------------------
// -- transit dispatch
// -----------------------------------------------------------------------------

auto csim::transit_lines_run(TransitLinesRunInfo const & runInfo) -> void
{
	for (TransitLine const handle : transit_lines()) {
		ImplTransitRun const line = impl_transit_run(handle);
		for (TransitVehicle const vehicle : transit_line_vehicles(handle)) {
			if (impl_transit_vehicle(vehicle).parked) { continue; }
			impl_transit_vehicle_run(line, vehicle, runInfo);
		}
		impl_transit_depot_manage(line, runInfo);
	}
}

auto csim::transit_vehicle_doors_open(TransitVehicle const vehicle) -> bool
{
	TransitVehicleData const & data = transit_vehicle_data(vehicle);
	VehicleData const & moving = vehicle_data(data.vehicle);
	return data.call && moving.cursor == moving.previousCursor;
}
