#pragma once

#include <sim/calendar.hpp>
#include <sim/communication-content.hpp>
#include <sim/memory-event.hpp>
#include <sim/path.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <optional>
#include <source_location>

// -----------------------------------------------------------------------------
// -- conversation
// -----------------------------------------------------------------------------
// characters talking with each other in person, who enter and exit over the
//   conversation's lifetime and take turns speaking

namespace csim
{
	struct Conversation { u64 id; };

	enum struct ConversationKind : u8 {
		Talk,
		// between two participants, nobody else may join
		Argument,
	};

	// the space a conversation reserves
	struct ConversationFootprint {
		Zone zone;
		// inclusive
		i32bbox2 bounds;
	};

	struct ConversationCreateInfo {
		CalendarTimestamp timestamp;
		// when the first turn may begin
		CalendarTimestamp firstTurnDue;
		ConversationFootprint footprint;
	};

	[[nodiscard]]
	auto conversation_create(
		ConversationCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Conversation;

	auto conversation_destroy(Conversation const conversation) -> void;

	[[nodiscard]]
	auto conversation_valid(Conversation const conversation) -> bool;

	// every live conversation, in creation order
	[[nodiscard]]
	auto conversations_active() -> srat::slice<Conversation const>;

	[[nodiscard]]
	auto conversation_started(
		Conversation const conversation
	) -> CalendarTimestamp;

	// starts out as talk
	[[nodiscard]]
	auto conversation_kind(Conversation const conversation) -> ConversationKind;

	auto conversation_kind_set(
		Conversation const conversation,
		ConversationKind const kind
	) -> void;

	// the event an argument is remembered as, zero for anything else
	[[nodiscard]]
	auto conversation_event(Conversation const conversation) -> MemoryEvent;

	auto conversation_event_set(
		Conversation const conversation,
		MemoryEvent const event
	) -> void;

	[[nodiscard]]
	auto conversation_footprint(
		Conversation const conversation
	) -> ConversationFootprint;

	auto conversation_footprint_set(
		Conversation const conversation,
		ConversationFootprint const & footprint
	) -> void;

	// returns twice the middle of the footprint, exact for even sizes
	[[nodiscard]]
	auto conversation_center_doubled(
		Conversation const conversation
	) -> i32v2;
}

// -----------------------------------------------------------------------------
// -- conversation participants
// -----------------------------------------------------------------------------

namespace csim
{
	auto conversation_enter(
		Conversation const conversation,
		entt::entity const character
	) -> void;

	auto conversation_exit(
		Conversation const conversation,
		entt::entity const character
	) -> void;

	// in joining order
	[[nodiscard]]
	auto conversation_participants(
		Conversation const conversation
	) -> srat::slice<entt::entity const>;
}

// -----------------------------------------------------------------------------
// -- conversation questions
// -----------------------------------------------------------------------------
// whoever is asked something speaks next, and then whoever asked

namespace csim
{
	struct ConversationQuestion {
		entt::entity asker;
		entt::entity asked;
		CommunicationContent content;
	};

	// the question waiting for an answer, if any
	[[nodiscard]]
	auto conversation_question(
		Conversation const conversation
	) -> std::optional<ConversationQuestion>;

	// returns true if someone already asked for rumors
	[[nodiscard]]
	auto conversation_rumor_asked(Conversation const conversation) -> bool;

	auto conversation_rumor_asked_set(Conversation const conversation) -> void;

	auto conversation_question_set(
		Conversation const conversation,
		std::optional<ConversationQuestion> const & question
	) -> void;
}

// -----------------------------------------------------------------------------
// -- conversation turns
// -----------------------------------------------------------------------------
// participants speak in joining order

namespace csim
{
	// returns the participant whose turn it is
	[[nodiscard]]
	auto conversation_turn_speaker(
		Conversation const conversation
	) -> entt::entity;

	// passes the turn to the next participant, who may begin once the
	// current turn is over at `due`
	auto conversation_turn_advance(
		Conversation const conversation,
		CalendarTimestamp const due
	) -> void;

	// counts turns from zero again, starting with the participant at `due`
	auto conversation_turn_restart(
		Conversation const conversation,
		entt::entity const speaker,
		CalendarTimestamp const due
	) -> void;

	[[nodiscard]]
	auto conversation_turn_count(Conversation const conversation) -> u32;

	// returns when the next turn may begin
	[[nodiscard]]
	auto conversation_turn_due(
		Conversation const conversation
	) -> CalendarTimestamp;
}
