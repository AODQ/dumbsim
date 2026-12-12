#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>

// -----------------------------------------------------------------------------
// -- crosswalk
// -----------------------------------------------------------------------------
// a part of the road that traffic and people on foot take turns on

namespace csim
{
	struct Crosswalk {
		u64 id;

		auto operator<=>(Crosswalk const &) const = default;
	};

	struct CrosswalkCreateInfo {
		Zone zone;
		i32bbox2 bounds;
	};

	[[nodiscard]]
	auto crosswalk_create(
		CrosswalkCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Crosswalk;

	auto crosswalk_destroy(Crosswalk const crosswalk) -> void;

	// every live crosswalk, in creation order
	[[nodiscard]]
	auto crosswalks() -> srat::slice<Crosswalk const>;

	[[nodiscard]]
	auto crosswalk_info(
		Crosswalk const crosswalk
	) -> CrosswalkCreateInfo const &;

	// returns the crosswalk the position is on, if any
	[[nodiscard]]
	auto crosswalk_at(
		ZonePosition const & position
	) -> std::optional<Crosswalk>;

	// returns true if nobody stands on it
	[[nodiscard]]
	auto crosswalk_clear(Crosswalk const crosswalk) -> bool;
}

// -----------------------------------------------------------------------------
// -- crosswalk lock
// -----------------------------------------------------------------------------
// while locked nobody may walk onto it, so that traffic can pass once it is
//   clear

namespace csim
{
	// locks it for the vehicle with the id, returns true if it now has it
	// one held too long without clearing is let go, and stays open a while
	auto crosswalk_lock(
		Crosswalk const crosswalk,
		u64 const vehicle,
		CalendarTimestamp const timestamp
	) -> bool;

	// lets go of it if the vehicle has it, it then stays open a while
	auto crosswalk_unlock(
		Crosswalk const crosswalk,
		u64 const vehicle,
		CalendarTimestamp const timestamp
	) -> void;

	// lets go of it if the vehicle has it, without keeping it open, for one
	//   that took it but can't go on yet
	auto crosswalk_lock_return(
		Crosswalk const crosswalk,
		u64 const vehicle
	) -> void;

	[[nodiscard]]
	auto crosswalk_locked(Crosswalk const crosswalk) -> bool;

	// returns true if walking between the neighbouring tiles would enter a
	//   locked crosswalk
	[[nodiscard]]
	auto crosswalk_step_waits(
		ZonePosition const & from,
		ZonePosition const & to
	) -> bool;
}
