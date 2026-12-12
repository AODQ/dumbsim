#pragma once

#include <sim/executor.hpp>
#include <sim/schedule.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- character perception
// -----------------------------------------------------------------------------
// what each character can currently see

namespace csim
{
	// returns true if someone turned that way has the offset in front or beside
	//   them, rather than behind their back
	// those who aren't turned any way have everything in front
	[[nodiscard]]
	auto character_perception_ahead(
		i32v2 const facing,
		i32v2 const offset
	) -> bool;

	// sight distance, in tiles
	static constexpr i32 skCharacterSightRadius = 12;

	// returns how far the character sees, in tiles, less while on the phone
	[[nodiscard]]
	auto character_perception_sight_radius(
		entt::registry const & registry,
		entt::entity const character
	) -> i32;

	struct CharacterComponentPerception {
		// returns true if the character is currently visible
		[[nodiscard]]
		auto sees(entt::entity const character) const -> bool;

		// visible characters, ordered by id
		[[nodiscard]]
		auto visibleCharacters() const -> srat::slice<entt::entity const>;

		// replaces the visible characters
		auto assignVisibleCharacters(
			std::vector<entt::entity> && characters
		) -> void;

	private:
		std::vector<entt::entity> implVisible;
	};

	struct CharactersPerceiveInfo {
		entt::registry & registry;
		Executor executor;
	};

	// updates what every character with perception can see
	auto characters_perceive(
		CharactersPerceiveInfo const & perceiveInfo
	) -> void;

	// adds the perception systems to the schedule
	auto characters_perception_schedule_add(Schedule const schedule) -> void;
}
