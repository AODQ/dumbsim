#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <entt/entity/registry.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- character agenda
// -----------------------------------------------------------------------------
// character's anticipated itinerary
// will likely make good-faith attempts to perform each task in agenda but
//   could be interrupted by external factors

namespace csim
{
	// what the character means to do once there
	enum struct CharacterAgendaPurpose : u8 {
		Meet,
		Eat,
		Dinner,
		Shop,
		Stock,
		Work,
		Sleep,
		// spending free time somewhere
		Visit,
		Stroll,
		Worship,
		// in a match, and from the stands
		Play,
		Watch,
		// stopping by somewhere on the way
		Errand,
		Lunch,
		// going wherever someone else might be
		Follow,
		// meeting in secret
		Gather,
		// too drunk to know where to
		Wander,
		// breaking in somewhere, and getting away
		Rob,
		Flee,
		// keeping an eye on a house, and looking in
		Case,
		Peek,
		// taking things to people's doors, and fetching one left at the door
		Deliver,
		Fetch,
		// an officer going somewhere for a case
		Investigate,
		// held in a cell
		Jail,
	};

	// returns true if it is easily dropped for something better
	[[nodiscard]]
	auto character_agenda_purpose_casual(
		CharacterAgendaPurpose const purpose
	) -> bool;

	struct CharacterAgendaEntry {
		CharacterAgendaPurpose purpose;
		ZoneRegion region;
		CalendarTimestamp start;
		// one tick after the commitment
		CalendarTimestamp end;
		// a site it unlocks once there, and locks after, if any
		WorldSite opens {};
	};

	struct CharacterComponentAgenda {
		// returns true if any current entry overlaps the time window
		[[nodiscard]]
		auto overlaps(
			CalendarTimestamp const start,
			CalendarTimestamp const end
		) const -> bool;

		// returns true if any entry that isn't casual overlaps the window
		[[nodiscard]]
		auto overlapsFirm(
			CalendarTimestamp const start,
			CalendarTimestamp const end
		) const -> bool;

		// makes room in the window by dropping casual entries or ending them
		//   early
		auto clearCasual(
			CalendarTimestamp const start,
			CalendarTimestamp const end
		) -> void;

		// makes room in the window, cutting into anything in the way
		auto clear(
			CalendarTimestamp const start,
			CalendarTimestamp const end
		) -> void;

		// adds the entry to the agenda
		// this returns false when not added due to an existing overlapping entry
		[[nodiscard]]
		auto add(CharacterAgendaEntry const & entry) -> bool;

		// returns the agenda entry at the given timestamp
		[[nodiscard]]
		auto agendaAtTimestamp(
			CalendarTimestamp const timestamp
		) const -> std::optional<CharacterAgendaEntry>;

		// remove entries that end at or prior to the timestamp
		auto pruneEntriesPriorTo(CalendarTimestamp const timestamp) -> void;

		// ends the entry in progress at the timestamp, if there is one
		auto endEntryInProgress(CalendarTimestamp const timestamp) -> void;

		// leaves the entry in progress at the timestamp and takes it up again
		//   later, if there would be any of it left
		auto interruptEntryInProgress(
			CalendarTimestamp const timestamp,
			CalendarTimestamp const resume
		) -> void;

		// ends the entry in progress later, cutting into what comes next
		auto extendEntryInProgress(
			CalendarTimestamp const timestamp,
			CalendarTimestamp const end
		) -> void;

		// returns the first entry starting after the timestamp
		[[nodiscard]]
		auto entryAfterTimestamp(
			CalendarTimestamp const timestamp
		) const -> std::optional<CharacterAgendaEntry>;

		// starts the entry that would start at `start` at the timestamp
		// instead, unless another entry is in progress
		auto startEntryEarly(
			CalendarTimestamp const start,
			CalendarTimestamp const timestamp
		) -> void;

		// returns the earliest start, from `from` in steps of `step` and no
		// later than `latest`, with a free window of the given length
		[[nodiscard]]
		auto earliestFreeStart(
			CalendarTimestamp const from,
			CalendarDuration const length,
			CalendarDuration const step,
			CalendarTimestamp const latest
		) const -> std::optional<CalendarTimestamp>;

		// timestamp ascending list of current agenda entries
		[[nodiscard]]
		auto entries() const -> srat::slice<CharacterAgendaEntry const>;

	private:
		std::vector<CharacterAgendaEntry> implEntries;
	};
}

// -----------------------------------------------------------------------------
// -- character agenda follow
// -----------------------------------------------------------------------------

namespace csim
{
	// TODO: not sure what this is
	struct CharactersAgendaFollowInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// returns about how long walking from the position to the region takes,
	//   on any floor, a little over the straight line distance
	[[nodiscard]]
	auto character_agenda_travel_estimate(
		ZonePosition const & position,
		ZoneRegion const region,
		u32 const speed,
		// without taking public transport
		bool const onFoot = false
	) -> CalendarDuration;

	// travels every character to the region of its current agenda entry
	auto characters_agenda_follow(
		CharactersAgendaFollowInfo const & followInfo
	) -> void;

	// adds the agenda systems to the schedule
	auto characters_agenda_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
