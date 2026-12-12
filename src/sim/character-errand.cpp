#include <sim/character-errand.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between thinking about errands
static constexpr u64 skImplErrandInterval = 8u;

// chance of taking the long way somewhere, and of stopping by somewhere on
//   the way
static constexpr f32 skImplErrandLongWayChance = 0.02f;
static constexpr f32 skImplErrandStopChance = 0.25f;

// how much longer the long way is, in percent of the direct way
static constexpr u32 skImplErrandLongWayMin = 130u;
static constexpr u32 skImplErrandLongWayMax = 250u;

// spots considered for going the long way
static constexpr u32 skImplErrandLongWaySamples = 12u;

// furthest ahead of something its trip is thought about
static constexpr csim::CalendarDuration skImplErrandAhead = (
	csim::calendar_hours(3u)
);

// most a stop on the way may add to a trip
static constexpr csim::CalendarDuration skImplErrandAddedMax = (
	csim::calendar_minutes(50u)
);

// how often free time is thought about, and chance of stopping by somewhere
static constexpr u64 skImplErrandFreeInterval = (
	2u * csim::skCalendarTicksPerHour
);
static constexpr f32 skImplErrandFreeChance = 0.3f;

// furthest people go just to stop by somewhere, and for lunch
static constexpr csim::CalendarDuration skImplErrandLunchTravelMax = (
	csim::calendar_minutes(50u)
);
static constexpr csim::CalendarDuration skImplErrandTravelMax = (
	csim::calendar_minutes(35u)
);

// stops considered, closest first
static constexpr usize skImplErrandStops = 3u;

// minutes spent at a newsstand and at a cafe
static constexpr u32 skImplErrandNewsMinutesMin = 2u;
static constexpr u32 skImplErrandNewsMinutesMax = 6u;
static constexpr u32 skImplErrandCafeMinutesMin = 10u;
static constexpr u32 skImplErrandCafeMinutesMax = 20u;

// extra time left for a stop, as getting there may take longer
static constexpr csim::CalendarDuration skImplErrandSlack = (
	csim::calendar_minutes(10u)
);

// chance of going out for lunch during a shift
static constexpr f32 skImplErrandLunchChance = 0.5f;

// when lunch is, in parts of the shift, and how long someone tries for
static constexpr f32 skImplErrandLunchFrom = 0.3f;
static constexpr f32 skImplErrandLunchTo = 0.65f;
static constexpr csim::CalendarDuration skImplErrandLunchTries = (
	csim::calendar_minutes(90u)
);

// minutes lunch takes, once there
static constexpr u32 skImplErrandLunchMinutesMin = 25u;
static constexpr u32 skImplErrandLunchMinutesMax = 45u;

// work left after lunch for it to be worth it
static constexpr csim::CalendarDuration skImplErrandLunchWorkLeft = (
	csim::calendar_hours(1u)
);

// someone thinking about errands
struct ImplErrandPerson {
	entt::entity character;
	csim::ZonePosition position;
	u32 speed;
	csim::CalendarTimestamp now;
};

static
auto impl_errand_at(csim::ZoneRegion const region) -> csim::ZonePosition
{
	return {
		.zone = csim::zone_region_zone(region),
		.position = csim::zone_region_bounds(region).min,
	};
}

static
auto impl_errand_minutes(
	csim::SampleStream & stream,
	u32 const min,
	u32 const max
) -> csim::CalendarDuration
{
	return csim::calendar_minutes(stream.nextU32Range(min, max + 1u));
}

// returns how long is spent stopping by at the venue
static
auto impl_errand_dwell(
	csim::VenueKind const kind,
	csim::SampleStream & stream
) -> csim::CalendarDuration
{
	bool const cafe = kind == csim::VenueKind::Cafe;
	return impl_errand_minutes(
		stream,
		cafe ? skImplErrandCafeMinutesMin : skImplErrandNewsMinutesMin,
		cafe ? skImplErrandCafeMinutesMax : skImplErrandNewsMinutesMax
	);
}

