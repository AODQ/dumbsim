#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <source_location>

// -----------------------------------------------------------------------------
// -- venue
// -----------------------------------------------------------------------------
// a place people spend their free time at, with a limited number of seats
//   that are booked ahead

namespace csim
{
	struct Venue {
		u64 id;

		auto operator<=>(Venue const &) const = default;
	};

	enum struct VenueKind : u8 {
		Tavern,
		Restaurant,
		GamesHall,
		SportsField,
		Park,
		Square,
		Cafe,
		Newsstand,
	};

	struct VenueCreateInfo {
		VenueKind kind;
		ZoneRegion region;
		u32 seats;
		// time of day it opens, and for how long
		CalendarDuration opens;
		CalendarDuration openLength;
	};

	[[nodiscard]]
	auto venue_create(
		VenueCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Venue;

	auto venue_destroy(Venue const venue) -> void;

	[[nodiscard]]
	auto venue_valid(Venue const venue) -> bool;

	[[nodiscard]]
	auto venue_info(Venue const venue) -> VenueCreateInfo const &;

	// every live venue, in creation order
	[[nodiscard]]
	auto venues() -> srat::slice<Venue const>;

	// returns the venue the position is within, if any
	[[nodiscard]]
	auto venue_at(ZonePosition const & position) -> std::optional<Venue>;

	// returns true if food is served
	[[nodiscard]]
	auto venue_serves_food(VenueKind const kind) -> bool;

	// returns true if alcohol is served
	[[nodiscard]]
	auto venue_serves_drinks(VenueKind const kind) -> bool;

	// returns true if people stop by on the way somewhere
	[[nodiscard]]
	auto venue_quick(VenueKind const kind) -> bool;

	// returns true if people spend their free time there
	[[nodiscard]]
	auto venue_leisurely(VenueKind const kind) -> bool;

	// returns true if people only go there when invited
	[[nodiscard]]
	auto venue_invite_only(VenueKind const kind) -> bool;

	// returns true if it is open the whole time from start to end
	[[nodiscard]]
	auto venue_open(
		Venue const venue,
		CalendarTimestamp const start,
		CalendarTimestamp const end
	) -> bool;
}

// -----------------------------------------------------------------------------
// -- venue booking
// -----------------------------------------------------------------------------

namespace csim
{
	struct VenueBooking {
		CalendarTimestamp start;
		CalendarTimestamp end;
		u32 seats;
	};

	// returns how many seats are never taken from start to end
	[[nodiscard]]
	auto venue_seats_free(
		Venue const venue,
		CalendarTimestamp const start,
		CalendarTimestamp const end
	) -> u32;

	// books the seats, returns false when there aren't enough
	[[nodiscard]]
	auto venue_book(Venue const venue, VenueBooking const & booking) -> bool;

	// forgets bookings over by the timestamp
	auto venues_bookings_prune(CalendarTimestamp const timestamp) -> void;
}
