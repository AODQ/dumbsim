#pragma once

#include <api/records.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- city admin
// -----------------------------------------------------------------------------
// clerks at city hall working through the records line, one question at a
//   time, while they are at work

namespace csim::logic
{
	// works each admin at work through the records line, once a tick
	auto admin_update(srat::slice<api::CityAdmin * const> const admins) -> void;

	// how many questions city hall answered so far
	[[nodiscard]]
	auto admin_answered() -> u32;

	// forgets what every admin was doing
	auto admin_clear() -> void;
}