// returns venues to stop by at that are the least out of the way to the
//   region, or the closest when not going anywhere
static
auto impl_errand_stops_near(
	ImplErrandPerson const & person,
	std::optional<csim::ZoneRegion> const to,
	bool const cafesOnly
) -> std::vector<csim::Venue>
{
	struct Near { csim::Venue venue; u32 cost; };
	std::vector<Near> near {};
	for (csim::Venue const venue : csim::venues()) {
		csim::VenueCreateInfo const & info = csim::venue_info(venue);
		bool const suits = (
			cafesOnly
			? info.kind == csim::VenueKind::Cafe
			: csim::venue_quick(info.kind)
		);
		if (!suits) { continue; }
		csim::ZonePosition const at = impl_errand_at(info.region);
		u32 const before = csim::path_walk_estimate(person.position, at);
		u32 const after = (
			to ? csim::path_walk_estimate(at, impl_errand_at(*to)) : 0u
		);
		near.emplace_back(Near { .venue = venue, .cost = before + after });
	}
	std::ranges::stable_sort(near, {}, &Near::cost);
	std::vector<csim::Venue> stops {};
	for (Near const & entry : near) {
		if (stops.size() == skImplErrandStops) { break; }
		stops.emplace_back(entry.venue);
	}
	return stops;
}

static
auto impl_errand_travel(
	ImplErrandPerson const & person,
	csim::ZonePosition const & from,
	csim::ZoneRegion const to
) -> csim::CalendarDuration
{
	return csim::character_agenda_travel_estimate(from, to, person.speed);
}

// takes the long way, past somewhere that isn't on the way
static
auto impl_errand_long_way_plan(
	csim::CharactersErrandInfo const & errandInfo,
	ImplErrandPerson const & person,
	csim::CharacterComponentAgenda & agenda,
	csim::CharacterAgendaEntry const & next,
	csim::SampleStream & stream
) -> void
{
	// -- somewhere that makes it long enough
	srat::slice<csim::ZoneRegion const> const spots = errandInfo.strollSpots;
	if (spots.empty()) { return; }
	u32 const direct = (
		csim::path_walk_estimate(person.position, impl_errand_at(next.region))
	);
	for (u32 sample = 0u; sample < skImplErrandLongWaySamples; ++sample) {
		csim::ZoneRegion const spot = spots[
			stream.nextU32Range(0u, static_cast<u32>(spots.size()))
		];
		csim::ZonePosition const at = impl_errand_at(spot);
		u32 const around = (
			csim::path_walk_estimate(person.position, at)
			+ csim::path_walk_estimate(at, impl_errand_at(next.region))
		);
		u64 const percent = u64 { around } * 100u / std::max(direct, 1u);
		if (percent < skImplErrandLongWayMin) { continue; }
		if (percent > skImplErrandLongWayMax) { continue; }

		// -- if there is time
		csim::CalendarDuration const before = (
			impl_errand_travel(person, person.position, spot)
		);
		csim::CalendarDuration const after = (
			impl_errand_travel(person, at, next.region)
		);
		csim::CalendarDuration const moment { 1u };
		if (person.now + before + after + moment > next.start) { continue; }
		csim::CalendarTimestamp const end {
			next.start.tick - after.ticks
		};
		csim::CalendarTimestamp const start = end - moment;
		if (agenda.overlaps(start, end)) { return; }
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Errand,
				.region = spot,
				.start = start,
				.end = end,
			}
		);
		SRAT_ASSERT(added);
		return;
	}
}

