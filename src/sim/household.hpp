#pragma once

#include <sim/calendar.hpp>
#include <sim/comms.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- household
// -----------------------------------------------------------------------------
// people living together, sharing a home, a group chat and a food supply

namespace csim
{
	struct Household { u64 id; };

	// least food any household has room for
	static constexpr u32 skHouseholdFoodMax = 10u;

	struct HouseholdCreateInfo {
		// copied
		char const * name;
		WorldSite home;
		CommsChannel channel;
		u32 food;
	};

	[[nodiscard]]
	auto household_create(
		HouseholdCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Household;

	auto household_destroy(Household const household) -> void;

	[[nodiscard]]
	auto household_valid(Household const household) -> bool;

	// every live household, in creation order
	[[nodiscard]]
	auto households() -> srat::slice<Household const>;

	[[nodiscard]]
	auto household_name(Household const household) -> std::string_view;

	[[nodiscard]]
	auto household_home(Household const household) -> WorldSite;

	// returns the area of the home members go to, the first one of the site
	[[nodiscard]]
	auto household_home_area(Household const household) -> ZoneRegion;

	// returns the area of the home members sleep in
	[[nodiscard]]
	auto household_bed_area(Household const household) -> ZoneRegion;

	[[nodiscard]]
	auto household_channel(Household const household) -> CommsChannel;
}

// -----------------------------------------------------------------------------
// -- household members
// -----------------------------------------------------------------------------

namespace csim
{
	auto household_member_add(
		Household const household,
		entt::entity const member
	) -> void;

	// in joining order
	[[nodiscard]]
	auto household_members(
		Household const household
	) -> srat::slice<entt::entity const>;

	// the member organizing the household today, or null before one is chosen
	[[nodiscard]]
	auto household_leader(Household const household) -> entt::entity;
}

// -----------------------------------------------------------------------------
// -- household food
// -----------------------------------------------------------------------------

namespace csim
{
	[[nodiscard]]
	auto household_food(Household const household) -> u32;

	// returns how much food there is room for, more the more members
	[[nodiscard]]
	auto household_food_max(Household const household) -> u32;

	// stores as much as fits, returns how much was stored
	auto household_food_store(
		Household const household,
		u32 const count
	) -> u32;

	// takes one food, returns false when there is none
	[[nodiscard]]
	auto household_food_take(Household const household) -> bool;
}

// -----------------------------------------------------------------------------
// -- household leader
// -----------------------------------------------------------------------------

namespace csim
{
	struct HouseholdsLeaderChooseInfo {
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// chooses a new leader for every household each day
	auto households_leader_choose(
		HouseholdsLeaderChooseInfo const & chooseInfo
	) -> void;

	// adds the leader system to the schedule
	auto households_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
