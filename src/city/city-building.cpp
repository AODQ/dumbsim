#include <city/city-building.hpp>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns the world tile of a tile in the lot's frame
static
auto impl_city_place_tile(
	csim::CityLot const & lot,
	i32v2 const local
) -> i32v2
{
	i32v2 const min = lot.bounds.min;
	i32v2 const max = lot.bounds.max;
	switch (lot.front) {
		case csim::CitySide::Up: return { min.x + local.x, min.y + local.y };
		case csim::CitySide::Down: return { min.x + local.x, max.y - local.y };
		case csim::CitySide::Left: return { min.x + local.y, min.y + local.x };
		case csim::CitySide::Right: return { max.x - local.y, min.y + local.x };
	}
	return local;
}

// returns the world box of a box in the lot's frame
static
auto impl_city_place_box(
	csim::CityLot const & lot,
	i32bbox2 const local
) -> i32bbox2
{
	i32v2 const a = impl_city_place_tile(lot, local.min);
	i32v2 const b = impl_city_place_tile(lot, local.max);
	return {
		{ i32_min(a.x, b.x), i32_min(a.y, b.y) },
		{ i32_max(a.x, b.x), i32_max(a.y, b.y) },
	};
}

// returns the box moved back by the offset
static
auto impl_city_box_less(i32bbox2 const box, i32v2 const offset) -> i32bbox2
{
	return { box.min - offset, box.max - offset };
}

// -----------------------------------------------------------------------------
// -- city building
// -----------------------------------------------------------------------------

auto csim::city_building_place(
	CityBuilding & building,
	CityLot const & lot
) -> void
{
	// -- the ground
	for (CityPaint & paint : building.ground) {
		paint.bounds = impl_city_place_box(lot, paint.bounds);
	}
	for (CityRegion & region : building.regions) {
		region.bounds = impl_city_place_box(lot, region.bounds);
	}

	// -- each floor, from its own corner
	std::vector<i32v2> corners {};
	for (CityFloor & floor : building.floors) {
		floor.bounds = impl_city_place_box(lot, floor.bounds);
		i32v2 const corner = floor.bounds.min;
		corners.emplace_back(corner);
		for (CityPaint & paint : floor.paints) {
			paint.bounds = impl_city_box_less(
				impl_city_place_box(lot, paint.bounds),
				corner
			);
		}
	}
	auto const cornerOf = [&](i32 const floor) -> i32v2 {
		if (floor == skCityFloorGround) { return { 0, 0 }; }
		return corners[static_cast<usize>(floor)];
	};

	// -- areas and stairs, on whichever floor they are on
	for (CityArea & area : building.areas) {
		area.bounds = impl_city_box_less(
			impl_city_place_box(lot, area.bounds),
			cornerOf(area.floor)
		);
	}
	for (CityStairs & stairs : building.stairs) {
		stairs.positionA = (
			impl_city_place_tile(lot, stairs.positionA) - cornerOf(stairs.floorA)
		);
		stairs.positionB = (
			impl_city_place_tile(lot, stairs.positionB) - cornerOf(stairs.floorB)
		);
	}
}

auto csim::city_building_residents(CityBuilding const & building) -> u32
{
	u32 residents = 0u;
	for (CitySite const & site : building.sites) {
		residents += site.residents;
	}
	return residents;
}
