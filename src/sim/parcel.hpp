#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- parcel
// -----------------------------------------------------------------------------
// packages left lying on the ground, such as on a doorstep, until someone
//   takes them

namespace csim
{
	struct Parcel {
		u64 id;

		auto operator<=>(Parcel const &) const = default;
	};

	struct ParcelData {
		// who it is for
		WorldSite to;
		ZonePosition tile;
		CalendarTimestamp placed;
	};

	// leaves it on the tile
	[[nodiscard]]
	auto parcel_place(ParcelData const & data) -> Parcel;

	// picks it up, after which it is gone
	auto parcel_take(Parcel const parcel) -> void;

	[[nodiscard]]
	auto parcel_valid(Parcel const parcel) -> bool;

	[[nodiscard]]
	auto parcel_data(Parcel const parcel) -> ParcelData const &;

	// every parcel lying anywhere, oldest first
	[[nodiscard]]
	auto parcels() -> srat::slice<Parcel const>;

	// returns the parcels lying within the range of the position, oldest first
	[[nodiscard]]
	auto parcels_near(
		ZonePosition const & position,
		i32 const range
	) -> std::vector<Parcel>;

	// forgets every parcel
	auto parcels_clear() -> void;
}
