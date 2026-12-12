#pragma once

#include <sim/calendar.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- public hours
// -----------------------------------------------------------------------------
// the hours a building lets everyone know it is open, such as a store or a
//   tavern, which anyone can plan around. the building posts them on a public
//   channel for characters to read. buildings that post none, such as homes
//   and offices, can only be found shut by walking up to them

namespace csim
{
	struct PublicHours {
		WorldSite site;
		// bit per weekday it is open, from the first day of the week
		u8 weekdays;
		// time of day it opens, and for how long
		CalendarDuration start;
		CalendarDuration length;

		auto operator<=>(PublicHours const &) const = default;
	};

	// returns the hours the site posts, nothing if it posts none
	[[nodiscard]]
	auto public_hours_of_site(
		WorldSite const site
	) -> std::optional<PublicHours>;

	// returns true if the hours have it open at the time
	[[nodiscard]]
	auto public_hours_open(
		PublicHours const & hours,
		CalendarTimestamp const timestamp
	) -> bool;

	// returns true if the hours have it open for all of the time window
	[[nodiscard]]
	auto public_hours_open_for(
		PublicHours const & hours,
		CalendarTimestamp const start,
		CalendarTimestamp const end
	) -> bool;
}
