#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <entt/entity/registry.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- character agenda
// -----------------------------------------------------------------------------
// REVIEW the commitments a character has made, such as an accepted
// REVIEW invitation, each being a region to be in for a window of time

namespace csim
{
	struct CharacterAgendaEntry {
		ZoneRegion region;
		CalendarTimestamp start;
		// REVIEW first timestamp after the commitment
		CalendarTimestamp end;
	};

	struct CharacterComponentAgenda {
		// REVIEW returns true if any entry overlaps the window [start, end)
		[[nodiscard]]
		auto overlaps(
			CalendarTimestamp const start,
			CalendarTimestamp const end
		) const -> bool;

		// REVIEW adds the entry in start order, returns false without adding
		// REVIEW it if it overlaps an existing entry
		[[nodiscard]]
		auto add(CharacterAgendaEntry const & entry) -> bool;

		// REVIEW returns the entry in progress at the timestamp, if any
		[[nodiscard]]
		auto current(
			CalendarTimestamp const timestamp
		) const -> std::optional<CharacterAgendaEntry>;

		// REVIEW removes every entry that ended at or before the timestamp
		auto prune(CalendarTimestamp const timestamp) -> void;

		// REVIEW every entry, ordered by start and never overlapping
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
	struct CharactersAgendaFollowInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// REVIEW prunes ended agenda entries and sends every character with an
	// REVIEW entry in progress to its region
	auto characters_agenda_follow(
		CharactersAgendaFollowInfo const & followInfo
	) -> void;

	// REVIEW adds the agenda systems to the schedule
	auto characters_agenda_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
