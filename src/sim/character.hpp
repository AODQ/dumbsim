#pragma once

#include <sim/executor.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>
#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- character components
// -----------------------------------------------------------------------------

namespace csim
{
	// base walking speed of a character in units per tick
	static constexpr u32 skCharacterWalkSpeed = 19u;

	struct CharacterComponentPosition {
		ZonePosition value;
	};

	// character path
	struct CharacterComponentPath {
		std::vector<ZonePosition> steps;
		// index of the next step to take
		u32 cursor;
	};

	struct CharacterComponentMovement {
		// movement progress gained per tick, in path cost units
		u32 speed;
		// progress built up towards the next step
		u32 progress;
		// consecutive ticks the next step was ready but blocked
		u32 blockedTicks;
	};

	// the step an character is ready to take this tick
	struct CharacterComponentIntent {
		ZonePosition next;
		bool ready;
	};
}

// -----------------------------------------------------------------------------
// -- character
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharacterCreateInfo {
		ZonePosition position;
		u32 speed;
	};

	// creates a character occupying its position, which must be unoccupied
	[[nodiscard]]
	auto character_create(
		entt::registry & registry,
		CharacterCreateInfo const & createInfo
	) -> entt::entity;

	// removes the character and frees the tile it occupies
	auto character_destroy(
		entt::registry & registry,
		entt::entity const character
	) -> void;

	// replaces the character's path, the first step must be next to its
	// position
	auto character_path_set(
		entt::registry & registry,
		entt::entity const character,
		srat::slice<ZonePosition const> const steps
	) -> void;

	// returns the occupant a character is stored as
	[[nodiscard]]
	auto character_occupant(entt::entity const character) -> Occupant;

	struct CharacterTravelToRegionInfo {
		entt::registry & registry;
		entt::entity character;
		ZoneRegion region;
		PathScratch scratch;
		// REVIEW picks which free tile of the region to travel to
		SampleStream & stream;
	};

	// REVIEW sends the character to a free tile of the region, unless it is
	// REVIEW already inside or travelling there, returns false if no free tile
	// REVIEW or route was found
	auto character_travel_to_region(
		CharacterTravelToRegionInfo const & travelInfo
	) -> bool;
}

// -----------------------------------------------------------------------------
// -- character movement
// -----------------------------------------------------------------------------

namespace csim
{
	// builds up movement progress and marks characters ready to take their
	// next step
	auto characters_move_intent(
		entt::registry & registry,
		Executor const executor
	) -> void;

	// moves every ready character whose next tile is free or being swapped
	// with the character standing on it, the rest wait
	auto characters_move_resolve(entt::registry & registry) -> void;

	// adds the character movement systems to the schedule
	auto characters_schedule_add(Schedule const schedule) -> void;
}

// -----------------------------------------------------------------------------
// -- character state
// -----------------------------------------------------------------------------

namespace csim
{
	// returns a hash of every character's simulation state
	[[nodiscard]]
	auto characters_state_hash(entt::registry const & registry) -> u64;
}
