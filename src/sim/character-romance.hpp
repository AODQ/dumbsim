#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-persona.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character romance
// -----------------------------------------------------------------------------
// who could fall for whom, and how easily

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
}
