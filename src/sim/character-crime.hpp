#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-traits.hpp>
#include <sim/conversation.hpp>
#include <sim/house-belief.hpp>
#include <sim/household.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>
#include <sim/sampler.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- crime
// -----------------------------------------------------------------------------
// burglaries, as they really happened

namespace csim
{
	enum struct CrimeStatus : u8 {
		Planned,
		Underway,
		// got away with it
		Done,
		// caught in the act, with nothing taken
		Interrupted,
		GivenUp,
	};

	struct Crime {
		entt::entity thief;
		// whoever of the household it is about
		entt::entity victim;
		Household household;
		WorldSite home;
		CrimeStatus status;
		CalendarTimestamp planned;
		CalendarTimestamp started;
		CalendarTimestamp ended;
		// whoever walked in, if anyone
		entt::entity caughtBy;
		// how it is remembered, once anyone knows
		MemoryEvent event;
	};

	// every crime, in the order they were planned
	[[nodiscard]]
	auto crimes() -> srat::slice<Crime const>;

	// forgets every crime
	auto crimes_clear() -> void;
}

// -----------------------------------------------------------------------------
// -- character crime
// -----------------------------------------------------------------------------

namespace csim
{
	// how far from honest someone is, in thousandths of a percent
	struct CharacterComponentInclination {
		// what it comes back to
		i32 rest { 0 };
		i32 level { 0 };
	};

	// returns an inclination, honest for most
	[[nodiscard]]
	auto character_inclination_sample(
		CharacterPersonality const & personality,
		SampleStream & stream
	) -> CharacterComponentInclination;

	// returns how far from honest the character is, from 0 to 100
	[[nodiscard]]
	auto character_inclination(
		entt::registry const & registry,
		entt::entity const character
	) -> i32;

	// makes the character more or less honest, in percent
	auto character_inclination_shift(
		entt::registry & registry,
		entt::entity const character,
		i32 const change
	) -> void;

	enum struct BurglarStage : u8 {
		None,
		// following someone to learn where they live
		Tailing,
		// learning when they are out
		Casing,
		// with a time in mind
		Set,
		Robbing,
		// on the way home
		Leaving,
	};

	// someone in view of the house
	struct CasingInView {
		entt::entity entity;
		ZonePosition position;
	};

	struct CharacterComponentBurglar {
		BurglarStage stage { BurglarStage::None };
		entt::entity target { entt::null };
		// index into the crimes, once casing
		u32 crime { 0u };
		CalendarTimestamp since {};
		// when it means to be there
		CalendarTimestamp slot {};
		// doesn't go after anyone new until then
		CalendarTimestamp restUntil {};

		// -- what it knows
		HouseBelief belief {};
		// visits to the house so far, and when to plan the next
		u32 visits { 0u };
		CalendarTimestamp nextVisit {};
		// standing about the house right now
		bool lurking { false };
		// waiting at the door for a chance to go in
		bool atDoor { false };
		// one last look, at the slot
		bool finalLook { false };
		CalendarTimestamp nextLook {};
		bool peeked { false };
		// ticks of the visit, those in a row with the door in view, and everyone
		//   in view at the last
		u32 watched { 0u };
		u32 staring { 0u };
		std::vector<CasingInView> view {};

		// -- getting away
		CalendarTimestamp leavesUntil {};
		u32 tries { 0u };
		// walking speed otherwise
		u32 speed { 0u };
	};

	// someone seen about a house that was broken into, as far as the witness
	//   could tell
	struct CrimeNotice {
		u32 crime;
		// who it really was, only for telling notices apart and debugging
		entt::entity entity;
		std::optional<CharacterName> name;
		CharacterTraits traits;
		// in the house, rather than only close to it
		bool inside;
		CalendarTimestamp timestamp;
	};

	struct CharacterComponentWitness {
		std::vector<CrimeNotice> notices;
	};

	// something a victim was told
	struct CrimeClue {
		std::optional<CharacterName> name;
		CharacterTraits traits;
		u32 weight;
		entt::entity teller;
		CalendarTimestamp timestamp;
	};

	struct CrimeInvestigation {
		u32 crime;
		WorldSite home;
		CalendarTimestamp noticed;
		std::vector<CrimeClue> clues;
		// already asked about it
		std::vector<entt::entity> asked;
		// who it believes did it, once it made up its mind
		entt::entity accused;
	};

	struct CharacterComponentInvestigation {
		std::vector<CrimeInvestigation> cases;
	};

	struct CrimeSuspect {
		MemoryPersona persona;
		i32 score;
	};

	// returns who the character suspects, most of all first
	[[nodiscard]]
	auto crime_suspects(
		entt::registry const & registry,
		entt::entity const character,
		CrimeInvestigation const & investigation
	) -> std::vector<CrimeSuspect>;

	// has the thief plan to break into a home, believing the victim to live
	//   there
	// returns false if it can't
	auto crime_plan(
		entt::registry & registry,
		entt::entity const thief,
		entt::entity const victim,
		WorldSite const home,
		CalendarTimestamp const now
	) -> bool;

	// returns whoever the character would break in on, or entt::null
	[[nodiscard]]
	auto crime_victim_pick(
		entt::registry const & registry,
		entt::entity const character
	) -> entt::entity;

	// returns a question for a victim to ask someone there about its case
	[[nodiscard]]
	auto character_crime_question_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<ConversationQuestion>;

	// returns what whoever was asked has seen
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

	// lets victims take in what others saw
	auto character_crime_hear(
		CharacterCrimeHearInfo const & hearInfo
	) -> void;

	// lets a victim remember who it asked
	auto character_crime_said(
		entt::registry & registry,
		entt::entity const speaker,
		SpeechAction const & action
	) -> void;

	// adds the crime system to the schedule
	auto characters_crime_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
