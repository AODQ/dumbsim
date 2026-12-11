#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/household.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character household
// -----------------------------------------------------------------------------
// characters eating at home and keeping their household stocked

namespace csim
{
	struct CharacterComponentHousehold {
		Household household;
	};

	struct CharacterComponentHunger {
		// when the character next gets hungry
		CalendarTimestamp hungryAt;
	};

	struct CharactersHouseholdUpkeepInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// sites food can be bought at
		srat::slice<WorldSite const> stores;
	};

	// lets every household's members eat, shop and stock their home
	auto characters_household_upkeep(
		CharactersHouseholdUpkeepInfo const & upkeepInfo
	) -> void;

	// adds the upkeep system to the schedule, the stores are copied
	auto characters_household_schedule_add(
		Schedule const schedule,
		u64 const worldSeed,
		srat::slice<WorldSite const> const stores
	) -> void;
}
