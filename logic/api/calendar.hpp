#pragma once

#include <srat/core-types.hpp>

#include <compare>

// -----------------------------------------------------------------------------
// -- calendar
// -----------------------------------------------------------------------------
// in-game time

namespace csim
{
	// a tick is a real second of movement and speech, while the clock runs
	//   faster so a day passes in under an hour
	static constexpr u64 skCalendarSecondsPerTick = 30u;
	static constexpr u64 skCalendarSecondsPerMinute = 60u;
	static constexpr u64 skCalendarTicksPerMinute = (
		skCalendarSecondsPerMinute / skCalendarSecondsPerTick
	);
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
	static_assert(
		skCalendarSecondsPerMinute % skCalendarSecondsPerTick == 0u,
		"minutes must hold whole ticks"
	);
}

// -----------------------------------------------------------------------------
// -- calendar time
// -----------------------------------------------------------------------------

namespace csim
{
	// a length of game time
	struct CalendarDuration {
		u64 ticks;

		auto operator<=>(CalendarDuration const &) const = default;
	};

	// a point in game time, as ticks since the start of the game
	struct CalendarTimestamp {
		u64 tick;

		auto operator<=>(CalendarTimestamp const &) const = default;
	};

	[[nodiscard]] inline constexpr
	auto operator+(
		CalendarTimestamp const timestamp,
		CalendarDuration const duration
	) -> CalendarTimestamp;

	[[nodiscard]] inline constexpr
	auto operator-(
		CalendarTimestamp const timestamp,
		CalendarDuration const duration
	) -> CalendarTimestamp;

	[[nodiscard]] inline constexpr
	auto operator-(
		CalendarTimestamp const later,
		CalendarTimestamp const earlier
	) -> CalendarDuration;

	[[nodiscard]] inline constexpr
	auto operator+(
		CalendarDuration const a,
		CalendarDuration const b
	) -> CalendarDuration;

	[[nodiscard]] inline constexpr
	auto operator*(
		CalendarDuration const duration,
		u64 const scale
	) -> CalendarDuration;

	[[nodiscard]] inline constexpr
	auto calendar_minutes(u64 const minutes) -> CalendarDuration;

	[[nodiscard]] inline constexpr
	auto calendar_hours(u64 const hours) -> CalendarDuration;

	[[nodiscard]] inline constexpr
	auto calendar_days(u64 const days) -> CalendarDuration;
}

// -----------------------------------------------------------------------------
// freeform math operator detail
// -----------------------------------------------------------------------------

inline constexpr
auto csim::operator+(
	CalendarTimestamp const timestamp,
	CalendarDuration const duration
) -> CalendarTimestamp
{
	return { timestamp.tick + duration.ticks };
}

inline constexpr
auto csim::operator-(
	CalendarTimestamp const timestamp,
	CalendarDuration const duration
) -> CalendarTimestamp
{
	SRAT_ASSERT(timestamp.tick >= duration.ticks);
	return { timestamp.tick - duration.ticks };
}

inline constexpr
auto csim::operator-(
	CalendarTimestamp const later,
	CalendarTimestamp const earlier
) -> CalendarDuration
{
	SRAT_ASSERT(later.tick >= earlier.tick);
	return { later.tick - earlier.tick };
}

inline constexpr
auto csim::operator+(
	CalendarDuration const a,
	CalendarDuration const b
) -> CalendarDuration
{
	return { a.ticks + b.ticks };
}

inline constexpr
auto csim::operator*(
	CalendarDuration const duration,
	u64 const scale
) -> CalendarDuration
{
	return { duration.ticks * scale };
}

inline constexpr
auto csim::calendar_minutes(u64 const minutes) -> CalendarDuration
{
	return { minutes * skCalendarTicksPerMinute };
}

inline constexpr
auto csim::calendar_hours(u64 const hours) -> CalendarDuration
{
	return { hours * skCalendarTicksPerHour };
}

inline constexpr
auto csim::calendar_days(u64 const days) -> CalendarDuration
{
	return { days * skCalendarTicksPerDay };
}

// -----------------------------------------------------------------------------
// -- calendar date
// -----------------------------------------------------------------------------

namespace csim
{
	// a single tick in the calendar
	struct CalendarDate {
		u64 year;
		u32 month;
		// day within the month
		u32 day;
		// day within the week
		u32 weekday;
		u32 hour;
		u32 minute;
		u32 second;

		auto operator==(CalendarDate const &) const -> bool = default;
	};

	// the weekday the game starts on, the day of rest
	static constexpr u64 skCalendarFirstWeekday = skCalendarDaysPerWeek - 1u;

	// returns the weekday of the day since the start of the game
	[[nodiscard]] inline constexpr
	auto calendar_weekday(u64 const dayIndex) -> u32
	{
		return static_cast<u32>(
			(dayIndex + skCalendarFirstWeekday) % skCalendarDaysPerWeek
		);
	}

	// returns what the weekday is called
	[[nodiscard]] inline constexpr
	auto calendar_weekday_name(u32 const weekday) -> char const *
	{
		switch (weekday) {
			case 0u: return "Monday";
			case 1u: return "Tuesday";
			case 2u: return "Wednesday";
			case 3u: return "Thursday";
			case 4u: return "Friday";
			default: return "Saturday";
		}
	}

	// returns the date at the timestamp
	[[nodiscard]] inline constexpr
	auto calendar_date(CalendarTimestamp const timestamp) -> CalendarDate
	{
		u64 const days = timestamp.tick / skCalendarTicksPerDay;
		u64 const tickOfDay = timestamp.tick % skCalendarTicksPerDay;
		u64 const dayOfYear = days % skCalendarDaysPerYear;
		return CalendarDate {
			.year = days / skCalendarDaysPerYear,
			.month = static_cast<u32>(dayOfYear / skCalendarDaysPerMonth),
			.day = static_cast<u32>(dayOfYear % skCalendarDaysPerMonth),
			.weekday = calendar_weekday(days),
			.hour = static_cast<u32>(tickOfDay / skCalendarTicksPerHour),
			.minute = static_cast<u32>(
				(tickOfDay / skCalendarTicksPerMinute)
				% skCalendarMinutesPerHour
			),
			.second = static_cast<u32>(
				(tickOfDay % skCalendarTicksPerMinute) * skCalendarSecondsPerTick
			),
		};
	}

	// returns the number of days since the start of the game
	[[nodiscard]] inline constexpr
	auto calendar_day_index(CalendarTimestamp const timestamp) -> u64
	{
		return timestamp.tick / skCalendarTicksPerDay;
	}

	// returns the number of weeks since the start of the game, the first of
	//   which is only its last day
	[[nodiscard]] inline constexpr
	auto calendar_week_index(CalendarTimestamp const timestamp) -> u64
	{
		return (
			(calendar_day_index(timestamp) + skCalendarFirstWeekday)
			/ skCalendarDaysPerWeek
		);
	}

	// returns the timestamp at the start of the day
	[[nodiscard]] inline constexpr
	auto calendar_day_start(u64 const dayIndex) -> CalendarTimestamp
	{
		return { dayIndex * skCalendarTicksPerDay };
	}

	// returns the timestamp at the hour and minute of the day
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
