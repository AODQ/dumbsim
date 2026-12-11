#pragma once

#include <sim/calendar.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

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

	struct WorkplaceCreateInfo {
		// copied
		char const * name;
		WorldSite site;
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
