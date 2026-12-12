#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/memory-persona.hpp>
#include <sim/schedule.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentRomance, CharacterComponentMemory and bonds, only while
//   settling flirts, which runs alone
// reads
//   SpeechAction, CharacterComponentHearing, CharacterComponentMemory,
//   CharacterComponentPersonality, CharacterComponentConversation

// -----------------------------------------------------------------------------
// -- character romance
// -----------------------------------------------------------------------------
// who could fall for whom, and how easily, and flirting with them
//
// a flirt is said in conversation to someone the speaker fancies, who flirts
//   back if it fancies them too and spurns them otherwise, which is held back
//   by being committed to someone else, the more so the more loyal, and never
//   done in front of a partner

namespace csim
{
	struct CharacterComponentMemory;

	// chemistry is at most this, either way
	static constexpr i32 skCharacterChemistryMax = 40;

	// returns true if the one could ever be attracted to the other, which for
	//   now is anyone of the other sex
	[[nodiscard]]
	auto character_romance_possible(
		entt::registry const & registry,
		entt::entity const from,
		entt::entity const to
	) -> bool;

	// returns how attracted the one is to the other for no reason but who they
	//   are, which attraction settles back to, from -40 to 40
	// always the same, and not the same both ways
	// 0 when the one could never be attracted to the other
	[[nodiscard]]
	auto character_chemistry(
		entt::registry const & registry,
		entt::entity const from,
		entt::entity const to
	) -> i32;

	struct CharacterRomanceMeetInfo {
		entt::registry const & registry;
		entt::entity character;
		entt::entity other;
		// whoever the character takes the other to be
		MemoryPersona persona;
		CalendarTimestamp timestamp;
	};

	// lets the character feel the chemistry it has with someone it meets for
	//   the first time, which its attraction to them settles back to
	auto character_romance_meet(
		CharacterRomanceMeetInfo const & meetInfo,
		CharacterComponentMemory & memory
	) -> void;

	// the last flirt with someone
	struct CharacterFlirt {
		entt::entity who;
		CalendarTimestamp at;
		// flirted back
		bool returned;
	};

	struct CharacterComponentRomance {
		// with each person flirted with, the last time
		std::vector<CharacterFlirt> flirts;

		[[nodiscard]]
		auto flirt(entt::entity const other) const -> CharacterFlirt const *;

		auto flirtRecord(CharacterFlirt const & flirt) -> void;
	};

	// returns whom in the conversation the speaker flirts with, if it fancies
	//   anyone enough and feels like it, or entt::null
	[[nodiscard]]
	auto character_flirt_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> entt::entity;

	// returns how the character answers someone flirting with it, flirting
	//   back or spurning them
	[[nodiscard]]
	auto character_flirt_answer(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const flirter
	) -> CommunicationKind;

	struct CharactersRomanceInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
	};

	// lets everyone flirting on the last tick, and anyone who heard them
	//   flirt back, take in how it went
	auto characters_flirts_settle(
		CharactersRomanceInfo const & romanceInfo
	) -> void;

	// adds settling flirts to the schedule
	auto characters_romance_schedule_add(Schedule const schedule) -> void;
}
