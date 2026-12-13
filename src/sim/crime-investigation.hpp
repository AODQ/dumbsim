#pragma once

#include <sim/calendar.hpp>
#include <sim/character-name.hpp>
#include <sim/character-traits.hpp>
#include <sim/crime.hpp>
#include <sim/memory-persona.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- crime investigation
// -----------------------------------------------------------------------------
// what witnesses saw, and victims working out who did it

namespace csim
{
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
		// made out the face, rather than taking them for whoever they looked
		//   like, and how well the witness knows who it took them for, out of
		//   100
		bool faceSeen { false };
		u8 familiarity { 0u };
		// caught up to something, rather than only being about
		bool suspicious { false };
		// when it was last seen, against timestamp for when first: how long
		//   it was about
		CalendarTimestamp last {};
	};

	// returns how long the one noticed was about for
	[[nodiscard]]
	auto crime_notice_about(CrimeNotice const & notice) -> CalendarDuration;

	// returns true if the notice is worth telling the police about: someone
	//   up to something, inside, or about for a while rather than passing by
	[[nodiscard]]
	auto crime_notice_telling(CrimeNotice const & notice) -> bool;

	// returns how telling a notice is: up to something, then inside, then
	//   about for longest, then known by name, then made out in most detail
	[[nodiscard]]
	auto crime_notice_worth(CrimeNotice const & notice) -> u64;

	// someone asked about someone else's home
	struct CrimeAsked {
		entt::entity asker;
		entt::entity about;
		CalendarTimestamp timestamp;
	};

	struct CharacterComponentWitness {
		std::vector<CrimeNotice> notices;
		std::vector<CrimeAsked> asked {};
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

	// returns true if the case is still being looked into
	[[nodiscard]]
	auto crime_investigation_open(
		CrimeInvestigation const & investigation,
		CalendarTimestamp const now
	) -> bool;

	// lets someone living there know that it was broken into
	auto crime_discover(
		entt::registry & registry,
		entt::entity const character,
		u32 const crime,
		CalendarTimestamp const now
	) -> void;

	// lets everyone around remember who they see about the house
	auto crime_witnesses_notice(
		entt::registry & registry,
		entt::entity const thief,
		u32 const crime,
		CalendarTimestamp const now
	) -> void;

	// lets people find out about what happened while they were away, and think
	//   about who did it
	auto characters_investigation_update(
		entt::registry & registry,
		CalendarTimestamp const now
	) -> void;
}
