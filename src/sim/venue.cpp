#include <sim/venue.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplVenueData {
	csim::VenueCreateInfo info;
	std::vector<csim::VenueBooking> bookings;
};

static constexpr u32 skImplVenueMaxCount = 1u << 10u;

using ImplVenuePool = srat::HandlePool<csim::Venue, ImplVenueData>;

static
auto impl_venue_pool() -> ImplVenuePool &
{
	static ImplVenuePool sPool = (
		ImplVenuePool::create(skImplVenueMaxCount, "venue")
	);
	return sPool;
}

// every live venue, in creation order
static
auto impl_venues() -> std::vector<csim::Venue> &
{
	static std::vector<csim::Venue> sVenues {};
	return sVenues;
}

static
auto impl_venue_data(csim::Venue const venue) -> ImplVenueData &
{
	ImplVenueData * const data = impl_venue_pool().get(venue);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- venue
// -----------------------------------------------------------------------------

auto csim::venue_create(
	VenueCreateInfo const & createInfo,
	std::source_location const loc
) -> Venue
{
	SRAT_ASSERT(createInfo.openLength <= calendar_days(1u));
	Venue const venue = impl_venue_pool().allocate(
		ImplVenueData { .info = createInfo, .bookings = {} },
		loc
	);
	impl_venues().emplace_back(venue);
	return venue;
}

auto csim::venue_destroy(Venue const venue) -> void
{
	std::erase(impl_venues(), venue);
	impl_venue_pool().free(venue);
}

auto csim::venue_valid(Venue const venue) -> bool
{
	return impl_venue_pool().valid(venue);
}

auto csim::venue_info(Venue const venue) -> VenueCreateInfo const &
{
	return impl_venue_data(venue).info;
}

auto csim::venues() -> srat::slice<Venue const>
{
	std::vector<Venue> const & live = impl_venues();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::venue_at(ZonePosition const & position) -> std::optional<Venue>
{
	for (Venue const venue : impl_venues()) {
		ZoneRegion const region = impl_venue_data(venue).info.region;
		if (zone_region_contains(region, position)) { return venue; }
	}
	return std::nullopt;
}

auto csim::venue_serves_food(VenueKind const kind) -> bool
{
	return venue_serves_drinks(kind) || kind == VenueKind::Cafe;
}

auto csim::venue_serves_drinks(VenueKind const kind) -> bool
{
	return kind == VenueKind::Tavern || kind == VenueKind::Restaurant;
}

auto csim::venue_quick(VenueKind const kind) -> bool
{
	return kind == VenueKind::Cafe || kind == VenueKind::Newsstand;
}

auto csim::venue_leisurely(VenueKind const kind) -> bool
{
	return kind != VenueKind::Newsstand;
}

auto csim::venue_invite_only(VenueKind const kind) -> bool
{
	return kind == VenueKind::Restaurant;
}

auto csim::venue_open(
	Venue const venue,
	CalendarTimestamp const start,
	CalendarTimestamp const end
) -> bool
{
	// -- always open
	VenueCreateInfo const & info = impl_venue_data(venue).info;
	if (info.openLength == calendar_days(1u)) { return true; }

	// -- opened today, or still open from yesterday
	u64 const today = calendar_day_index(start);
	for (u64 const back : { 0u, 1u }) {
		if (back > today) { continue; }
		CalendarTimestamp const opens = (
			calendar_day_start(today - back) + info.opens
		);
		if (opens <= start && end <= opens + info.openLength) { return true; }
	}
	return false;
}

// -----------------------------------------------------------------------------
// -- venue booking
// -----------------------------------------------------------------------------

// returns the seats taken at the moment
static
auto impl_venue_seats_taken(
	ImplVenueData const & data,
	csim::CalendarTimestamp const timestamp
) -> u32
{
	u32 taken = 0u;
	for (csim::VenueBooking const & booking : data.bookings) {
		bool const then = booking.start <= timestamp && timestamp < booking.end;
		taken += then ? booking.seats : 0u;
	}
	return taken;
}

auto csim::venue_seats_free(
	Venue const venue,
	CalendarTimestamp const start,
	CalendarTimestamp const end
) -> u32
{
	// -- fullest moment, which is at the start or when a booking begins
	ImplVenueData const & data = impl_venue_data(venue);
	u32 fullest = impl_venue_seats_taken(data, start);
	for (VenueBooking const & booking : data.bookings) {
		if (booking.start <= start || booking.start >= end) { continue; }
		fullest = (
			std::max(
				fullest,
				impl_venue_seats_taken(data, booking.start)
			)
		);
	}
	return data.info.seats - std::min(fullest, data.info.seats);
}

auto csim::venue_book(
	Venue const venue,
	VenueBooking const & booking
) -> bool
{
	SRAT_ASSERT(booking.start < booking.end);
	u32 const free = venue_seats_free(venue, booking.start, booking.end);
	if (free < booking.seats) { return false; }
	impl_venue_data(venue).bookings.emplace_back(booking);
	return true;
}

auto csim::venues_bookings_prune(CalendarTimestamp const timestamp) -> void
{
	for (Venue const venue : impl_venues()) {
		std::erase_if(
			impl_venue_data(venue).bookings,
			[timestamp](VenueBooking const & booking) {
				return booking.end <= timestamp;
			}
		);
	}
}
