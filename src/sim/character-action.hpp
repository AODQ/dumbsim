#pragma once

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character action
// -----------------------------------------------------------------------------
// everything a character is doing at the moment, which can be more than one
//   thing at once, such as working while texting

namespace csim
{
	enum struct CharacterActionKind : u8 {
		// -- from its activity
		Eating,
		Shopping,
		Working,
		Sleeping,
		PassedOut,
		Robbing,
		// -- from a crime it is up to
		Tailing,
		Casing,
		LookingAround,
		Peeking,
		TryingDoor,
		PickingLock,
		// -- on top of anything else
		Texting,
	};

	static constexpr u32 skCharacterActionsMax = 2u;

	// the actions under way, the main one first
	struct CharacterActions {
		srat::array<CharacterActionKind, skCharacterActionsMax> kinds {};
		u32 count { 0u };

		[[nodiscard]]
		auto items() const -> srat::slice<CharacterActionKind const>
		{
			if (count == 0u) { return {}; }
			return { kinds.ptr(), count };
		}
	};

	// returns what the character is doing, from its activity or else the step
	//   of a crime it is on, then whether it is on its phone
	[[nodiscard]]
	auto character_actions(
		entt::registry const & registry,
		entt::entity const character
	) -> CharacterActions;
}
