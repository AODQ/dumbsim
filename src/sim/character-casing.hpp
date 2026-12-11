#pragma once

#include <sim/calendar.hpp>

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
		// nobody ought to be up and about there
		bool sure;
	};

	// returns the best time to break in, if any
	[[nodiscard]]
	auto casing_slot_find(
		CharacterCasingInfo const & info
	) -> std::optional<CasingSlot>;

	// returns true if nobody ought to be home right now
	[[nodiscard]]
	auto casing_empty_now(CharacterCasingInfo const & info) -> bool;

	// goes to look at the house one last time, some time from the timestamp
	// returns false if it has something better to do
	[[nodiscard]]
	auto casing_final_look(
		CharacterCasingInfo const & info,
		CalendarTimestamp const at
	) -> bool;

	// drops any visits it planned
	auto casing_visits_drop(CharacterCasingInfo const & info) -> void;
}
