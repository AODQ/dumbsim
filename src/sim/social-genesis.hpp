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
// without history it says nothing of how things got this way; with it, only
//   households are made up, and years of people meeting, flirting, courting,
//   cheating, gossiping and falling out are played out week by week by the
//   same rules the world runs by, all of it written in the lore, and long
//   past by the time the world begins

namespace csim
{
	struct SocialGenesisInfo {
		entt::registry & registry;
		u64 worldSeed;
		// only members that are people take part
		srat::slice<Household const> households;
		CalendarTimestamp timestamp;
		// years of history to play out first, coarsely, by the same rules as
		//   the world runs by, or none to make everything up as it is
		u32 historyYears { 0u };
	};

	// makes the bonds between everyone in the households, and what they feel
	//   and believe about them
	auto social_genesis(SocialGenesisInfo const & genesisInfo) -> void;

	// the same, played out a little at a time, such as a little each frame
	struct SocialGenesisRun;

	[[nodiscard]]
	auto social_genesis_begin(
		SocialGenesisInfo const & genesisInfo
	) -> SocialGenesisRun *;

	// plays out about the given time of it, at least a little, returns true
	//   once all of it is
	auto social_genesis_step(
		SocialGenesisRun & run,
		f64 const milliseconds
	) -> bool;

	// how much of it has been played out, from zero to one
	[[nodiscard]]
	auto social_genesis_progress(SocialGenesisRun const & run) -> f32;

	// frees the run, done or not; stopped early, what was made stays
	auto social_genesis_end(SocialGenesisRun * const run) -> void;
}
