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
		// no new route is looked for before this, after not finding one
		CalendarTimestamp retryAt {};
	};

	struct CharacterComponentMovement {
		// movement progress gained per tick, in path cost units
		u32 speed;
		// progress built up towards the next step
		u32 progress;
		// consecutive ticks the next step was ready but blocked
		u32 blockedTicks;
		// until when it counts as having backed up for someone already
		CalendarTimestamp backedUntil {};
		// who it lets trade places with it, or entt::null
		entt::entity tradeWith { entt::null };
	};

	// everywhere the character was during the last tick, from where it started
	//   the tick to where it is now
	struct CharacterComponentTrail {
		std::vector<ZonePosition> positions;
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

	// puts the character onto a free tile anywhere, where it stands still
	auto character_place(
		entt::registry & registry,
		entt::entity const character,
		ZonePosition const & position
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

	// returns true on the few ticks the character looks for a route to the
	//   region, or if it needs none, so that crowds don't all look at once
	[[nodiscard]]
	auto character_travel_due(
		entt::registry const & registry,
		entt::entity const character,
		ZoneRegion const region,
		CalendarTimestamp const timestamp
	) -> bool;

	struct CharacterTravelToRegionInfo {
		entt::registry & registry;
		entt::entity character;
		ZoneRegion region;
		PathScratch scratch;
		// picks the free tile to travel to
		SampleStream & stream;
		CalendarTimestamp timestamp;
		// cuts across other people's lawns, as when fleeing
		bool trespass { false };
	};

	// travels the character to a free tile of the region, unless already
	//   inside or travelling there, riding part of the way if that is quicker
	// returns false when no free tile or route exists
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

	// ticks a blocked character waits between asking the blocker to make way
	static constexpr u32 skCharacterMakeWayInterval = 5u;

	struct CharactersMoveResolveInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
	};

	// moves every ready character whose next tile is free or being swapped
	// with the character standing on it, the rest wait
	// characters blocked by someone standing still ask them to make way
	auto characters_move_resolve(
		CharactersMoveResolveInfo const & resolveInfo
	) -> void;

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
