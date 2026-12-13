#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/conversation.hpp>
#include <sim/memory-persona.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- character question
// -----------------------------------------------------------------------------
// asking each other things, answering truthfully or not, and telling which

namespace csim
{
	// returns true if the character would tell the other about the topic
	[[nodiscard]]
	auto character_question_open(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other,
		MemoryTopic const topic,
		// when directly asked, which is hard to get out of
		bool const asked
	) -> bool;

	// returns a question for the speaker to ask someone there instead of small
	//   talk, if it has any
	[[nodiscard]]
	auto character_question_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<ConversationQuestion>;

	// returns somewhere the speaker was, to bring up by itself instead of
	//   small talk, if there is anyone it would tell
	[[nodiscard]]
	auto character_account_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<CommunicationContent>;

	// returns what whoever was asked says
	[[nodiscard]]
	auto character_question_answer(
		entt::registry const & registry,
		ConversationQuestion const & question
	) -> CommunicationContent;

	// someone the one asked knows by name, and how it remembers them looking
	struct CharacterLooksLike {
		CharacterName name;
		CharacterTraits looks;
	};

	// returns who the character knows that looks like that, best first, at
	//   most a few; nullopt if it won't say to the asker. Anyone may ask
	[[nodiscard]]
	auto character_question_looks_like(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const asker,
		CharacterTraits const & looks
	) -> std::optional<std::vector<CharacterLooksLike>>;

	// what the one asked remembers of someone it saw who fit a description
	struct CharacterSeenLike {
		// as best it can describe them, nothing if it saw nobody like that
		CharacterTraits looks;
		// how sure it is of the looks, out of 100
		u8 confidence;
		// who it took them for, if it knew them
		std::optional<CharacterName> name;
		CalendarTimestamp at;
	};

	// returns whether the character saw someone who looks like that at the
	//   site around the time; nullopt if it won't say to the asker. Anyone
	//   may ask
	[[nodiscard]]
	auto character_question_seen_like(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const asker,
		CharacterTraits const & looks,
		WorldSite const site,
		CalendarTimestamp const at
	) -> std::optional<CharacterSeenLike>;

	// returns what whoever asked has to say to an answer, if it feels anything
	//   about it
	[[nodiscard]]
	auto character_question_reply(
		entt::registry const & registry,
		ConversationQuestion const & answer
	) -> std::optional<CommunicationContent>;

	struct CharacterQuestionHearInfo {
		entt::registry & registry;
		entt::entity listener;
		// who the listener takes the speaker to be
		MemoryPersona speaker;
		SpeechAction const & action;
		// knows what was asked
		bool heardQuestion;
	};

	// lets the listener take in an answer, and whether it is true
	auto character_question_hear(
		CharacterQuestionHearInfo const & hearInfo
	) -> void;

	// lets the speaker remember what it said itself
	auto character_question_said(
		entt::registry & registry,
		entt::entity const speaker,
		SpeechAction const & action
	) -> void;

	// makes lies that were seen through something to remember, and to be mad
	//   about
	auto characters_question_schedule_add(Schedule const schedule) -> void;
}
