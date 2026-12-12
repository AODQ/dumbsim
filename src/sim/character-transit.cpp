#include <sim/character-transit.hpp>

#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/conversation-space.hpp>
#include <sim/sampler.hpp>
#include <sim/traffic.hpp>

#include <algorithm>
#include <atomic>
#include <memory>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how long people walk everywhere after giving up on waiting
static constexpr csim::CalendarDuration skImplTransitWalkTime = (
	csim::calendar_hours(2u)
);

// chance of walking all the way for no good reason
static constexpr f32 skImplTransitWalkChance = 0.05f;

// times counted across every worker
struct ImplTransitStats {
	std::atomic<u64> boarded;
	std::atomic<u64> gaveUp;
	std::atomic<u64> leftBehind;
};

static
auto impl_transit_stats() -> ImplTransitStats &
{
	static ImplTransitStats sStats {};
	return sStats;
}

static
auto impl_transit_platform(
	csim::TransitLine const line,
	u32 const call
) -> csim::ZoneRegion
{
	return csim::transit_line_info(line).calls[call].platform;
}

// tiles off a platform people still wait at, so that crowds spill over
static constexpr i32 skImplTransitPlatformSpill = 2;

// returns true if the position is on the platform, or right beside it
static
auto impl_transit_near(
	csim::ZoneRegion const platform,
	csim::ZonePosition const & position
) -> bool
{
	csim::Zone const zone = csim::zone_region_zone(platform);
	if (zone.id != position.zone.id) { return false; }
	i32bbox2 const bounds = csim::zone_region_bounds(platform);
	i32 const spill = skImplTransitPlatformSpill;
	i32v2 const at = position.position;
	return (
		at.x >= bounds.min.x - spill && at.x <= bounds.max.x + spill
		&& at.y >= bounds.min.y - spill && at.y <= bounds.max.y + spill
	);
}

// returns true if the character drives the vehicle
static
auto impl_transit_driving(
	entt::entity const character,
	csim::TransitVehicle const vehicle
) -> bool
{
	return csim::transit_vehicle_data(vehicle).driver == character;
}

static
auto impl_transit_talking(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	return conversation && conversation->conversation.id != 0u;
}

// -----------------------------------------------------------------------------
// -- character transit
// -----------------------------------------------------------------------------

auto csim::character_transit_walks(
	entt::entity const character,
	ZoneRegion const region,
	CalendarTimestamp const timestamp
) -> bool
{
	// told apart by where it is, as ids differ from run to run
	i32v2 const at = zone_region_bounds(region).min;
	u64 const place = (
		static_cast<u64>(static_cast<u32>(at.y)) << 16u
		| static_cast<u64>(static_cast<u32>(at.x))
	);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = place,
			.time = calendar_day_index(timestamp),
			.entity = entt::to_integral(character),
			.tag = hash_tag("transit-walks"),
		}
	);
	return stream.nextChance(skImplTransitWalkChance);
}

