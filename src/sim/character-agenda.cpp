#include <sim/character-communication.hpp>
#include <sim/character-agenda.hpp>

#include <sim/character-activity.hpp>
#include <sim/character.hpp>
#include <sim/character-inventory.hpp>
#include <sim/door.hpp>
#include <sim/character-transit.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-watch.hpp>
#include <sim/sampler.hpp>
#include <sim/transit.hpp>

#include <algorithm>

auto csim::character_agenda_purpose_casual(
	CharacterAgendaPurpose const purpose
) -> bool
{
	switch (purpose) {
		case CharacterAgendaPurpose::Eat:
		case CharacterAgendaPurpose::Dinner:
		case CharacterAgendaPurpose::Visit:
		case CharacterAgendaPurpose::Stroll:
		case CharacterAgendaPurpose::Watch:
		case CharacterAgendaPurpose::Errand:
		case CharacterAgendaPurpose::Follow:
		case CharacterAgendaPurpose::Wander:
			return true;
		case CharacterAgendaPurpose::Worship:
		case CharacterAgendaPurpose::Play:
		case CharacterAgendaPurpose::Meet:
		case CharacterAgendaPurpose::Shop:
		case CharacterAgendaPurpose::Stock:
		case CharacterAgendaPurpose::Work:
		case CharacterAgendaPurpose::Sleep:
		case CharacterAgendaPurpose::Lunch:
		case CharacterAgendaPurpose::Gather:
		case CharacterAgendaPurpose::Rob:
		case CharacterAgendaPurpose::Flee:
		case CharacterAgendaPurpose::Case:
		case CharacterAgendaPurpose::Peek:
		case CharacterAgendaPurpose::Deliver:
		case CharacterAgendaPurpose::Fetch:
		case CharacterAgendaPurpose::Investigate:
		case CharacterAgendaPurpose::Jail:
			return false;
	}
	return false;
}

auto csim::CharacterComponentAgenda::overlaps(
	CalendarTimestamp const start,
	CalendarTimestamp const end
) const -> bool
{
	SRAT_ASSERT(start < end);
	return std::ranges::any_of(
		implEntries,
		[start, end](CharacterAgendaEntry const & entry) {
			return entry.start < end && start < entry.end;
		}
	);
}

auto csim::CharacterComponentAgenda::overlapsFirm(
	CalendarTimestamp const start,
	CalendarTimestamp const end
) const -> bool
{
	return std::ranges::any_of(
		implEntries,
		[start, end](CharacterAgendaEntry const & entry) {
			bool const overlapping = entry.start < end && start < entry.end;
			return overlapping && !character_agenda_purpose_casual(entry.purpose);
		}
	);
}

auto csim::CharacterComponentAgenda::clearCasual(
	CalendarTimestamp const start,
	CalendarTimestamp const end
) -> void
{
	auto const inWay = [start, end](CharacterAgendaEntry const & entry) {
		return (
			character_agenda_purpose_casual(entry.purpose)
			&& entry.start < end && start < entry.end
		);
	};

	// -- those already started by then end early, the rest are dropped
	for (CharacterAgendaEntry & entry : implEntries) {
		if (inWay(entry) && entry.start < start) { entry.end = start; }
	}
	std::erase_if(implEntries, inWay);
}

auto csim::CharacterComponentAgenda::clear(
	CalendarTimestamp const start,
	CalendarTimestamp const end
) -> void
{
	// -- what is left of each on either side
	std::vector<CharacterAgendaEntry> left {};
	for (CharacterAgendaEntry const & entry : implEntries) {
		CharacterAgendaEntry before = entry;
		before.end = std::min(entry.end, start);
		CharacterAgendaEntry after = entry;
		after.start = std::max(entry.start, end);
		if (before.start < before.end) { left.emplace_back(before); }
		if (after.start < after.end) { left.emplace_back(after); }
	}
	implEntries = left;
}

auto csim::CharacterComponentAgenda::add(
	CharacterAgendaEntry const & entry
) -> bool
{
	if (overlaps(entry.start, entry.end)) { return false; }
	auto const position = (
		std::ranges::upper_bound(
			implEntries,
			entry.start,
			{},
			&CharacterAgendaEntry::start
		)
	);
	implEntries.emplace(position, entry);
	return true;
}

