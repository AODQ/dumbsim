#pragma once

#include <sim/calendar.hpp>
#include <sim/conversation.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character conversation
// -----------------------------------------------------------------------------
// characters starting, joining, taking part in and leaving conversations

namespace csim
{
	// hearing distance of conversation speech, in tiles
	static constexpr u32 skCharacterConversationRange = 4u;

	// hearing distance of arguments, in tiles
	static constexpr u32 skCharacterArgumentRange = 8u;

	// the conversation a character is taking part in
	struct CharacterComponentConversation {
		// zero when not taking part in any
		Conversation conversation;
		// turns the character wants the conversation to last, rolled when it
		// enters
		u32 turnBudget;
		// when the character must have taken its place in the group
		CalendarTimestamp placeDeadline;
		// until when the character stays out of its place, after making way
		CalendarTimestamp yieldUntil;
	};

	// takes the character out of its conversation
	auto character_conversation_exit(
		entt::registry & registry,
		entt::entity const character
	) -> void;

	// returns true if the character has the time to talk
	[[nodiscard]]
	auto character_conversation_free(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	struct CharactersConversationInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// has both, who are free, talk with each other from the timestamp on
	// returns false when there is no room for it
	[[nodiscard]]
	auto character_conversation_pair_start(
		CharactersConversationInfo const & conversationInfo,
		entt::entity const first,
		entt::entity const second,
		CalendarTimestamp const firstTurnDue
	) -> bool;

	// free characters may greet a free character they see, or ask to join the
	// conversation of one they see talking
	auto characters_conversation_start(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// turns last tick's greetings into new conversations or joined ones
	auto characters_conversation_form(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// walks every participant to its place in the group
	auto characters_conversation_gather(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// moves characters out of space reserved by conversations they aren't in
	auto characters_conversation_make_room(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// lets the speaker of every conversation take its turn
	auto characters_conversation_turn(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// takes characters out of conversations they're done with
	auto characters_conversation_end(
		CharactersConversationInfo const & conversationInfo
	) -> void;

	// adds the conversation systems to the schedule
	auto characters_conversation_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
