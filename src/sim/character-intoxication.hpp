#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-event.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentIntoxication, CharacterComponentActivity,
//   CharacterComponentAgenda, CharacterComponentConversation, Conversation,
//   CharacterComponentPath, CharacterComponentMovement, MemoryEvent
// reads
//   CharacterComponentPosition, CharacterComponentPersonality

// -----------------------------------------------------------------------------
// -- character intoxication
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharacterComponentIntoxication {
		// in tenths of a percent
		u16 level;
		// ticks left of being hungover, sleeping it off included
		u16 hangover { 0u };
		// what others make of it, once it shows
		MemoryEvent event { 0u };
		// when it next loses its way
		CalendarTimestamp nextWander {};
	};

	// percent from which someone is clearly wasted, and has trouble finding its
	//   way, and passes out, and comes to again
	static constexpr u32 skCharacterWasted = 70u;
	static constexpr u32 skCharacterLost = 55u;
	static constexpr u32 skCharacterPassesOut = 90u;
	static constexpr u32 skCharacterComesTo = 50u;

	// returns true if the character is hungover and no longer drunk
	[[nodiscard]]
	auto character_hungover(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// returns how drunk the character is, from 0 to 100
	[[nodiscard]]
	auto character_intoxication(
		entt::registry const & registry,
		entt::entity const character
	) -> u32;

	// lets people drink at taverns and matches, with all that follows, and
	//   sober up over time
	// the spots are copied, and are where those who lose their way end up
	auto characters_intoxication_schedule_add(
		Schedule const schedule,
		u64 const worldSeed,
		srat::slice<ZoneRegion const> const strollSpots
	) -> void;
}
