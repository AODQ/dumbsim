#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentGlance, CharacterComponentWatch,
//   CharacterComponentFollow, CharacterComponentSuspicion,
//   CharacterComponentMemory,
//   CharacterComponentWitness, CharacterComponentConversation, Conversation,
//   MemoryEvent
// reads
//   CharacterComponentPosition, CharacterComponentFacing,
//   CharacterComponentActivity, CharacterComponentAgenda,
//   CharacterComponentBurglar, CharacterComponentTransit

// -----------------------------------------------------------------------------
// -- character glance
// -----------------------------------------------------------------------------
// people noticing that they are being watched, and what comes of it

namespace csim
{
	// someone caught watching
	struct CharacterCaught {
		entt::entity watcher;
		CalendarTimestamp timestamp;
	};

	struct CharacterComponentGlance {
		// who it is looking back at, if anyone
		entt::entity at { entt::null };
		CalendarTimestamp until {};
		// those caught not long ago
		std::vector<CharacterCaught> caught {};
	};

	// returns true if the two take to each other at first sight, always the
	//   same for a pair
	[[nodiscard]]
	auto character_spark(entt::entity const a, entt::entity const b) -> bool;

	struct CharacterGlanceInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// has someone catch another watching it
	auto character_glance(
		CharacterGlanceInfo const & glanceInfo,
		entt::entity const character,
		entt::entity const watcher
	) -> void;

	// adds the glance system to the schedule
	auto characters_glance_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
