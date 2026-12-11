#include <sim/calendar.hpp>

#include <doctest/doctest.h>

// -----------------------------------------------------------------------------
// -- time
// -----------------------------------------------------------------------------

TEST_CASE("calendar [durations convert from minutes, hours and days]") {
	// -- a tick is thirty seconds of clock time
	static_assert(csim::calendar_minutes(2u).ticks == 4u);
	static_assert(csim::calendar_days(1u).ticks == 2880u);
	static_assert(csim::calendar_hours(1u) == csim::calendar_minutes(60u));
	static_assert(csim::calendar_days(1u) == csim::calendar_hours(24u));
}

TEST_CASE("calendar [timestamp and duration arithmetic]") {
	// arrange
	csim::CalendarTimestamp const start { 100u };
	csim::CalendarDuration const hour = csim::calendar_hours(1u);

	// act
	csim::CalendarTimestamp const later = start + hour;

	// check
	CHECK(later.tick == 100u + 120u);
	CHECK(later - start == hour);
	CHECK(later - hour == start);
	CHECK(hour + hour == hour * 2u);
	CHECK(start < later);
}

// -----------------------------------------------------------------------------
// -- date
// -----------------------------------------------------------------------------

TEST_CASE("calendar [tick zero is the first midnight]") {
	static_assert(
		csim::calendar_date(csim::CalendarTimestamp { 0u })
		== csim::CalendarDate {
			.year = 0u,
			.month = 0u,
			.day = 0u,
			.weekday = 5u,
			.hour = 0u,
			.minute = 0u,
			.second = 0u,
		}
	);
}

TEST_CASE("calendar [time of day]") {
	csim::CalendarTimestamp const timestamp = (
		csim::calendar_timestamp_at(0u, 13u, 45u)
		+ csim::CalendarDuration { 1u }
	);
	csim::CalendarDate const date = csim::calendar_date(timestamp);
	CHECK(date.hour == 13u);
	CHECK(date.minute == 45u);
	CHECK(date.second == 30u);
	CHECK(date.day == 0u);
}

TEST_CASE("calendar [last tick of a day rolls into the next]") {
	csim::CalendarDuration const tick { 1u };
	csim::CalendarTimestamp const last = csim::calendar_day_start(1u) - tick;
	CHECK(csim::calendar_date(last).day == 0u);
	CHECK(csim::calendar_date(last).hour == 23u);
	CHECK(csim::calendar_date(last).second == 30u);
	CHECK(csim::calendar_date(last + tick).day == 1u);
	CHECK(csim::calendar_date(last + tick).hour == 0u);
}

TEST_CASE("calendar [weekdays cycle every six days]") {
	for (u64 day = 0u; day < 20u; ++day) {
		csim::CalendarTimestamp const timestamp = csim::calendar_day_start(day);
		CHECK(csim::calendar_date(timestamp).weekday == (day + 5u) % 6u);
		CHECK(csim::calendar_week_index(timestamp) == (day + 5u) / 6u);
	}
}

TEST_CASE("calendar [every month starts on the day of rest]") {
	for (u64 month = 0u; month < 8u; ++month) {
		u64 const day = month * csim::skCalendarDaysPerMonth;
		csim::CalendarDate const date = (
			csim::calendar_date(csim::calendar_day_start(day))
		);
		CHECK(date.day == 0u);
		CHECK(date.weekday == 5u);
		CHECK(date.month == month % 4u);
	}
}

TEST_CASE("calendar [months and years roll over]") {
	// arrange
	u64 const lastDayOfYear = csim::skCalendarDaysPerYear - 1u;

	// act
	csim::CalendarDate const last = (
		csim::calendar_date(csim::calendar_day_start(lastDayOfYear))
	);
	csim::CalendarDate const next = (
		csim::calendar_date(csim::calendar_day_start(lastDayOfYear + 1u))
	);

	// check
	CHECK(last.year == 0u);
	CHECK(last.month == 3u);
	CHECK(last.day == 29u);
	CHECK(next.year == 1u);
	CHECK(next.month == 0u);
	CHECK(next.day == 0u);
}
