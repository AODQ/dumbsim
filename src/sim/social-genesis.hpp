#pragma once

#include <sim/calendar.hpp>
#include <sim/household.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- social genesis
// -----------------------------------------------------------------------------
// who everyone already is to each other when the world begins: couples and
//   their grown children at home, siblings, friends and enemies about town,
//   people seeing each other, exes, and the odd affair
//
// family, friends and lovers have each other's contact
//
// everyone involved gets feelings to match, and believes what it would know of
//   it: households know their own, friends know each other's romances, and an
//   affair is known to the two of them and perhaps one confidant
//
// it says nothing of how things got this way, which a history pass may tell

namespace csim
{
	struct SocialGenesisInfo {
		entt::registry & registry;
		u64 worldSeed;
		// only members that are people take part
		srat::slice<Household const> households;
		CalendarTimestamp timestamp;
	};

	// makes the bonds between everyone in the households, and what they feel
	//   and believe about them
	auto social_genesis(SocialGenesisInfo const & genesisInfo) -> void;
}