// stops by somewhere on the way to what is next
static
auto impl_errand_on_the_way_plan(
	ImplErrandPerson const & person,
	csim::CharacterComponentAgenda & agenda,
	csim::CharacterAgendaEntry const & next,
	csim::SampleStream & stream
) -> void
{
	csim::CalendarDuration const direct = (
		impl_errand_travel(person, person.position, next.region)
	);
	std::vector<csim::Venue> const stops = (
		impl_errand_stops_near(person, next.region, false)
	);
	for (csim::Venue const stop : stops) {
		// -- if there is time, without going far out of the way
		csim::VenueCreateInfo const & info = csim::venue_info(stop);
		csim::CalendarDuration const dwell = (
			impl_errand_dwell(info.kind, stream)
		);
		csim::CalendarDuration const before = (
			impl_errand_travel(person, person.position, info.region)
		);
		csim::CalendarDuration const after = (
			impl_errand_travel(person, impl_errand_at(info.region), next.region)
		);
		csim::CalendarDuration const total {
			before.ticks + dwell.ticks + after.ticks
		};
		if (total.ticks > direct.ticks + skImplErrandAddedMax.ticks) { continue; }
		if (person.now + total > next.start) { continue; }
		csim::CalendarTimestamp const end {
			next.start.tick - after.ticks
		};
		csim::CalendarTimestamp const start = end - dwell;
		if (agenda.overlaps(start, end)) { continue; }

		// -- if it is open, with room for one more
		if (!csim::venue_open(stop, start, end)) { continue; }
		bool const booked = (
			csim::venue_book(
				stop,
				csim::VenueBooking { .start = start, .end = end, .seats = 1u }
			)
		);
		if (!booked) { continue; }
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Errand,
				.region = info.region,
				.start = start,
				.end = end,
			}
		);
		SRAT_ASSERT(added);
		return;
	}
}

// stops by somewhere close right away
static
auto impl_errand_now_plan(
	ImplErrandPerson const & person,
	csim::CharacterComponentAgenda & agenda,
	csim::SampleStream & stream
) -> void
{
	std::vector<csim::Venue> const stops = (
		impl_errand_stops_near(person, std::nullopt, false)
	);
	for (csim::Venue const stop : stops) {
		csim::VenueCreateInfo const & info = csim::venue_info(stop);
		csim::CalendarDuration const dwell = (
			impl_errand_dwell(info.kind, stream)
		);
		csim::CalendarDuration const travel = (
			impl_errand_travel(person, person.position, info.region)
		);
		if (travel > skImplErrandTravelMax) { continue; }
		csim::CalendarTimestamp const end = (
			person.now + travel + dwell + skImplErrandSlack
		);
		if (agenda.overlaps(person.now, end)) { continue; }
		if (!csim::venue_open(stop, person.now, end)) { continue; }
		bool const booked = (
			csim::venue_book(
				stop,
				csim::VenueBooking { .start = person.now, .end = end, .seats = 1u }
			)
		);
		if (!booked) { continue; }
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Errand,
				.region = info.region,
				.start = person.now,
				.end = end,
			}
		);
		SRAT_ASSERT(added);
		return;
	}
}

// returns true if the purpose is something people make their way to in time
static
auto impl_errand_trip_worthy(
	csim::CharacterAgendaPurpose const purpose
) -> bool
{
	switch (purpose) {
		case csim::CharacterAgendaPurpose::Meet:
		case csim::CharacterAgendaPurpose::Dinner:
		case csim::CharacterAgendaPurpose::Shop:
		case csim::CharacterAgendaPurpose::Work:
		case csim::CharacterAgendaPurpose::Worship:
		case csim::CharacterAgendaPurpose::Watch:
			return true;
		case csim::CharacterAgendaPurpose::Eat:
		case csim::CharacterAgendaPurpose::Stock:
		case csim::CharacterAgendaPurpose::Sleep:
		case csim::CharacterAgendaPurpose::Visit:
		case csim::CharacterAgendaPurpose::Stroll:
		case csim::CharacterAgendaPurpose::Play:
		case csim::CharacterAgendaPurpose::Errand:
		case csim::CharacterAgendaPurpose::Lunch:
		case csim::CharacterAgendaPurpose::Follow:
		case csim::CharacterAgendaPurpose::Gather:
		case csim::CharacterAgendaPurpose::Wander:
		case csim::CharacterAgendaPurpose::Rob:
		case csim::CharacterAgendaPurpose::Flee:
		case csim::CharacterAgendaPurpose::Case:
		case csim::CharacterAgendaPurpose::Peek:
		case csim::CharacterAgendaPurpose::Deliver:
		case csim::CharacterAgendaPurpose::Fetch:
		case csim::CharacterAgendaPurpose::Investigate:
		case csim::CharacterAgendaPurpose::Jail:
			return false;
	}
	return false;
}