auto csim::CharacterComponentAgenda::agendaAtTimestamp(
	CalendarTimestamp const timestamp
) const -> std::optional<CharacterAgendaEntry>
{
	for (CharacterAgendaEntry const & entry : implEntries) {
		if (entry.start > timestamp) { break; }
		if (timestamp < entry.end) { return entry; }
	}
	return std::nullopt;
}

auto csim::CharacterComponentAgenda::pruneEntriesPriorTo(
	CalendarTimestamp const timestamp
) -> void
{
	std::erase_if(
		implEntries,
		[timestamp](CharacterAgendaEntry const & entry) {
			return entry.end <= timestamp;
		}
	);
}

auto csim::CharacterComponentAgenda::endEntryInProgress(
	CalendarTimestamp const timestamp
) -> void
{
	for (CharacterAgendaEntry & entry : implEntries) {
		if (entry.start > timestamp) { break; }
		if (timestamp < entry.end) { entry.end = timestamp; }
	}
	pruneEntriesPriorTo(timestamp);
}

auto csim::CharacterComponentAgenda::interruptEntryInProgress(
	CalendarTimestamp const timestamp,
	CalendarTimestamp const resume
) -> void
{
	SRAT_ASSERT(timestamp < resume);
	std::optional<CharacterAgendaEntry> const entry = (
		agendaAtTimestamp(timestamp)
	);
	if (!entry) { return; }
	endEntryInProgress(timestamp);
	if (resume >= entry->end) { return; }
	bool const added = add(
		CharacterAgendaEntry {
			.purpose = entry->purpose,
			.region = entry->region,
			.start = resume,
			.end = entry->end,
			.opens = entry->opens,
		}
	);
	SRAT_ASSERT(added);
}

auto csim::CharacterComponentAgenda::extendEntryInProgress(
	CalendarTimestamp const timestamp,
	CalendarTimestamp const end
) -> void
{
	// -- the entry in progress
	auto const it = std::ranges::find_if(
		implEntries,
		[timestamp](CharacterAgendaEntry const & entry) {
			return entry.start <= timestamp && timestamp < entry.end;
		}
	);
	if (it == implEntries.end() || end <= it->end) { return; }
	it->end = end;

	// -- whatever that gets in the way of starts later, or not at all
	for (auto next = it + 1; next != implEntries.end(); ++next) {
		next->start = std::max(next->start, end);
	}
	std::erase_if(
		implEntries,
		[](CharacterAgendaEntry const & entry) {
			return entry.start >= entry.end;
		}
	);
}

auto csim::CharacterComponentAgenda::entryAfterTimestamp(
	CalendarTimestamp const timestamp
) const -> std::optional<CharacterAgendaEntry>
{
	for (CharacterAgendaEntry const & entry : implEntries) {
		if (entry.start > timestamp) { return entry; }
	}
	return std::nullopt;
}

auto csim::CharacterComponentAgenda::startEntryEarly(
	CalendarTimestamp const start,
	CalendarTimestamp const timestamp
) -> void
{
	if (agendaAtTimestamp(timestamp)) { return; }
	for (CharacterAgendaEntry & entry : implEntries) {
		if (entry.start != start) { continue; }
		entry.start = std::min(entry.start, timestamp);
		return;
	}
}

auto csim::CharacterComponentAgenda::earliestFreeStart(
	CalendarTimestamp const from,
	CalendarDuration const length,
	CalendarDuration const step,
	CalendarTimestamp const latest
) const -> std::optional<CalendarTimestamp>
{
	SRAT_ASSERT(step.ticks > 0u);
	for (
		CalendarTimestamp start = from;
		start <= latest;
		start = start + step
	) {
		if (!overlaps(start, start + length)) { return start; }
	}
	return std::nullopt;
}

auto csim::CharacterComponentAgenda::entries(
) const -> srat::slice<CharacterAgendaEntry const>
{
	if (implEntries.empty()) { return {}; }
	return { implEntries.data(), implEntries.size() };
}

