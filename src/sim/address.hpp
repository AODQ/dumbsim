#pragma once

#include <sim/world-site.hpp>

#include <optional>
#include <string_view>

// -----------------------------------------------------------------------------
// -- address
// -----------------------------------------------------------------------------
// where a place is, by its street and number, as written on its door

namespace csim
{
	// gives the site its address, such as "12 elm street"
	auto address_set(WorldSite const site, std::string_view const text) -> void;

	// returns the site's address, if it has one
	[[nodiscard]]
	auto address_of_site(
		WorldSite const site
	) -> std::optional<std::string_view>;

	// forgets every address
	auto addresses_clear() -> void;
}