// thinks about stops on the way to what is next, once, or in free time
static
auto impl_errand_stop_consider(
	csim::CharactersErrandInfo const & errandInfo,
	ImplErrandPerson const & person,
	csim::CharacterComponentErrand & errand,
	csim::CharacterComponentAgenda & agenda
) -> void
{
	u64 const identity = entt::to_integral(person.character);
	std::optional<csim::CharacterAgendaEntry> const next = (
		agenda.entryAfterTimestamp(person.now)
	);
	bool const soon = next && next->start < person.now + skImplErrandAhead;

	// -- on the way to something
	if (soon) {
		if (!impl_errand_trip_worthy(next->purpose)) { return; }
		if (errand.tripTo == next->start) { return; }
		errand.tripTo = next->start;
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = errandInfo.worldSeed,
				.time = next->start.tick,
				.entity = identity,
				.tag = csim::hash_tag("errand-trip"),
			}
		);
		f32 const roll = stream.nextF32();
		if (roll < skImplErrandLongWayChance) {
			impl_errand_long_way_plan(errandInfo, person, agenda, *next, stream);
		} else if (roll < skImplErrandLongWayChance + skImplErrandStopChance) {
			impl_errand_on_the_way_plan(person, agenda, *next, stream);
		}
		return;
	}

	// -- or just because
	u64 const freeTime = (
		(person.now.tick + identity * skImplErrandInterval)
		/ skImplErrandFreeInterval + 1u
	);
	if (errand.freeTime == freeTime) { return; }
	errand.freeTime = freeTime;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = errandInfo.worldSeed,
			.time = freeTime,
			.entity = identity,
			.tag = csim::hash_tag("errand-free"),
		}
	);
	if (!stream.nextChance(skImplErrandFreeChance)) { return; }
	impl_errand_now_plan(person, agenda, stream);
}

// goes out for lunch, if it is time to and the character means to this shift
static
auto impl_errand_lunch_consider(
	csim::CharactersErrandInfo const & errandInfo,
	ImplErrandPerson const & person,
	csim::CharacterComponentErrand & errand,
	csim::CharacterComponentAgenda & agenda
) -> void
{
	// -- how far into the shift it is
	auto const * const job = (
		errandInfo.registry.try_get<csim::CharacterComponentJob>(
			person.character
		)
	);
	if (!job) { return; }
	u64 const day = csim::skCalendarTicksPerDay;
	u64 const elapsed = (
		(person.now.tick % day + day - job->shift.start.ticks) % day
	);
	if (elapsed > person.now.tick) { return; }
	csim::CalendarTimestamp const shift { person.now.tick - elapsed };
	if (errand.lunchShift == shift) { return; }

	// -- whether, and when
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = errandInfo.worldSeed,
			.time = shift.tick,
			.entity = entt::to_integral(person.character),
			.tag = csim::hash_tag("errand-lunch"),
		}
	);
	bool const wants = stream.nextChance(skImplErrandLunchChance);
	f32 const part = (
		skImplErrandLunchFrom
		+ stream.nextF32() * (skImplErrandLunchTo - skImplErrandLunchFrom)
	);
	u64 const due = static_cast<u64>(
		static_cast<f32>(job->shift.length.ticks) * part
	);
	bool const over = elapsed > due + skImplErrandLunchTries.ticks;
	if (!wants || over) {
		errand.lunchShift = shift;
		return;
	}
	if (elapsed < due) { return; }

	// -- at the closest cafe with room, with time to work after
	std::optional<csim::CharacterAgendaEntry> const work = (
		agenda.agendaAtTimestamp(person.now)
	);
	SRAT_ASSERT(work.has_value());
	csim::CalendarDuration const stay = (
		impl_errand_minutes(
			stream,
			skImplErrandLunchMinutesMin,
			skImplErrandLunchMinutesMax
		)
	);
	std::vector<csim::Venue> const cafes = (
		impl_errand_stops_near(person, std::nullopt, true)
	);
	for (csim::Venue const cafe : cafes) {
		csim::ZoneRegion const region = csim::venue_info(cafe).region;
		csim::CalendarDuration const travel = (
			impl_errand_travel(person, person.position, region)
		);
		if (travel > skImplErrandLunchTravelMax) { continue; }
		csim::CalendarTimestamp const end = person.now + travel + stay;
		csim::CalendarTimestamp const latest = (
			end + travel + skImplErrandLunchWorkLeft
		);
		if (latest > work->end) { continue; }
		if (!csim::venue_open(cafe, person.now, end)) { continue; }
		bool const booked = (
			csim::venue_book(
				cafe,
				csim::VenueBooking { .start = person.now, .end = end, .seats = 1u }
			)
		);
		if (!booked) { continue; }
		agenda.interruptEntryInProgress(person.now, end);
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Lunch,
				.region = region,
				.start = person.now,
				.end = end,
			}
		);
		SRAT_ASSERT(added);
		errand.lunchShift = shift;
		return;
	}
}