// -----------------------------------------------------------------------------
// -- character agenda follow
// -----------------------------------------------------------------------------

// time added to a travel estimate, to arrive a little early
static constexpr csim::CalendarDuration skImplAgendaTravelSlack {
	10u * csim::skCalendarTicksPerMinute
};

// ticks between checking if it is time to leave
static constexpr u64 skImplAgendaLeaveInterval = 4u;

auto csim::character_agenda_travel_estimate(
	ZonePosition const & position,
	ZoneRegion const region,
	u32 const speed,
	bool const onFoot
) -> CalendarDuration
{
	TransitTrip const trip = transit_trip_plan(
		TransitTripPlanInfo {
			.from = position,
			.to = region,
			.speed = speed,
			.riding = std::nullopt,
			.onFoot = onFoot,
		}
	);
	CalendarDuration const delays { trip.time.ticks / 4u };
	return trip.time + delays + trip.spare + skImplAgendaTravelSlack;
}

auto csim::characters_agenda_follow(
	CharactersAgendaFollowInfo const & followInfo
) -> void
{
	entt::registry & registry = followInfo.registry;
	auto & agendas = registry.storage<CharacterComponentAgenda>();
	entt::entity const * const characters = agendas.data();

	executor_parallel_for(
		followInfo.executor,
		static_cast<u32>(agendas.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch character/agenda
				entt::entity const character = characters[index];
				CharacterComponentAgenda & agenda = agendas.get(character);

				// -- prune agenda to current entry
				CalendarTimestamp const now = followInfo.timestamp;
				agenda.pruneEntriesPriorTo(now);

				// -- leave early for the next entry, to arrive on time
				std::optional<CharacterAgendaEntry> const next = (
					agenda.entryAfterTimestamp(now)
				);
				// checked now and then, as estimating the way there takes a while
				u64 const stagger = now.tick + entt::to_integral(character);
				bool const checks = stagger % skImplAgendaLeaveInterval == 0u;
				if (checks && next && !agenda.agendaAtTimestamp(now)) {
					CalendarDuration const travel = (
						character_agenda_travel_estimate(
							registry.get<CharacterComponentPosition>(character).value,
							next->region,
							registry.get<CharacterComponentMovement>(character).speed,
							character_transit_walks(character, next->region, now)
						)
					);
					if (now + travel >= next->start) {
						agenda.startEntryEarly(next->start, now);
					}
				}

				std::optional<CharacterAgendaEntry> const entry = (
					agenda.agendaAtTimestamp(now)
				);
				if (!entry) { continue; }
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const passedOut = (
					activity && activity->kind == CharacterActivityKind::PassedOut
				);
				if (passedOut) { continue; }
				if (character_shirking(registry, character)) { continue; }

				// nobody on a stroll walks off in the middle of talking
				auto const * const talk = (
					registry.try_get<CharacterComponentConversation>(character)
				);
				bool const stopped = (
					talk
					&& talk->conversation.id != 0u
					&& entry->purpose == CharacterAgendaPurpose::Stroll
				);
				if (stopped) { continue; }
				bool const due = (
					character_travel_due(
						registry,
						character,
						entry->region,
						now
					)
				);
				if (!due) { continue; }

				// -- create sample stream for travel
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = followInfo.worldSeed,
						.time = followInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("character-agenda-follow"),
					}
				);

				// -- travel to next entry in agenda
				// unreachable regions will be retried next tick
				character_travel_to_region(
					CharacterTravelToRegionInfo {
						.registry = registry,
						.character = character,
						.region = entry->region,
						.scratch = path_scratch_worker(worker),
						.stream = stream,
						.timestamp = now,
						.trespass = (
							entry->purpose == CharacterAgendaPurpose::Flee
						),
					}
				);
			}
		}
	);
}

auto csim::characters_agenda_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 14> const sections {{
		schedule_section_read<Door>(),
		schedule_section_read<CharacterComponentInventory>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentConversation>(),
		// the hours it has read, to not plan on a closed building
		schedule_section_read<CharacterComponentComms>(),
		schedule_section_write<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		// used to pick free tiles
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-agenda-follow",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_agenda_follow(
					CharactersAgendaFollowInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
