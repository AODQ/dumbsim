#pragma once

#include <sim/calendar.hpp>
#include <sim/communication-content.hpp>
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
//   CharacterComponentAgenda, Venue
// reads
//   SpeechAction, Conversation, CharacterComponentPosition,
//   CharacterComponentMovement, CharacterComponentActivity,
//   CharacterComponentHunger, CharacterComponentHousehold, Household,
//   CharacterComponentConversation

// -----------------------------------------------------------------------------
// -- character outing
// -----------------------------------------------------------------------------
// characters going out in their free time, alone or together

namespace csim
{
	struct CharactersOutingInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// places to stroll between
		srat::slice<ZoneRegion const> strollSpots;
	};

	// sends characters with nothing to do out to eat, to a venue or on a
	//   stroll
	auto characters_outing_plan(
		CharactersOutingInfo const & outingInfo
	) -> void;

	// settles who comes along to the invitations said out loud
	auto characters_outing_accept(
		CharactersOutingInfo const & outingInfo
	) -> void;

	struct CharacterOutingInvitePickInfo {
		entt::registry const & registry;
		entt::entity speaker;
		// people in the conversation, the speaker included
		u32 participantCount;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// already set on inviting someone, so only the time and place are left
		bool eager { false };
	};

	// returns a plan for the speaker to invite its conversation to, if it
	//   feels like it and finds a time and place
	[[nodiscard]]
	auto character_outing_invite_pick(
		CharacterOutingInvitePickInfo const & pickInfo
	) -> std::optional<CommunicationPlan>;

	// adds the outing systems to the schedule, the spots are copied
	auto characters_outing_schedule_add(
		Schedule const schedule,
		u64 const worldSeed,
		srat::slice<ZoneRegion const> const strollSpots
	) -> void;
}
