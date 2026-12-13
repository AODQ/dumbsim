#pragma once

#include <sim/calendar.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <optional>
#include <source_location>
#include <string_view>

// -----------------------------------------------------------------------------
// -- work shift
// -----------------------------------------------------------------------------
// the hours someone works, repeating every week

namespace csim
{
	struct WorkShift {
		// bit per weekday worked, from the first day of the week
		u8 weekdays;
		// time of day the shift starts
		CalendarDuration start;
		CalendarDuration length;
	};

	// returns true if the shift is worked on the weekday
	[[nodiscard]]
	auto work_shift_on_weekday(
		WorkShift const & shift,
		u32 const weekday
	) -> bool;
}

// -----------------------------------------------------------------------------
// -- workplace
// -----------------------------------------------------------------------------
// a place people go to work at

namespace csim
{
	struct Workplace { u64 id; };

	enum struct WorkplaceKind : u8 {
		Office,
		Store,
		Tavern,
		// where a transit line's vehicles wait, and their drivers start
		TramDepot,
		// where orders are taken out from in vans
		ParcelDepot,
		// where officers work cases from, and people are held
		PoliceStation,
		// where the town's records are kept
		CityHall,
	};

	struct WorkplaceCreateInfo {
		// copied
		char const * name;
		WorldSite site;
		WorkplaceKind kind { WorkplaceKind::Office };
		// open to anyone, from the time of day for as long, when it is a
		//   store or a tavern
		CalendarDuration opens {};
		CalendarDuration openLength {};
	};

	[[nodiscard]]
	auto workplace_create(
		WorkplaceCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> Workplace;

	auto workplace_destroy(Workplace const workplace) -> void;

	[[nodiscard]]
	auto workplace_valid(Workplace const workplace) -> bool;

	// every live workplace, in creation order
	[[nodiscard]]
	auto workplaces() -> srat::slice<Workplace const>;

	[[nodiscard]]
	auto workplace_name(Workplace const workplace) -> std::string_view;

	[[nodiscard]]
	auto workplace_site(Workplace const workplace) -> WorldSite;

	[[nodiscard]]
	auto workplace_kind(Workplace const workplace) -> WorkplaceKind;

	// returns when it opens each day and for how long, nothing for an office
	[[nodiscard]]
	auto workplace_hours(Workplace const workplace) -> WorkShift;

	// returns the workplace of the site, if any
	[[nodiscard]]
	auto workplace_of_site(WorldSite const site) -> std::optional<Workplace>;

	auto workplace_worker_remove(
		Workplace const workplace,
		entt::entity const worker
	) -> void;

	auto workplace_worker_add(
		Workplace const workplace,
		entt::entity const worker
	) -> void;

	// in hiring order
	[[nodiscard]]
	auto workplace_workers(
		Workplace const workplace
	) -> srat::slice<entt::entity const>;
}
