#include <sim/transit-trip.hpp>

#include <algorithm>
#include <utility>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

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

// every call of every line, and the lines they were worked out for
static
auto impl_transit_stops() -> std::vector<ImplTransitStop> &
{
	static std::vector<ImplTransitStop> sStops {};
	return sStops;
}

static
auto impl_transit_stops_version() -> u64 &
{
	static u64 sVersion = 0u;
	return sVersion;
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

// -----------------------------------------------------------------------------
// -- transit network
// -----------------------------------------------------------------------------

auto csim::transit_network_build() -> void
{
	// -- every call
	std::vector<ImplTransitStop> & stops = impl_transit_stops();
	stops.clear();
	for (csim::TransitLine const line : csim::transit_lines()) {
		csim::TransitLineCreateInfo const & info = (
			csim::transit_line_info(line)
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
	impl_transit_stops_version() = csim::transit_lines_version();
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
	SRAT_ASSERT(impl_transit_stops_version() == transit_lines_version());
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
