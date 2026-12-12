#pragma once

#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/conversation.hpp>
#include <sim/memory-whereabouts.hpp>
#include <sim/speech.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- character crime talk
// -----------------------------------------------------------------------------
// asking about break-ins, and about where people live and when they are out

namespace csim
{
	// returns true if the topic is about a crime, which only crimes answer
	[[nodiscard]]
	auto character_crime_topic(MemoryTopic const topic) -> bool;

	// returns a question for a victim to ask someone there about its case, or
	//   for a thief about whoever it is after
	[[nodiscard]]
	auto character_crime_question_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<ConversationQuestion>;

	// returns what whoever was asked has seen, or knows
	[[nodiscard]]
	auto character_crime_answer(
		entt::registry const & registry,
		ConversationQuestion const & question
	) -> CommunicationContent;

	struct CharacterCrimeHearInfo {
		entt::registry & registry;
		entt::entity listener;
		SpeechAction const & action;
		// made out well enough to be of use
		bool clear;
	};

	// lets victims take in what others saw, and thieves what they were told
	auto character_crime_hear(
		CharacterCrimeHearInfo const & hearInfo
	) -> void;

	// lets the speaker remember who it asked
	auto character_crime_said(
		entt::registry & registry,
		entt::entity const speaker,
		SpeechAction const & action
	) -> void;
}
