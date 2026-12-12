#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- character casing
// -----------------------------------------------------------------------------
// thieves finding out where people live, and when they are home

namespace csim
{
	struct CharacterCasingInfo {
		entt::registry & registry;
		// has a CharacterComponentBurglar
		entt::entity thief;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// -- tailing

	// returns someone in sight worth following home, or entt::null
	[[nodiscard]]
	auto casing_target_pick(CharacterCasingInfo const & info) -> entt::entity;

	// drops everything to go after the target
	auto casing_tail_start(
		CharacterCasingInfo const & info,
		entt::entity const target
	) -> void;

	enum struct CasingTail : u8 {
		Following,
		Lost,
		// saw them go into a home
		FoundHome,
	};

	// the home found ends up in the thief's belief
	[[nodiscard]]
	auto casing_tail_update(CharacterCasingInfo const & info) -> CasingTail;

	// -- casing

	// visits the house, and takes in who comes and goes
	auto casing_watch_update(CharacterCasingInfo const & info) -> void;

	struct CasingSlot {
		CalendarTimestamp at;
		// how sure it is of nobody being up, out of 100
		u32 confidence;
	};

	// returns the first time it is sure enough of to break in, or the one it
	//   is the most sure of when there is none
	[[nodiscard]]
	auto casing_slot_find(
		CharacterCasingInfo const & info,
		u32 const needed
	) -> std::optional<CasingSlot>;

	// people in the house it sees
	struct CasingSeen {
		u32 anyone;
		// awake
		u32 up;
	};

	// returns who it sees in the house looking in from the tile, taking in
	//   whether they are home and asleep
	[[nodiscard]]
	auto casing_look_in(
		CharacterCasingInfo const & info,
		ZonePosition const & from
	) -> CasingSeen;

	// returns true if nobody ought to be home right now
	[[nodiscard]]
	auto casing_empty_now(CharacterCasingInfo const & info) -> bool;

	// drops any visits it planned
	auto casing_visits_drop(CharacterCasingInfo const & info) -> void;
}
