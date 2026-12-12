#include <sim/public-hours.hpp>

#include <sim/workplace.hpp>

auto csim::public_hours_of_site(
	WorldSite const site
) -> std::optional<PublicHours>
{
	// -- only places open to anyone post hours
	std::optional<Workplace> const workplace = workplace_of_site(site);
	if (!workplace) { return std::nullopt; }
	WorkplaceKind const kind = workplace_kind(*workplace);
	bool const open = (
		kind == WorkplaceKind::Store || kind == WorkplaceKind::Tavern
	);
	if (!open) { return std::nullopt; }
	WorkShift const shift = workplace_hours(*workplace);
	return PublicHours {
		.site = site,
		.weekdays = shift.weekdays,
		.start = shift.start,
		.length = shift.length,
	};
}

auto csim::public_hours_open_for(
	PublicHours const & hours,
	CalendarTimestamp const start,
	CalendarTimestamp const end
) -> bool
{
	// -- opened today, or still open from yesterday
	u64 const today = calendar_day_index(start);
	for (u64 const back : { 0u, 1u }) {
		if (back > today) { continue; }
		u64 const day = today - back;
		u32 const weekday = static_cast<u32>(
			(day + skCalendarFirstWeekday) % skCalendarDaysPerWeek
		);
		if (((hours.weekdays >> weekday) & 1u) == 0u) { continue; }
		CalendarTimestamp const opens = calendar_day_start(day) + hours.start;
		if (opens <= start && end <= opens + hours.length) { return true; }
	}
	return false;
}

auto csim::public_hours_open(
	PublicHours const & hours,
	CalendarTimestamp const timestamp
) -> bool
{
	return public_hours_open_for(
		hours, timestamp, timestamp + CalendarDuration { 1u }
	);
}