// how drunk someone has to go to bed to sleep in, the least it does, and how
//   much more for each percent beyond that
static constexpr u32 skImplErrandSleepInDrunk = 50u;
static constexpr u64 skImplErrandSleepInMinutes = 45u;
static constexpr u64 skImplErrandSleepInMore = 2u;

// how long the hangover after that lasts
static constexpr csim::CalendarDuration skImplErrandHangover = (
	csim::calendar_hours(5u)
);

// sleeps in after drinking too much
static
auto impl_errand_sleep_in(
	entt::registry & registry,
	entt::entity const character,
	csim::CharacterComponentErrand & errand,
	csim::CharacterComponentAgenda & agenda,
	csim::CalendarTimestamp const now
) -> void
{
	if (now < errand.sleptIn) { return; }
	u32 const drunk = csim::character_intoxication(registry, character);
	if (drunk < skImplErrandSleepInDrunk) { return; }
	std::optional<csim::CharacterAgendaEntry> const sleep = (
		agenda.agendaAtTimestamp(now)
	);
	SRAT_ASSERT(sleep.has_value());
	csim::CalendarTimestamp const end = sleep->end + csim::calendar_minutes(
		skImplErrandSleepInMinutes
		+ (drunk - skImplErrandSleepInDrunk) * skImplErrandSleepInMore
	);
	agenda.extendEntryInProgress(now, end);
	errand.sleptIn = end;
	registry.get<csim::CharacterComponentIntoxication>(character).hangover = (
		static_cast<u16>((end - now + skImplErrandHangover).ticks)
	);
}

// -----------------------------------------------------------------------------
// -- character errand
// -----------------------------------------------------------------------------

