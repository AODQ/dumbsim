#include <sim/parcel.hpp>

#include <cstdlib>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplParcels {
	// lying anywhere, oldest first
	std::vector<csim::Parcel> lying;
	std::unordered_map<u64, csim::ParcelData> data;
	u64 next;
};

static
auto impl_parcels() -> ImplParcels &
{
	static ImplParcels sParcels { .lying = {}, .data = {}, .next = 1u };
	return sParcels;
}

// -----------------------------------------------------------------------------
// -- parcel
// -----------------------------------------------------------------------------

auto csim::parcel_place(ParcelData const & data) -> Parcel
{
	ImplParcels & parcels = impl_parcels();
	Parcel const parcel { parcels.next };
	parcels.next += 1u;
	parcels.lying.emplace_back(parcel);
	parcels.data.emplace(parcel.id, data);
	return parcel;
}

auto csim::parcel_take(Parcel const parcel) -> void
{
	ImplParcels & parcels = impl_parcels();
	SRAT_ASSERT(parcels.data.contains(parcel.id));
	std::erase(parcels.lying, parcel);
	parcels.data.erase(parcel.id);
}

auto csim::parcel_valid(Parcel const parcel) -> bool
{
	return impl_parcels().data.contains(parcel.id);
}

auto csim::parcel_data(Parcel const parcel) -> ParcelData const &
{
	return impl_parcels().data.at(parcel.id);
}

auto csim::parcels() -> srat::slice<Parcel const>
{
	std::vector<Parcel> const & lying = impl_parcels().lying;
	return { lying.data(), lying.size() };
}

auto csim::parcels_near(
	ZonePosition const & position,
	i32 const range
) -> std::vector<Parcel>
{
	std::vector<Parcel> near {};
	for (Parcel const parcel : impl_parcels().lying) {
		ZonePosition const & tile = parcel_data(parcel).tile;
		bool const within = (
			tile.zone.id == position.zone.id
			&& std::abs(tile.position.x - position.position.x) <= range
			&& std::abs(tile.position.y - position.position.y) <= range
		);
		if (within) { near.emplace_back(parcel); }
	}
	return near;
}

auto csim::parcels_clear() -> void
{
	ImplParcels & parcels = impl_parcels();
	parcels.lying.clear();
	parcels.data.clear();
	parcels.next = 1u;
}
