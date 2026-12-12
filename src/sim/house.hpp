#pragma once

#include <sim/household.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- house
// -----------------------------------------------------------------------------
// homes as seen from outside

namespace csim
{
	// a door or window
	struct HouseOpening {
		ZonePosition tile;
		ZonePosition outside;
		bool window;
	};

	struct House {
		WorldSite site;
		std::vector<HouseOpening> openings;
		// where to keep an eye on the door from, and right outside of it
		ZoneRegion lookout;
		ZoneRegion doorstep;
		// right outside of an opening, to look in through it
		ZoneRegion peek;
		HouseOpening peekThrough;
	};

	// finds every house in the world, once it is built
	auto houses_create() -> void;

	// forgets every house
	auto houses_clear() -> void;

	// returns the house, or nullptr when it can't be watched from outside
	[[nodiscard]]
	auto house_of_site(WorldSite const site) -> House const *;

	// returns the house with the closest door within the range, if any
	[[nodiscard]]
	auto house_door_near(
		ZonePosition const & position,
		i32 const range
	) -> House const *;

	// returns the first door of the house
	[[nodiscard]]
	auto house_door(House const & house) -> HouseOpening const &;

	// returns who lives there, if anyone
	[[nodiscard]]
	auto house_household(WorldSite const site) -> std::optional<Household>;
}