auto csim::character_transit_direct(
	entt::registry & registry,
	entt::entity const character,
	ZoneRegion const region,
	CalendarTimestamp const timestamp
) -> std::optional<ZoneRegion>
{
	// -- in a vehicle on no line, which lets it out where it stops
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	bool const carried = (
		vehicle_of_zone(position.zone)
		&& !transit_vehicle_of_zone(position.zone)
	);
	if (carried) { return std::nullopt; }
	auto * const transit = (
		registry.try_get<CharacterComponentTransit>(character)
	);
	if (!transit || transit_lines().empty()) { return region; }
	u32 const speed = (
		registry.get<CharacterComponentMovement>(character).speed
	);
	std::optional<TransitVehicle> const vehicle = (
		transit_vehicle_of_zone(position.zone)
	);

	// -- riding, find where to get off if headed somewhere new
	if (vehicle) {
		if (impl_transit_driving(character, *vehicle)) { return std::nullopt; }
		if (transit->goal == region && !transit->rides.empty()) {
			return std::nullopt;
		}
		transit->goal = region;
		transit->rides = transit_trip_plan(
			TransitTripPlanInfo {
				.from = position,
				.to = region,
				.speed = speed,
				.riding = vehicle,
			}
		).rides;
		return std::nullopt;
	}

	// -- there
	if (zone_region_contains(region, position)) {
		transit->goal = {};
		transit->rides.clear();
		transit->waitingSince.reset();
		return region;
	}

	// -- headed somewhere new
	if (transit->goal != region) {
		transit->goal = region;
		transit->rides.clear();
		transit->waitingSince.reset();
		bool const walks = (
			timestamp < transit->walksUntil
			|| character_transit_walks(character, region, timestamp)
		);
		if (!walks) {
			transit->rides = transit_trip_plan(
				TransitTripPlanInfo {
					.from = position,
					.to = region,
					.speed = speed,
					.riding = std::nullopt,
				}
			).rides;
		}
	}
	if (transit->rides.empty()) { return region; }

	// -- to the stop
	TransitRide const & ride = transit->rides.front();
	ZoneRegion const platform = (
		impl_transit_platform(ride.line, ride.boardCall)
	);
	bool const there = (
		impl_transit_near(platform, position)
		|| (transit->waitingSince && impl_transit_talking(registry, character))
	);
	if (!there) {
		transit->waitingSince.reset();
		return platform;
	}

	// -- wait, for one and a half times as long as it should take
	if (!transit->waitingSince) {
		u64 const headway = transit_line_headway(ride.line).ticks;
		transit->waitingSince = timestamp;
		transit->waitsUntil = (
			timestamp + CalendarDuration { headway + headway / 2u }
		);
	}
	if (timestamp < transit->waitsUntil) { return std::nullopt; }

	// -- or give up and walk
	transit->rides.clear();
	transit->waitingSince.reset();
	transit->walksUntil = timestamp + skImplTransitWalkTime;
	impl_transit_stats().gaveUp += 1u;
	return region;
}

auto csim::character_transit_target(
	entt::registry const & registry,
	entt::entity const character,
	ZoneRegion const region
) -> ZoneRegion
{
	auto const * const transit = (
		registry.try_get<CharacterComponentTransit>(character)
	);
	bool const rides = (
		transit && transit->goal == region && !transit->rides.empty()
	);
	if (!rides) { return region; }
	TransitRide const & ride = transit->rides.front();
	return impl_transit_platform(ride.line, ride.boardCall);
}

auto csim::character_transit_idle(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	std::optional<TransitVehicle> const vehicle = (
		transit_vehicle_of_zone(position.zone)
	);
	if (vehicle) { return !impl_transit_driving(character, *vehicle); }
	auto const * const transit = (
		registry.try_get<CharacterComponentTransit>(character)
	);
	return transit && transit->waitingSince;
}

auto csim::characters_transit_stats() -> CharactersTransitStats
{
	ImplTransitStats const & stats = impl_transit_stats();
	return {
		.boarded = stats.boarded,
		.gaveUp = stats.gaveUp,
		.leftBehind = stats.leftBehind,
	};
}

auto csim::characters_transit_stats_clear() -> void
{
	ImplTransitStats & stats = impl_transit_stats();
	stats.boarded = 0u;
	stats.gaveUp = 0u;
	stats.leftBehind = 0u;
}

// -----------------------------------------------------------------------------
// -- getting on and off
// -----------------------------------------------------------------------------

// moves the character through the doors, ending any conversation
static
auto impl_transit_pass_doors(
	entt::registry & registry,
	entt::entity const character,
	csim::ZonePosition const & to
) -> void
{
	if (impl_transit_talking(registry, character)) {
		csim::character_conversation_exit(registry, character);
	}
	csim::character_place(registry, character, to);
	registry.get<csim::CharacterComponentTransit>(character)
		.waitingSince.reset();
}

