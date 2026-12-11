#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   Conversation, MemoryEvent, CharacterComponentConversation,
//   CharacterComponentMemory
// reads
//   SpeechAction, Tile, CharacterComponentPosition

// -----------------------------------------------------------------------------
// -- character argument
// -----------------------------------------------------------------------------
// conversations turning into arguments

namespace csim
{
	struct CharacterArgumentStartInfo {
		entt::registry & registry;
		// both in the same conversation
		entt::entity instigator;
		entt::entity target;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// turns the pair's conversation into an argument, everyone else leaves it
	auto character_argument_start(
		CharacterArgumentStartInfo const & startInfo
	) -> void;

	struct CharactersArgumentInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// lets talk turn into arguments now and then
	auto characters_argument_break_out(
		CharactersArgumentInfo const & argumentInfo
	) -> void;

	// adds the argument system to the schedule
	auto characters_argument_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
