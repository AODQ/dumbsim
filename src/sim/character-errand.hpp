#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentErrand, CharacterComponentAgenda, Venue
// reads
//   TransitVehicle, CharacterComponentPosition, CharacterComponentMovement,
//   CharacterComponentActivity, CharacterComponentConversation,
//   CharacterComponentJob

// -----------------------------------------------------------------------------
// -- character errand
// -----------------------------------------------------------------------------
// small things characters fit in on the way somewhere, in between things, or
//   during a lunch break

namespace csim
{
	struct CharacterComponentErrand {
		// when what the last trip thought about leads to starts
		CalendarTimestamp tripTo {};
		// the stretch of free time last thought about
		u64 freeTime { 0u };
		// when the shift that lunch was last thought about started
		std::optional<CalendarTimestamp> lunchShift {};
		// when it next looks for somewhere to go out to, having found nothing
		CalendarTimestamp nextOuting {};
		// until when it last slept in
		CalendarTimestamp sleptIn {};
		// when the stop it is at is over
		std::optional<CalendarTimestamp> leaves {};
	};

	struct CharactersErrandInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// places to go past when taking the long way round
		srat::slice<ZoneRegion const> strollSpots;
	};

	// puts stops, longer ways round and lunch breaks on agendas
	auto characters_errand_plan(
		CharactersErrandInfo const & errandInfo
	) -> void;

	// moves characters on once they are done at a stop
	auto characters_errand_finish(
		CharactersErrandInfo const & errandInfo
	) -> void;

	// adds the errand systems to the schedule, the spots are copied
	auto characters_errand_schedule_add(
		Schedule const schedule,
		u64 const worldSeed,
		srat::slice<ZoneRegion const> const strollSpots
	) -> void;
}
