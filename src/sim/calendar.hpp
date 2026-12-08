#pragma once

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- calendar
// -----------------------------------------------------------------------------
// REVIEW in-game time, converting between ticks since the start of the game
// REVIEW and calendar dates

namespace csim
{
	static constexpr u64 skCalendarTicksPerMinute = 60u;
	static constexpr u64 skCalendarMinutesPerHour = 60u;
	static constexpr u64 skCalendarHoursPerDay = 24u;
	static constexpr u64 skCalendarDaysPerWeek = 6u;
	static constexpr u64 skCalendarDaysPerMonth = 30u;
	static constexpr u64 skCalendarMonthsPerYear = 4u;

	static constexpr u64 skCalendarTicksPerHour = (
		skCalendarTicksPerMinute * skCalendarMinutesPerHour
	);
	static constexpr u64 skCalendarTicksPerDay = (
		skCalendarTicksPerHour * skCalendarHoursPerDay
	);
	static constexpr u64 skCalendarDaysPerYear = (
		skCalendarDaysPerMonth * skCalendarMonthsPerYear
	);

	static_assert(
		skCalendarDaysPerMonth % skCalendarDaysPerWeek == 0u,
		"months must hold whole weeks"
	);
}

// -----------------------------------------------------------------------------
// -- calendar time
// -----------------------------------------------------------------------------
// REVIEW points and lengths of game time are separate types, so a length
// REVIEW can't be passed where a point is expected

namespace csim
{
	// REVIEW a length of game time
	struct CalendarDuration {
		u64 ticks;

		auto operator<=>(CalendarDuration const &) const = default;
	};

	// REVIEW a point in game time, as ticks since the start of the game
	struct CalendarTimestamp {
		u64 tick;

		auto operator<=>(CalendarTimestamp const &) const = default;
	};

	[[nodiscard]] inline constexpr
	auto operator+(
		CalendarTimestamp const timestamp,
		CalendarDuration const duration
	) -> CalendarTimestamp
	{
		return { timestamp.tick + duration.ticks };
	}

	[[nodiscard]] inline constexpr
	auto operator-(
		CalendarTimestamp const timestamp,
		CalendarDuration const duration
	) -> CalendarTimestamp
	{
		SRAT_ASSERT(timestamp.tick >= duration.ticks);
		return { timestamp.tick - duration.ticks };
	}

	// REVIEW returns the time from `earlier` to `later`
	[[nodiscard]] inline constexpr
	auto operator-(
		CalendarTimestamp const later,
		CalendarTimestamp const earlier
	) -> CalendarDuration
	{
		SRAT_ASSERT(later.tick >= earlier.tick);
		return { later.tick - earlier.tick };
	}

	[[nodiscard]] inline constexpr
	auto operator+(
		CalendarDuration const a,
		CalendarDuration const b
	) -> CalendarDuration
	{
		return { a.ticks + b.ticks };
	}

	[[nodiscard]] inline constexpr
	auto operator*(
		CalendarDuration const duration,
		u64 const scale
	) -> CalendarDuration
	{
		return { duration.ticks * scale };
	}

	[[nodiscard]] inline constexpr
	auto calendar_minutes(u64 const minutes) -> CalendarDuration
	{
		return { minutes * skCalendarTicksPerMinute };
	}

	[[nodiscard]] inline constexpr
	auto calendar_hours(u64 const hours) -> CalendarDuration
	{
		return { hours * skCalendarTicksPerHour };
	}

	[[nodiscard]] inline constexpr
	auto calendar_days(u64 const days) -> CalendarDuration
	{
		return { days * skCalendarTicksPerDay };
	}
}

// -----------------------------------------------------------------------------
// -- calendar date
// -----------------------------------------------------------------------------

namespace csim
{
	// REVIEW a moment in the calendar, every field counts from 0
	struct CalendarDate {
		u64 year;
		u32 month;
		// REVIEW day within the month
		u32 day;
		// REVIEW day within the week
		u32 weekday;
		u32 hour;
		u32 minute;
		u32 second;

		auto operator==(CalendarDate const &) const -> bool = default;
	};

	// REVIEW returns the date at the timestamp, where tick 0 is midnight on
	// REVIEW the first day of the first year
	[[nodiscard]] inline constexpr
	auto calendar_date(CalendarTimestamp const timestamp) -> CalendarDate
	{
		u64 const days = timestamp.tick / skCalendarTicksPerDay;
		u64 const secondOfDay = timestamp.tick % skCalendarTicksPerDay;
		u64 const dayOfYear = days % skCalendarDaysPerYear;
		return CalendarDate {
			.year = days / skCalendarDaysPerYear,
			.month = static_cast<u32>(dayOfYear / skCalendarDaysPerMonth),
			.day = static_cast<u32>(dayOfYear % skCalendarDaysPerMonth),
			.weekday = static_cast<u32>(days % skCalendarDaysPerWeek),
			.hour = static_cast<u32>(secondOfDay / skCalendarTicksPerHour),
			.minute = static_cast<u32>(
				(secondOfDay / skCalendarTicksPerMinute)
				% skCalendarMinutesPerHour
			),
			.second = static_cast<u32>(
				secondOfDay % skCalendarTicksPerMinute
			),
		};
	}

	// REVIEW returns the number of whole days since the start of the game
	[[nodiscard]] inline constexpr
	auto calendar_day_index(CalendarTimestamp const timestamp) -> u64
	{
		return timestamp.tick / skCalendarTicksPerDay;
	}

	// REVIEW returns the number of whole weeks since the start of the game
	[[nodiscard]] inline constexpr
	auto calendar_week_index(CalendarTimestamp const timestamp) -> u64
	{
		return calendar_day_index(timestamp) / skCalendarDaysPerWeek;
	}

	// REVIEW returns midnight at the start of the day
	[[nodiscard]] inline constexpr
	auto calendar_day_start(u64 const dayIndex) -> CalendarTimestamp
	{
		return { dayIndex * skCalendarTicksPerDay };
	}

	// REVIEW returns the timestamp at the hour and minute of the day
	[[nodiscard]] inline constexpr
	auto calendar_timestamp_at(
		u64 const dayIndex,
		u32 const hour,
		u32 const minute
	) -> CalendarTimestamp
	{
		return (
			calendar_day_start(dayIndex)
			+ calendar_hours(hour)
			+ calendar_minutes(minute)
		);
	}
}