// lets off everyone who wants to leave at the call, or everyone at the last
static
auto impl_transit_let_off(
	entt::registry & registry,
	std::vector<entt::entity> const & riders,
	csim::TransitVehicle const vehicle,
	csim::SampleStream & stream
) -> void
{
	csim::TransitVehicleData const & data = csim::transit_vehicle_data(vehicle);
	csim::ZoneRegion const platform = (
		impl_transit_platform(data.line, *data.call)
	);
	for (entt::entity const character : riders) {
		auto & transit = (
			registry.get<csim::CharacterComponentTransit>(character)
		);
		bool const wants = (
			!transit.rides.empty()
			&& transit.rides.front().alightCall == *data.call
		);
		bool const last = (
			*data.call + 1u == csim::transit_line_info(data.line).calls.size()
		);
		if (!wants && !last) { continue; }

		// -- onto the platform, or close by if it is full
		std::optional<csim::ZonePosition> tile = (
			csim::zone_region_free_tile_pick(platform, stream)
		);
		if (!tile) {
			i32bbox2 const bounds = csim::zone_region_bounds(platform);
			tile = csim::conversation_space_nearest_unreserved(
				csim::ZonePosition {
					.zone = csim::zone_region_zone(platform),
					.position = bounds.min,
				}
			);
		}
		if (!tile) { continue; }
		impl_transit_pass_doors(registry, character, *tile);
		if (wants) {
			transit.rides.erase(transit.rides.begin());
			continue;
		}

		// -- missed its stop, so has to think again
		transit.rides.clear();
		transit.goal = {};
	}
}

// lets on as many of those waiting for the line at the call as fit
static
auto impl_transit_let_on(
	entt::registry & registry,
	std::vector<entt::entity> & waiting,
	u32 const riderCount,
	csim::TransitVehicle const vehicle,
	csim::SampleStream & stream
) -> void
{
	// -- those waiting here, longest first
	csim::TransitVehicleData const & data = csim::transit_vehicle_data(vehicle);
	csim::ZoneRegion const inside = (
		csim::vehicle_data(data.vehicle).insideRegion
	);
	std::vector<entt::entity> boarding {};
	for (entt::entity const character : waiting) {
		csim::TransitRide const & ride = (
			registry.get<csim::CharacterComponentTransit>(character)
			.rides.front()
		);
		bool const here = (
			ride.line == data.line && ride.boardCall == *data.call
		);
		if (here) { boarding.emplace_back(character); }
	}
	std::ranges::sort(
		boarding,
		{},
		[&](entt::entity const character) {
			auto const & transit = (
				registry.get<csim::CharacterComponentTransit>(character)
			);
			return std::pair {
				transit.waitingSince->tick,
				entt::to_integral(character),
			};
		}
	);

	// -- while there is room
	u32 const seats = csim::transit_line_info(data.line).seats;
	u32 room = seats - std::min(riderCount, seats);
	for (entt::entity const character : boarding) {
		std::optional<csim::ZonePosition> const tile = (
			room > 0u
			? csim::zone_region_free_tile_pick(inside, stream)
			: std::nullopt
		);
		if (!tile) {
			impl_transit_stats().leftBehind += 1u;
			continue;
		}
		impl_transit_pass_doors(registry, character, *tile);
		std::erase(waiting, character);
		impl_transit_stats().boarded += 1u;
		room -= 1u;
	}
}

// everyone waiting for a vehicle, in id order, and riding one, by vehicle
struct ImplTransitPeople {
	std::vector<entt::entity> waiting;
	std::unordered_map<u64, std::vector<entt::entity>> riders;
};

static
auto impl_transit_people(entt::registry const & registry) -> ImplTransitPeople
{
	ImplTransitPeople people {};
	for (
		entt::entity const character
		: registry.view<csim::CharacterComponentTransit>()
	) {
		auto const & transit = (
			registry.get<csim::CharacterComponentTransit>(character)
		);
		if (transit.waitingSince && !transit.rides.empty()) {
			people.waiting.emplace_back(character);
		}
		std::optional<csim::TransitVehicle> const vehicle = (
			csim::transit_vehicle_of_zone(
				registry.get<csim::CharacterComponentPosition>(character)
					.value.zone
			)
		);
		if (vehicle && !impl_transit_driving(character, *vehicle)) {
			people.riders[vehicle->id].emplace_back(character);
		}
	}
	auto const byId = [](entt::entity const character) {
		return entt::to_integral(character);
	};
	std::ranges::sort(people.waiting, {}, byId);
	for (auto & [vehicle, inside] : people.riders) {
		std::ranges::sort(inside, {}, byId);
	}
	return people;
}

