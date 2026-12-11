#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-persona.hpp>
#include <sim/memory-report.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- character gossip
// -----------------------------------------------------------------------------
// passing on what was seen or heard about

namespace csim
{
	struct CharacterGossipPickInfo {
		entt::registry const & registry;
		entt::entity speaker;
		// everyone in the conversation, the speaker included
		srat::slice<entt::entity const> participants;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// someone in the conversation already asked for rumors
		bool rumorAsked { false };
	};

	// returns something more about whoever was just talked about, if the speaker
	//   feels like it and knows anything
	[[nodiscard]]
	auto character_gossip_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<MemoryReport>;

	// returns the most interesting thing the speaker could tell when asked for
	//   rumors, if anything is interesting enough
	[[nodiscard]]
	auto character_rumor_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<MemoryReport>;

	struct CharacterOpinion {
		// about the first person's feelings for the second
		MemoryReport about;
		CommunicationOpinion opinion;
	};

	// returns what the speaker thinks of someone, or believes someone else to
	//   think, to say instead of small talk if it feels like it
	[[nodiscard]]
	auto character_opinion_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<CharacterOpinion>;

	// returns who the speaker apologizes to for an earlier argument instead of
	//   small talk, or entt::null
	[[nodiscard]]
	auto character_apology_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> entt::entity;

	struct CharacterGossipHearInfo {
		entt::registry & registry;
		entt::entity listener;
		// who the listener takes the speaker to be
		MemoryPersona speaker;
		SpeechAction const & action;
	};

	// lets the listener take in what it was told
	auto character_gossip_hear(
		CharacterGossipHearInfo const & hearInfo
	) -> void;
}
