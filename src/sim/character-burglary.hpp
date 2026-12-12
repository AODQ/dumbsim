#pragma once

#include <sim/calendar.hpp>
#include <sim/crime.hpp>
#include <sim/house-belief.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- character burglary
// -----------------------------------------------------------------------------
// thieves finding a home to rob, keeping an eye on it, and breaking in

namespace csim
{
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

		// -- asking around
		// someone lost, whose home it would still like to know
		entt::entity wanted { entt::null };
		CalendarTimestamp wantedUntil {};
		// where someone said they live
		std::optional<WorldSite> toldHome {};
		// questions asked, and those of them logged
		u32 asked { 0u };
		u32 askedLogged { 0u };
		CalendarTimestamp nextAsk {};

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

	// lets thieves go about it, and those with few scruples go after someone
	auto characters_burglary_update(
		ScheduleSystemContext const & context,
		u64 const worldSeed
	) -> void;
}
