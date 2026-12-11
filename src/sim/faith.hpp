#pragma once

#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <string_view>

// -----------------------------------------------------------------------------
// -- faith
// -----------------------------------------------------------------------------

namespace csim
{
	enum struct Faith : u8 {
		None,
		Hearth,
		Tide,
		Lantern,
	};

	// returns what its followers are called, such as "the Hearthkeepers"
	[[nodiscard]] constexpr
	auto faith_name(Faith const faith) -> std::string_view
	{
		switch (faith) {
			case Faith::None: return "no faith";
			case Faith::Hearth: return "the Hearthkeepers";
			case Faith::Tide: return "the Tidebound";
			case Faith::Lantern: return "the Quiet Lantern";
		}
		return "no faith";
	}

	// makes the site the church of a faith
	auto faith_church_add(Faith const faith, WorldSite const site) -> void;

	// returns the faith the site is a church of, or Faith::None
	[[nodiscard]]
	auto faith_of_church(WorldSite const site) -> Faith;

	// forgets every church
	auto faith_churches_clear() -> void;

	// what a character believes in, the same as its household, for good
	struct CharacterComponentFaith {
		Faith faith;
		// where it worships, unused without a faith
		ZoneRegion church;
	};
}
