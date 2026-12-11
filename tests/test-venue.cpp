#include <sim/venue.hpp>

#include <doctest/doctest.h>

// a venue with four seats, open from 18:00 to 02:00
struct TestVenue {
	csim::Zone zone;
	csim::ZoneRegion region;
	csim::Venue venue;
};

static
auto test_venue_create() -> TestVenue
{
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 10u, 10u },
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Concrete,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "tavern",
			.zone = zone,
			.bounds = { { 1, 1 }, { 4, 4 } },
		}
	);
	csim::Venue const venue = csim::venue_create(
		csim::VenueCreateInfo {
			.kind = csim::VenueKind::Tavern,
			.region = region,
			.seats = 4u,
			.opens = csim::calendar_hours(18u),
			.openLength = csim::calendar_hours(8u),
		}
	);
	return { .zone = zone, .region = region, .venue = venue };
}

static
auto test_venue_destroy(TestVenue const & test) -> void
{
	csim::venue_destroy(test.venue);
	csim::zone_region_destroy(test.region);
	csim::zone_destroy(test.zone);
}

static
auto test_at(u64 const hour) -> csim::CalendarTimestamp
{
	return csim::CalendarTimestamp {} + csim::calendar_hours(hour);
}

TEST_CASE("venue [open past midnight, for the whole stay]") {
	TestVenue const test = test_venue_create();
	CHECK_FALSE(csim::venue_open(test.venue, test_at(17u), test_at(19u)));
	CHECK(csim::venue_open(test.venue, test_at(18u), test_at(20u)));
	CHECK(csim::venue_open(test.venue, test_at(25u), test_at(26u)));
	CHECK_FALSE(csim::venue_open(test.venue, test_at(25u), test_at(27u)));
	CHECK_FALSE(csim::venue_open(test.venue, test_at(1u), test_at(3u)));
	test_venue_destroy(test);
}

TEST_CASE("venue [turns people away once its seats are booked]") {
	// arrange
	TestVenue const test = test_venue_create();
	auto const book = [&](u64 const start, u64 const end, u32 const seats) {
		return csim::venue_book(
			test.venue,
			csim::VenueBooking {
				.start = test_at(start),
				.end = test_at(end),
				.seats = seats,
			}
		);
	};

	// check
	CHECK(book(18u, 20u, 3u));
	CHECK(csim::venue_seats_free(test.venue, test_at(19u), test_at(21u)) == 1u);
	CHECK_FALSE(book(19u, 21u, 2u));

	// -- those that don't overlap each other share a seat
	CHECK(book(20u, 22u, 2u));
	CHECK(csim::venue_seats_free(test.venue, test_at(18u), test_at(22u)) == 1u);
	CHECK(book(18u, 22u, 1u));
	CHECK(csim::venue_seats_free(test.venue, test_at(18u), test_at(20u)) == 0u);

	// -- forgotten once over
	csim::venues_bookings_prune(test_at(22u));
	CHECK(csim::venue_seats_free(test.venue, test_at(18u), test_at(22u)) == 4u);

	test_venue_destroy(test);
}

TEST_CASE("venue [found by position until destroyed]") {
	TestVenue const test = test_venue_create();
	csim::ZonePosition const inside { .zone = test.zone, .position = { 2, 2 } };
	csim::ZonePosition const outside { .zone = test.zone, .position = { 7, 7 } };
	CHECK(csim::venue_at(inside) == test.venue);
	CHECK_FALSE(csim::venue_at(outside).has_value());
	test_venue_destroy(test);
	CHECK(csim::venues().empty());
}
