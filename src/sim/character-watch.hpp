#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentWatch, CharacterComponentFollow, CharacterComponentPath,
//   CharacterComponentMovement
// reads
//   CharacterComponentPerception, CharacterComponentMemory,
//   CharacterComponentConversation, CharacterComponentActivity,
//   CharacterComponentPosition, CharacterComponentAgenda, Conversation, Tile,
//   Occupant

// -----------------------------------------------------------------------------
// -- character watch
// -----------------------------------------------------------------------------
// idle characters paying attention to one person in particular, hearing that
//   person from further away and nothing of other conversations

namespace csim
{
	struct CharacterComponentWatch {
		// entt::null when not watching anyone
		entt::entity subject { entt::null };
		// when it loses interest
		CalendarTimestamp until {};
		// who was last watched, who isn't all that interesting anymore
		entt::entity last { entt::null };
		// always watched when in sight, if anyone
		entt::entity pinned { entt::null };
		// looks away from that person until then, after being caught
		CalendarTimestamp awayUntil {};
		// somewhere to stare at otherwise
		std::optional<ZonePosition> stare {};
	};

	// walking after someone
	struct CharacterComponentFollow {
		// entt::null when not following anyone
		entt::entity target { entt::null };
		CalendarTimestamp until {};
		CalendarTimestamp lastSeen {};
		// where they were last seen
		std::optional<ZonePosition> lastPosition {};
		// the way they were going
		i32v2 heading { 0, 0 };
		// keeps its distance, and drops everything else for it
		bool shirks { false };
	};

	// returns true if the character is following someone
	[[nodiscard]]
	auto character_following(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// returns true if the character drops everything else to follow someone
	[[nodiscard]]
	auto character_shirking(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// returns who the character is watching, or entt::null
	[[nodiscard]]
	auto character_watch_subject(
		entt::registry const & registry,
		entt::entity const character
	) -> entt::entity;

	struct CharactersWatchInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
	};

	// picks who idle characters watch, and moves them within earshot
	auto characters_watch(CharactersWatchInfo const & watchInfo) -> void;

	// walks characters after whoever they follow, out of other people's homes
	//   and workplaces, until they lose them
	auto characters_follow(CharactersWatchInfo const & watchInfo) -> void;

	// adds the watch and follow systems to the schedule
	auto characters_watch_schedule_add(Schedule const schedule) -> void;
}
