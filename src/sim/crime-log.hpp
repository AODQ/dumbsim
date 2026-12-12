#pragma once

#include <sim/calendar.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

// -----------------------------------------------------------------------------
// -- crime log
// -----------------------------------------------------------------------------
// every step of every crime, as it really happened

namespace csim
{
	enum struct CrimeStep : u8 {
		// -- finding a house
		Tailing,
		LostThem,
		LearnedAddress,

		// -- learning about it
		WatchingHouse,
		LearnedSomething,
		PeekedIn,
		AskedAround,

		// -- robbing it
		PickedTime,
		TriedDoor,
		PickedLock,
		BackedOff,
		BrokeIn,
		// took something from a store
		Stole,
		GotAway,
		// couldn't go on with the plan
		Panicked,
		GaveUp,

		// -- what came of it
		SeenActingOddly,
		Caught,
		Discovered,
		Accused,
	};

	static constexpr u32 skCrimeStepCount = 20u;

	struct CrimeLogEntry {
		CrimeStep step;
		entt::entity who;
		// whoever it was done to, if anyone
		entt::entity about;
		CalendarTimestamp timestamp;
	};

	auto crime_log_add(CrimeLogEntry const & entry) -> void;

	// in the order they happened
	[[nodiscard]]
	auto crime_log() -> srat::slice<CrimeLogEntry const>;

	auto crime_log_clear() -> void;
}