auto csim::characters_errand_plan(
	CharactersErrandInfo const & errandInfo
) -> void
{
	// -- one after another, as they share the venues' seats
	entt::registry & registry = errandInfo.registry;
	CalendarTimestamp const now = errandInfo.timestamp;
	auto const view = registry.view<
		CharacterComponentErrand,
		CharacterComponentAgenda,
		CharacterComponentActivity
	>();
	for (entt::entity const character : view) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skImplErrandInterval != 0u) { continue; }
		auto const * const conversation = (
			registry.try_get<CharacterComponentConversation>(character)
		);
		bool const talking = conversation && conversation->conversation.id != 0u;

		// -- at work, or with nothing to do
		// lunch can be decided on while talking
		auto & agenda = view.get<CharacterComponentAgenda>(character);
		std::optional<CharacterAgendaEntry> const entry = (
			agenda.agendaAtTimestamp(now)
		);
		CharacterActivityKind const activity = (
			view.get<CharacterComponentActivity>(character).kind
		);
		bool const working = (
			activity == CharacterActivityKind::Working
			&& entry
			&& entry->purpose == CharacterAgendaPurpose::Work
		);
		bool const asleep = (
			activity == CharacterActivityKind::Sleeping
			&& entry
			&& entry->purpose == CharacterAgendaPurpose::Sleep
		);
		if (asleep) {
			impl_errand_sleep_in(
				registry,
				character,
				view.get<CharacterComponentErrand>(character),
				agenda,
				now
			);
		}
		bool const free = (
			activity == CharacterActivityKind::Idle
			&& !entry
			&& !talking
			&& !character_following(registry, character)
		);
		if (!working && !free) { continue; }
		ImplErrandPerson const person {
			.character = character,
			.position = registry.get<CharacterComponentPosition>(character).value,
			.speed = registry.get<CharacterComponentMovement>(character).speed,
			.now = now,
		};
		auto & errand = view.get<CharacterComponentErrand>(character);
		if (working) {
			impl_errand_lunch_consider(errandInfo, person, errand, agenda);
		} else {
			impl_errand_stop_consider(errandInfo, person, errand, agenda);
		}
	}
}

auto csim::characters_errand_finish(
	CharactersErrandInfo const & errandInfo
) -> void
{
	entt::registry & registry = errandInfo.registry;
	CalendarTimestamp const now = errandInfo.timestamp;
	auto const view = registry.view<
		CharacterComponentErrand,
		CharacterComponentAgenda,
		CharacterComponentActivity
	>();
	for (entt::entity const character : view) {
		// -- check if at a stop
		auto & errand = view.get<CharacterComponentErrand>(character);
		auto & agenda = view.get<CharacterComponentAgenda>(character);
		std::optional<CharacterAgendaEntry> const entry = (
			agenda.agendaAtTimestamp(now)
		);
		bool const there = (
			entry
			&& entry->purpose == CharacterAgendaPurpose::Errand
			&& zone_region_contains(
				entry->region,
				registry.get<CharacterComponentPosition>(character).value
			)
		);
		if (!there) {
			errand.leaves.reset();
			continue;
		}

		// -- arrive
		if (!errand.leaves) {
			SampleStream stream = SampleStream::create(
				SampleStreamCreateInfo {
					.worldSeed = errandInfo.worldSeed,
					.time = now.tick,
					.entity = entt::to_integral(character),
					.tag = hash_tag("errand-dwell"),
				}
			);
			std::optional<Venue> const venue = venue_at(
				registry.get<CharacterComponentPosition>(character).value
			);
			bool const stops = venue && venue_quick(venue_info(*venue).kind);
			CalendarDuration const dwell = (
				stops
				? impl_errand_dwell(venue_info(*venue).kind, stream)
				: CalendarDuration { 0u }
			);
			errand.leaves = now + dwell;
		}

		// -- leave, unless still eating
		CharacterActivityKind const activity = (
			view.get<CharacterComponentActivity>(character).kind
		);
		if (activity != CharacterActivityKind::Idle) { continue; }
		if (now < *errand.leaves) { continue; }
		agenda.endEntryInProgress(now);
		errand.leaves.reset();
	}
}

auto csim::characters_errand_schedule_add(
	Schedule const schedule,
	u64 const worldSeed,
	srat::slice<ZoneRegion const> const strollSpots
) -> void
{
	std::vector<ZoneRegion> const spots(strollSpots.begin(), strollSpots.end());

	// -- schedule sections
	srat::array<ScheduleSection, 11> const sections {{
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentIntoxication>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_write<CharacterComponentErrand>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<Venue>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-errand",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed, spots](ScheduleSystemContext const & context) {
				CharactersErrandInfo const errandInfo {
					.registry = context.registry,
					.timestamp = context.timestamp,
					.worldSeed = worldSeed,
					.strollSpots = { spots.data(), spots.size() },
				};
				characters_errand_finish(errandInfo);
				characters_errand_plan(errandInfo);
			},
		}
	);
}