// -----------------------------------------------------------------------------
// -- drivers
// -----------------------------------------------------------------------------

// returns true if the character is due at work where it works now
static
auto impl_transit_driver_on_shift(
	entt::registry const & registry,
	entt::entity const character,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	auto const * const job = (
		registry.try_get<csim::CharacterComponentJob>(character)
	);
	if (!agenda || !job) { return false; }
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda->agendaAtTimestamp(timestamp)
	);
	return (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Work
		&& entry->region == job->desks
	);
}

// lets drivers whose shift is over out of vehicles put away, and drivers come
//   to work on the first platform into vehicles without one
static
auto impl_transit_drivers_change(
	entt::registry & registry,
	csim::TransitLine const line,
	csim::CalendarTimestamp const timestamp,
	u64 const worldSeed
) -> void
{
	std::optional<csim::Workplace> const depot = (
		csim::transit_line_service(line).depot
	);
	if (!depot) { return; }
	csim::ZoneRegion const platform = impl_transit_platform(line, 0u);
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = timestamp.tick,
			.entity = line.id,
			.tag = csim::hash_tag("transit-drivers"),
		}
	);

	// -- off, once the vehicle is put away
	srat::slice<csim::TransitVehicle const> const fleet = (
		csim::transit_line_vehicles(line)
	);
	for (csim::TransitVehicle const vehicle : fleet) {
		csim::TransitVehicleData & data = csim::transit_vehicle_data_mut(vehicle);
		if (!data.parked || data.driver == entt::null) { continue; }
		if (impl_transit_driver_on_shift(registry, data.driver, timestamp)) {
			continue;
		}
		std::optional<csim::ZonePosition> const tile = (
			csim::zone_region_free_tile_pick(platform, stream)
		);
		if (!tile) { continue; }
		impl_transit_pass_doors(registry, data.driver, *tile);
		auto & transit = (
			registry.get<csim::CharacterComponentTransit>(data.driver)
		);
		transit.rides.clear();
		transit.goal = {};
		data.driver = entt::null;
	}

	// -- on, from the platform
	for (entt::entity const driver : csim::workplace_workers(*depot)) {
		csim::ZonePosition const position = (
			registry.get<csim::CharacterComponentPosition>(driver).value
		);
		bool const ready = (
			csim::zone_region_contains(platform, position)
			&& impl_transit_driver_on_shift(registry, driver, timestamp)
		);
		if (!ready) { continue; }
		auto const free = std::ranges::find_if(
			fleet,
			[](csim::TransitVehicle const vehicle) {
				csim::TransitVehicleData const & data = (
					csim::transit_vehicle_data(vehicle)
				);
				return data.parked && data.driver == entt::null;
			}
		);
		if (free == fleet.end()) { return; }
		csim::TransitVehicleData & data = csim::transit_vehicle_data_mut(*free);
		std::optional<csim::ZonePosition> const tile = (
			csim::zone_region_free_tile_pick(
				csim::vehicle_data(data.vehicle).insideRegion,
				stream
			)
		);
		if (!tile) { continue; }
		impl_transit_pass_doors(registry, driver, *tile);
		data.driver = driver;
	}
}

auto csim::characters_transit_demand(
	entt::registry const & registry
) -> TransitDemand
{
	// -- on
	ImplTransitPeople const people = impl_transit_people(registry);
	TransitDemand demand {};
	for (entt::entity const character : people.waiting) {
		TransitRide const & ride = (
			registry.get<CharacterComponentTransit>(character).rides.front()
		);
		std::vector<u32> & calls = demand.waiting[ride.line.id];
		calls.resize(transit_line_info(ride.line).calls.size(), 0u);
		calls[ride.boardCall] += 1u;
	}

	// -- off
	for (auto const & [vehicle, aboard] : people.riders) {
		TransitLine const line = transit_vehicle_data({ vehicle }).line;
		TransitAboard & entry = demand.aboard[vehicle];
		entry.count = static_cast<u32>(aboard.size());
		entry.alighting.resize(transit_line_info(line).calls.size(), 0u);
		for (entt::entity const character : aboard) {
			auto const & transit = (
				registry.get<CharacterComponentTransit>(character)
			);
			bool const here = (
				!transit.rides.empty() && transit.rides.front().line == line
			);
			if (!here) { continue; }
			entry.alighting[transit.rides.front().alightCall] += 1u;
		}
	}
	return demand;
}

