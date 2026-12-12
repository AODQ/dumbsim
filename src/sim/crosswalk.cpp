#include <sim/crosswalk.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// longest a crosswalk is held while people are still on it, and how long it
//   stays open once let go
static constexpr csim::CalendarDuration skImplCrosswalkHeldMax { 20u };
static constexpr csim::CalendarDuration skImplCrosswalkOpen { 8u };

struct ImplCrosswalkData {
	csim::CrosswalkCreateInfo info;
	// id of the vehicle holding it, or zero
	u64 vehicle;
	csim::CalendarTimestamp heldSince;
	csim::CalendarTimestamp openUntil;
};

static constexpr u32 skImplCrosswalkMaxCount = 1u << 14u;

using ImplCrosswalkPool = // (
	srat::HandlePool<csim::Crosswalk, ImplCrosswalkData>
; // )

static
auto impl_crosswalk_pool() -> ImplCrosswalkPool &
{
	static ImplCrosswalkPool sPool = (
		ImplCrosswalkPool::create(skImplCrosswalkMaxCount, "crosswalk")
	);
	return sPool;
}

// every live crosswalk, in creation order
static
auto impl_crosswalks() -> std::vector<csim::Crosswalk> &
{
	static std::vector<csim::Crosswalk> sCrosswalks {};
	return sCrosswalks;
}

// the crosswalk on each tile, by zone id and then by position
using ImplCrosswalkTiles = std::unordered_map<u64, csim::Crosswalk>;

static
auto impl_crosswalk_tiles(
) -> std::unordered_map<u64, ImplCrosswalkTiles> &
{
	static std::unordered_map<u64, ImplCrosswalkTiles> sTiles {};
	return sTiles;
}

static
auto impl_crosswalk_tile_key(i32v2 const position) -> u64
{
	u64 const x = static_cast<u32>(position.x);
	u64 const y = static_cast<u32>(position.y);
	return x | y << 32u;
}

static
auto impl_crosswalk_data(
	csim::Crosswalk const crosswalk
) -> ImplCrosswalkData &
{
	ImplCrosswalkData * const data = impl_crosswalk_pool().get(crosswalk);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// calls the function with every position on the crosswalk
template <typename Fn>
static
auto impl_crosswalk_each_tile(
	csim::CrosswalkCreateInfo const & info,
	Fn const & fn
) -> void
{
	for (i32 y = info.bounds.min.y; y <= info.bounds.max.y; ++y) {
		for (i32 x = info.bounds.min.x; x <= info.bounds.max.x; ++x) {
			fn(i32v2 { x, y });
		}
	}
}

// -----------------------------------------------------------------------------
// -- crosswalk
// -----------------------------------------------------------------------------

auto csim::crosswalk_create(
	CrosswalkCreateInfo const & createInfo,
	std::source_location const loc
) -> Crosswalk
{
	Crosswalk const crosswalk = (
		impl_crosswalk_pool().allocate(
			ImplCrosswalkData {
				.info = createInfo,
				.vehicle = 0u,
				.heldSince = {},
				.openUntil = {},
			},
			loc
		)
	);
	impl_crosswalks().emplace_back(crosswalk);
	ImplCrosswalkTiles & tiles = impl_crosswalk_tiles()[createInfo.zone.id];
	impl_crosswalk_each_tile(createInfo, [&](i32v2 const position) {
		tiles.insert_or_assign(impl_crosswalk_tile_key(position), crosswalk);
	});
	return crosswalk;
}

auto csim::crosswalk_destroy(Crosswalk const crosswalk) -> void
{
	CrosswalkCreateInfo const info = impl_crosswalk_data(crosswalk).info;
	ImplCrosswalkTiles & tiles = impl_crosswalk_tiles()[info.zone.id];
	impl_crosswalk_each_tile(info, [&](i32v2 const position) {
		tiles.erase(impl_crosswalk_tile_key(position));
	});
	if (tiles.empty()) { impl_crosswalk_tiles().erase(info.zone.id); }
	std::erase(impl_crosswalks(), crosswalk);
	impl_crosswalk_pool().free(crosswalk);
}

auto csim::crosswalks() -> srat::slice<Crosswalk const>
{
	std::vector<Crosswalk> const & live = impl_crosswalks();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::crosswalk_info(
	Crosswalk const crosswalk
) -> CrosswalkCreateInfo const &
{
	return impl_crosswalk_data(crosswalk).info;
}

auto csim::crosswalk_at(
	ZonePosition const & position
) -> std::optional<Crosswalk>
{
	// -- most tiles aren't one
	Tile const tile = zone_tile(position.zone, position.position);
	if (tile.material != TileMaterial::Crosswalk) { return std::nullopt; }
	auto const zone = impl_crosswalk_tiles().find(position.zone.id);
	if (zone == impl_crosswalk_tiles().end()) { return std::nullopt; }
	auto const found = (
		zone->second.find(impl_crosswalk_tile_key(position.position))
	);
	if (found == zone->second.end()) { return std::nullopt; }
	return found->second;
}

auto csim::crosswalk_clear(Crosswalk const crosswalk) -> bool
{
	CrosswalkCreateInfo const & info = impl_crosswalk_data(crosswalk).info;
	bool clear = true;
	impl_crosswalk_each_tile(info, [&](i32v2 const position) {
		clear = clear && zone_occupant(info.zone, position) == skOccupantSentinel;
	});
	return clear;
}

// -----------------------------------------------------------------------------
// -- crosswalk lock
// -----------------------------------------------------------------------------

auto csim::crosswalk_lock(
	Crosswalk const crosswalk,
	u64 const vehicle,
	CalendarTimestamp const timestamp
) -> bool
{
	ImplCrosswalkData & data = impl_crosswalk_data(crosswalk);

	// -- taken already
	if (data.vehicle != 0u && data.vehicle != vehicle) { return false; }
	if (data.vehicle == vehicle) {
		bool const tooLong = (
			timestamp >= data.heldSince + skImplCrosswalkHeldMax
			&& !crosswalk_clear(crosswalk)
		);
		if (!tooLong) { return true; }
		crosswalk_unlock(crosswalk, vehicle, timestamp);
		return false;
	}

	// -- take it, unless it must stay open for now
	if (timestamp < data.openUntil) { return false; }
	data.vehicle = vehicle;
	data.heldSince = timestamp;
	return true;
}

auto csim::crosswalk_unlock(
	Crosswalk const crosswalk,
	u64 const vehicle,
	CalendarTimestamp const timestamp
) -> void
{
	ImplCrosswalkData & data = impl_crosswalk_data(crosswalk);
	if (data.vehicle != vehicle) { return; }
	data.vehicle = 0u;
	data.openUntil = timestamp + skImplCrosswalkOpen;
}

auto csim::crosswalk_lock_return(
	Crosswalk const crosswalk,
	u64 const vehicle
) -> void
{
	ImplCrosswalkData & data = impl_crosswalk_data(crosswalk);
	if (data.vehicle == vehicle) { data.vehicle = 0u; }
}

auto csim::crosswalk_locked(Crosswalk const crosswalk) -> bool
{
	return impl_crosswalk_data(crosswalk).vehicle != 0u;
}

auto csim::crosswalk_step_waits(
	ZonePosition const & from,
	ZonePosition const & to
) -> bool
{
	std::optional<Crosswalk> const entered = crosswalk_at(to);
	if (!entered || !crosswalk_locked(*entered)) { return false; }
	return crosswalk_at(from) != entered;
}
