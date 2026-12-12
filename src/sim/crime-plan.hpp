#pragma once

#include <sim/calendar.hpp>
#include <sim/house-belief.hpp>

#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- crime plan
// -----------------------------------------------------------------------------
// what a thief means to do, step by step, and what it does when a step fails

namespace csim
{
	enum struct CrimePlanStepKind : u8 {
		// following someone home, or asking around, to learn where they live
		FindHome,
		// keeping an eye on the house until it is sure enough of a time
		Case,
		// picking a time and going there
		Approach,
		// making sure nobody is about
		LookAround,
		// peering in through the door for anyone up
		Peek,
		TryDoor,
		PickLock,
		Enter,
		// taking what there is
		Take,
		Leave,
	};

	// where a step leads, past the last step
	static constexpr u8 skCrimePlanDone = 254u;
	// giving up in a panic
	static constexpr u8 skCrimePlanAbandon = 255u;

	struct CrimePlanStep {
		CrimePlanStepKind kind;
		// the step after it works, and after it doesn't
		u8 next;
		u8 otherwise;
		// sure the thief has to be of getting away with it to take the step,
		//   out of 100
		u8 confidence;
	};

	struct CrimePlan {
		std::vector<CrimePlanStep> steps;
		// index of the step under way, or one of skCrimePlanDone and
		//   skCrimePlanAbandon
		u8 current { skCrimePlanDone };
		// sure it has to be to go ahead at all, out of 100
		u8 needed { 100u };
		CalendarTimestamp since {};
		// ticks into the step
		u32 ticks { 0u };
	};

	enum struct CrimePlanTarget : u8 {
		// someone's home, to be found first
		Home,
		// a home right here
		HouseAtHand,
		// a store, in plain sight
		Store,
		// a parcel left outside someone's door
		Parcel,
	};

	struct CrimePlanMakeInfo {
		CrimePlanTarget target;
		// from 0 to 100
		u32 cautiousness;
		u32 inclination;
	};

	// returns the plan someone like that would make
	[[nodiscard]]
	auto crime_plan_make(CrimePlanMakeInfo const & makeInfo) -> CrimePlan;

	// returns the step under way, or nullptr once the plan is over
	[[nodiscard]]
	auto crime_plan_step(CrimePlan const & plan) -> CrimePlanStep const *;

	// returns true if the plan has a step of the kind
	[[nodiscard]]
	auto crime_plan_has(
		CrimePlan const & plan,
		CrimePlanStepKind const kind
	) -> bool;

	// goes on to the next step, or the one for when this one failed, skipping
	//   steps the thief isn't sure enough for
	auto crime_plan_advance(
		CrimePlan & plan,
		bool const worked,
		u32 const confidence,
		CalendarTimestamp const now
	) -> void;

	// returns how sure the thief is of nobody being up in the house at the
	//   time, out of 100
	[[nodiscard]]
	auto crime_plan_confidence(
		HouseBelief const & belief,
		CalendarTimestamp const at
	) -> u32;
}