auto csim::characters_transit_board(
	CharactersTransitBoardInfo const & boardInfo
) -> void
{
	if (transit_lines().empty()) { return; }
	entt::registry & registry = boardInfo.registry;
	ImplTransitPeople people = impl_transit_people(registry);

	// -- at every stop
	u64 number = 0u;
	for (TransitLine const line : transit_lines()) {
		impl_transit_drivers_change(
			registry,
			line,
			boardInfo.timestamp,
			boardInfo.worldSeed
		);
		for (TransitVehicle const vehicle : transit_line_vehicles(line)) {
			number += 1u;
			if (!transit_vehicle_doors_open(vehicle)) { continue; }
			TransitVehicleData const & data = transit_vehicle_data(vehicle);
			SampleStream stream = SampleStream::create(
				SampleStreamCreateInfo {
					.worldSeed = boardInfo.worldSeed,
					.time = boardInfo.timestamp.tick,
					.entity = number,
					.tag = hash_tag("transit-doors"),
				}
			);
			std::vector<entt::entity> const & inside = people.riders[vehicle.id];
			impl_transit_let_off(registry, inside, vehicle, stream);
			Zone const zone = vehicle_data(data.vehicle).inside;
			u32 const left = static_cast<u32>(
				std::ranges::count_if(
					inside,
					[&](entt::entity const character) {
						return (
							registry.get<CharacterComponentPosition>(character)
							.value.zone.id == zone.id
						);
					}
				)
			);

			// nobody gets on where everybody has to get off
			bool const last = (
				*data.call + 1u == transit_line_info(line).calls.size()
			);
			if (last) { continue; }
			impl_transit_let_on(registry, people.waiting, left, vehicle, stream);
		}
	}
}

auto csim::characters_transit_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- where people want to get on and off, handed to the lines
	std::shared_ptr<TransitDemand> const demand = (
		std::make_shared<TransitDemand>()
	);
	srat::array<ScheduleSection, 4> const countSections {{
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<TransitDemand>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-transit-count",
			.sections = { countSections.ptr(), countSections.size() },
			.fn = [demand](ScheduleSystemContext const & context) {
				*demand = characters_transit_demand(context.registry);
			},
		}
	);

	// -- run the lines
	srat::array<ScheduleSection, 6> const runSections {{
		schedule_section_read<TransitDemand>(),
		schedule_section_read<CommsChannel>(),
		schedule_section_append<CommsMessage>(),
		schedule_section_write<TransitVehicle>(),
		schedule_section_write<Vehicle>(),
		schedule_section_write<Occupant>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "transit-lines-run",
			.sections = { runSections.ptr(), runSections.size() },
			.fn = [demand](ScheduleSystemContext const & context) {
				transit_lines_run(
					TransitLinesRunInfo {
						.timestamp = context.timestamp,
						.demand = *demand,
						.worker = executor_worker_index(context.executor),
					}
				);
			},
		}
	);

	// -- move every vehicle on the road
	traffic_schedule_add(schedule);

	// -- let people off and on
	srat::array<ScheduleSection, 14> const boardSections {{
		schedule_section_read<Tile>(),
		schedule_section_read<Vehicle>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_write<TransitVehicle>(),
		schedule_section_write<Occupant>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<CharacterComponentTransit>(),
		schedule_section_write<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentTrail>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
		schedule_section_write<CharacterComponentConversation>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-transit-board",
			.sections = { boardSections.ptr(), boardSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_transit_board(
					CharactersTransitBoardInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
