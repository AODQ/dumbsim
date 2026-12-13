#include <city/city-template-impl.hpp>

#include <algorithm>
#include <format>

// -----------------------------------------------------------------------------
// -- drawing
// -----------------------------------------------------------------------------

auto impl_city_box(
	i32 const x,
	i32 const y,
	i32 const w,
	i32 const h
) -> i32bbox2
{
	return { { x, y }, { x + w - 1, y + h - 1 } };
}

auto impl_city_paint(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	csim::Tile const & tile
) -> void
{
	// -- skip empty boxes
	if (bounds.max.x < bounds.min.x || bounds.max.y < bounds.min.y) { return; }
	csim::CityPaint const paint { .bounds = bounds, .tile = tile };
	if (floor == csim::skCityFloorGround) {
		building.ground.emplace_back(paint);
		return;
	}
	building.floors[static_cast<usize>(floor)].paints.emplace_back(paint);
}

auto impl_city_dot(
	csim::CityBuilding & building,
	i32 const floor,
	i32v2 const at,
	csim::Tile const & tile
) -> void
{
	impl_city_paint(building, floor, { at, at }, tile);
}

auto impl_city_walls(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	srat::slice<i32v2 const> const doors,
	csim::Tile const & inside
) -> void
{
	// -- walls with the floor inside
	impl_city_paint(building, floor, bounds, skImplCityWall);
	impl_city_paint(
		building,
		floor,
		{ bounds.min + i32v2 { 1, 1 }, bounds.max - i32v2 { 1, 1 } },
		inside
	);

	// -- doors
	for (i32v2 const door : doors) {
		impl_city_dot(building, floor, door, skImplCityDoor);
	}
}

auto impl_city_floor(
	csim::CityBuilding & building,
	i32 const level,
	std::string const & name,
	i32bbox2 const bounds,
	csim::Tile const & fill
) -> i32
{
	building.floors.emplace_back(
		csim::CityFloor {
			.level = level,
			.name = name,
			.bounds = bounds,
			.fill = fill,
			.paints = {},
		}
	);
	return static_cast<i32>(building.floors.size()) - 1;
}

auto impl_city_site(
	csim::CityBuilding & building,
	csim::CitySite const & site
) -> u32
{
	building.sites.emplace_back(site);
	return static_cast<u32>(building.sites.size()) - 1u;
}

auto impl_city_area(
	csim::CityBuilding & building,
	i32 const floor,
	i32bbox2 const bounds,
	std::string const & name,
	csim::WorldSiteAreaRole const role,
	u32 const site
) -> void
{
	building.areas.emplace_back(
		csim::CityArea {
			.floor = floor,
			.bounds = bounds,
			.name = name,
			.role = role,
			.site = site,
		}
	);
}

auto impl_city_stairs(
	csim::CityBuilding & building,
	i32 const floorA,
	i32v2 const positionA,
	i32 const floorB,
	i32v2 const positionB
) -> void
{
	building.stairs.emplace_back(
		csim::CityStairs {
			.floorA = floorA,
			.positionA = positionA,
			.floorB = floorB,
			.positionB = positionB,
		}
	);
}

auto impl_city_site_place(
	std::string const & name,
	csim::WorldSiteKind const kind,
	csim::CitySitePurpose const purpose
) -> csim::CitySite
{
	return csim::CitySite {
		.name = name,
		.kind = kind,
		.purpose = purpose,
		.residents = 0u,
		.venue = csim::VenueKind::Square,
		.venueSize = 0u,
		.faith = csim::Faith::None,
	};
}

auto impl_city_site_venue(
	std::string const & name,
	csim::VenueKind const kind,
	u32 const size
) -> csim::CitySite
{
	csim::CitySite site = impl_city_site_place(
		name,
		csim::WorldSiteKind::Meeting,
		csim::CitySitePurpose::Venue
	);
	site.venue = kind;
	site.venueSize = size;
	return site;
}

auto impl_city_stream(
	csim::CityTemplateInfo const & info,
	u64 const tag
) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = info.seed,
			.time = 0u,
			.entity = info.lotIndex,
			.tag = tag,
		}
	);
}

auto impl_city_pick(
	csim::SampleStream & stream,
	i32 const low,
	i32 const high
) -> i32
{
	if (high <= low) { return low; }
	return static_cast<i32>(
		stream.nextU32Range(static_cast<u32>(low), static_cast<u32>(high) + 1u)
	);
}

auto impl_city_driveway(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	i32 const x,
	i32 const width
) -> void
{
	impl_city_paint(
		building,
		csim::skCityFloorGround,
		{ { x, -info.sidewalk }, { x + width - 1, -1 } },
		skImplCityParking
	);
}

auto impl_city_parking(
	csim::CityBuilding & building,
	i32bbox2 const bounds
) -> void
{
	// -- asphalt, with wheel stops at the back of each stall
	impl_city_paint(
		building,
		csim::skCityFloorGround,
		bounds,
		skImplCityParking
	);
	i32 const stall = 3;
	for (i32 x = bounds.min.x + 1; x + stall - 1 < bounds.max.x; x += stall) {
		impl_city_dot(
			building,
			csim::skCityFloorGround,
			{ x + 1, bounds.max.y },
			skImplCityStone
		);
	}
}

auto impl_city_newsstand(
	csim::CityBuilding & building,
	std::string const & name,
	i32v2 const counter
) -> void
{
	impl_city_paint(
		building,
		csim::skCityFloorGround,
		{ counter, counter + i32v2 { 2, 0 } },
		skImplCityFurniture
	);
	u32 const site = impl_city_site(
		building,
		impl_city_site_venue(name, csim::VenueKind::Newsstand, 1u)
	);
	impl_city_area(
		building,
		csim::skCityFloorGround,
		{ counter - i32v2 { 1, 2 }, counter + i32v2 { 3, -1 } },
		name,
		csim::WorldSiteAreaRole::General,
		site
	);
}

auto impl_city_hall(
	csim::CityBuilding & building,
	i32bbox2 const bounds,
	csim::CitySite const & site,
	i32v2 const furniture,
	i32v2 const furniturePitch
) -> u32
{
	// -- room, with double doors in the middle of the front wall
	i32 const doorX = (bounds.min.x + bounds.max.x) / 2;
	srat::array<i32v2, 2> const doors {{
		{ doorX, bounds.min.y },
		{ doorX + 1, bounds.min.y },
	}};
	i32 const ground = csim::skCityFloorGround;
	impl_city_walls(building, ground, bounds, { doors.ptr(), doors.size() });
	for (i32 const side : { -3, 4 }) {
		i32v2 const window { doorX + side, bounds.min.y };
		if (window.x > bounds.min.x + 1 && window.x < bounds.max.x - 1) {
			impl_city_dot(building, ground, window, skImplCityWindow);
		}
	}
	u32 const index = impl_city_site(building, site);
	impl_city_area(
		building,
		ground,
		{ bounds.min + i32v2 { 1, 1 }, bounds.max - i32v2 { 1, 1 } },
		site.name,
		(
			site.kind == csim::WorldSiteKind::Workplace
			? csim::WorldSiteAreaRole::Desks
			: csim::WorldSiteAreaRole::General
		),
		index
	);

	// -- furniture, with room along the walls and from the doors
	i32 const margin = 3;
	i32v2 const last = bounds.max - i32v2 { margin, margin };
	for (
		i32 y = bounds.min.y + margin;
		y + furniture.y - 1 <= last.y;
		y += furniturePitch.y
	) {
		for (
			i32 x = bounds.min.x + margin;
			x + furniture.x - 1 <= last.x;
			x += furniturePitch.x
		) {
			bool const inWay = x <= doorX + 1 && x + furniture.x - 1 >= doorX;
			if (inWay) { continue; }
			impl_city_paint(
				building,
				ground,
				{ { x, y }, i32v2 { x, y } + furniture - i32v2 { 1, 1 } },
				skImplCityFurniture
			);
		}
	}
	return index;
}

// -----------------------------------------------------------------------------
// -- homes
// -----------------------------------------------------------------------------

auto impl_city_house(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	i32bbox2 const bounds,
	u32 const residents
) -> void
{
	i32 const ground = csim::skCityFloorGround;
	i32v2 const min = bounds.min;
	i32v2 const max = bounds.max;
	i32 const width = max.x - min.x + 1;
	i32 const depth = max.y - min.y + 1;

	// -- walls, door in the front between windows
	i32v2 const door { min.x + width / 2, min.y };
	impl_city_walls(building, ground, bounds, { &door, 1u });
	for (i32 const side : { -3, 3 }) {
		i32v2 const window = door + i32v2 { side, 0 };
		if (window.x > min.x && window.x < max.x) {
			impl_city_dot(building, ground, window, skImplCityWindow);
		}
	}

	// -- a site of its own
	u32 const site = impl_city_site(
		building,
		csim::CitySite {
			.name = info.name,
			.kind = csim::WorldSiteKind::Home,
			.purpose = csim::CitySitePurpose::Home,
			.residents = residents,
			.venue = csim::VenueKind::Square,
			.venueSize = 0u,
			.faith = csim::Faith::None,
		}
	);

	// -- one floor, with a bedroom behind a wall open at the back
	bool const upstairs = residents > 2u;
	if (!upstairs) {
		i32 const wall = max.x - 4;
		impl_city_paint(
			building,
			ground,
			{ { wall, min.y + 1 }, { wall, max.y - 2 } },
			skImplCityWall
		);
		impl_city_area(
			building,
			ground,
			{ min + i32v2 { 1, 1 }, { wall - 1, max.y - 1 } },
			info.name,
			csim::WorldSiteAreaRole::General,
			site
		);
		impl_city_area(
			building,
			ground,
			{ { wall + 1, min.y + 1 }, max - i32v2 { 1, 1 } },
			"bedroom",
			csim::WorldSiteAreaRole::Bedroom,
			site
		);
		impl_city_dot(
			building,
			ground,
			{ min.x + (wall - min.x) / 2, min.y + depth / 2 },
			skImplCityFurniture
		);
		return;
	}

	// -- or bedrooms upstairs, the stairs along the left wall
	impl_city_area(
		building,
		ground,
		{ min + i32v2 { 2, 1 }, max - i32v2 { 1, 1 } },
		info.name,
		csim::WorldSiteAreaRole::General,
		site
	);
	impl_city_paint(
		building,
		ground,
		{
			min + i32v2 { width / 2, depth / 2 },
			min + i32v2 { width / 2 + 1, depth / 2 }
		},
		skImplCityFurniture
	);
	i32 const floor = impl_city_floor(
		building,
		1,
		info.name + " upstairs",
		bounds,
		skImplCityWood
	);
	impl_city_walls(building, floor, bounds, {});
	i32 const stairsY = min.y + 3;
	i32 const middle = min.x + width / 2;
	impl_city_paint(
		building,
		floor,
		{ { middle, min.y + 1 }, { middle, stairsY - 1 } },
		skImplCityWall
	);
	impl_city_paint(
		building,
		floor,
		{ { middle, stairsY + 2 }, { middle, max.y - 1 } },
		skImplCityWall
	);
	for (i32 const y : { stairsY, stairsY + 1 }) {
		impl_city_stairs(
			building,
			ground,
			{ min.x + 1, y },
			floor,
			{ min.x + 1, y }
		);
	}
	impl_city_area(
		building,
		floor,
		{ min + i32v2 { 2, 1 }, max - i32v2 { 1, 1 } },
		"bedrooms",
		csim::WorldSiteAreaRole::Bedroom,
		site
	);
}

// returns the fence a yard of the wealth is closed off with
static
auto impl_city_fence(u32 const wealth) -> csim::Tile
{
	if (wealth >= 680u) { return skImplCityHedge; }
	if (wealth >= 330u) { return skImplCityPicket; }
	return skImplCityChainlink;
}

auto impl_city_template_house(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-house")
	);
	u32 const residents = stream.nextU32Range(1u, 9u);

	// -- at the back of the lot, a front yard before it
	i32 const sideGap = frame.x >= 16 ? 2 : 1;
	i32 const width = i32_min(frame.x - sideGap * 2, 14);
	i32 const depth = i32_min(frame.y - 4, residents > 4u ? 12 : 10);
	i32 const left = (frame.x - width) / 2;
	i32 const yard = frame.y - depth;
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityLawn
	);
	impl_city_house(
		building,
		info,
		impl_city_box(left, yard, width, depth),
		residents
	);

	// -- a path from the gate to the door
	i32 const doorX = left + width / 2;
	impl_city_paint(
		building,
		ground,
		{ { doorX, 0 }, { doorX, yard - 1 } },
		skImplCityConcrete
	);

	// -- fenced along the street and from the neighbours, leaving a gate
	csim::Tile const fence = impl_city_fence(info.lot->wealth);
	impl_city_paint(building, ground, { { 0, 0 }, { doorX - 1, 0 } }, fence);
	impl_city_paint(
		building,
		ground,
		{ { doorX + 1, 0 }, { frame.x - 1, 0 } },
		fence
	);
	impl_city_paint(building, ground, { { 0, 1 }, { 0, yard - 1 } }, fence);
	if (info.lot->corner) {
		impl_city_paint(
			building,
			ground,
			{ { frame.x - 1, 1 }, { frame.x - 1, yard - 1 } },
			fence
		);
	}

	// -- trees in the yards of the wealthy
	if (info.lot->wealth >= 600u && yard >= 5) {
		impl_city_dot(building, ground, { 2, 2 }, skImplCityHedge);
		impl_city_dot(building, ground, { frame.x - 3, 2 }, skImplCityHedge);
	}
	return building;
}

auto impl_city_template_farm(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-farm")
	);
	u32 const residents = stream.nextU32Range(2u, 7u);

	// -- a farmyard by the road
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityGrass
	);
	i32 const yard = i32_min(22, frame.y);
	impl_city_house(building, info, impl_city_box(3, 6, 12, 10), residents);
	impl_city_paint(
		building,
		ground,
		{ { 9, 0 }, { 9, 5 } },
		skImplCityConcrete
	);

	// -- the barn, where the household works
	i32 const barnLeft = frame.x - 18;
	std::string const barn = info.name + " barn";
	(void)impl_city_hall(
		building,
		impl_city_box(barnLeft, 3, 15, 12),
		impl_city_site_place(
			barn,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::Office
		),
		{ 2, 1 },
		{ 5, 4 }
	);

	// -- rows of crops behind, fenced in
	if (frame.y - yard >= 8) {
		i32bbox2 const field { { 1, yard + 1 }, { frame.x - 2, frame.y - 2 } };
		impl_city_paint(
			building,
			ground,
			{ field.min - i32v2 { 1, 1 }, field.max + i32v2 { 1, 1 } },
			skImplCityPicket
		);
		impl_city_paint(building, ground, field, skImplCityGrass);
		for (i32 y = field.min.y; y <= field.max.y; y += 2) {
			impl_city_paint(
				building,
				ground,
				{ { field.min.x, y }, { field.max.x, y } },
				skImplCitySoil
			);
		}
		impl_city_dot(building, ground, { frame.x / 2, yard }, skImplCityGrass);
	}
	return building;
}

auto impl_city_slab(
	csim::CityBuilding & building,
	csim::CityTemplateInfo const & info,
	ImplCitySlabInfo const & slab
) -> void
{
	i32 const ground = csim::skCityFloorGround;

	// -- positions along and across the slab, turned when it runs down
	bool const down = slab.down;
	i32v2 const corner = slab.bounds.min;
	auto const at = [&](i32 const along, i32 const across) {
		return down ? corner + i32v2 {
			across,
			along
		} : corner + i32v2 { along, across };
	};
	auto const box = [&](
		i32 const a0,
		i32 const b0,
		i32 const a1,
		i32 const b1
	) {
		i32v2 const p = at(a0, b0);
		i32v2 const q = at(a1, b1);
		return i32bbox2 {
			{ i32_min(p.x, q.x), i32_min(p.y, q.y) },
			{ i32_max(p.x, q.x), i32_max(p.y, q.y) },
		};
	};
	i32v2 const size = slab.bounds.max - slab.bounds.min + i32v2 { 1, 1 };
	i32 const length = down ? size.y : size.x;
	i32 const across = down ? size.x : size.y;
	i32 const last = length - 1;
	i32 const back = across - 1;

	// -- the ground: a lobby with doors on both sides, and a shop past it
	i32 const lobbyEnd = slab.groundSite ? 11 : last - 1;
	i32 const lobbyDoor = slab.groundSite ? 6 : length / 2;
	srat::array<i32v2, 4> const doors {{
		at(lobbyDoor, 0), at(lobbyDoor + 1, 0),
		at(lobbyDoor, back), at(lobbyDoor + 1, back),
	}};
	impl_city_walls(
		building,
		ground,
		box(0, 0, last, back),
		{ doors.ptr(), doors.size() }
	);
	for (i32 along = 4; along < last - 1; along += 4) {
		bool const nearDoor = along >= lobbyDoor - 1 && along <= lobbyDoor + 2;
		if (nearDoor) { continue; }
		impl_city_dot(building, ground, at(along, 0), skImplCityWindow);
		impl_city_dot(building, ground, at(along, back), skImplCityWindow);
	}
	if (slab.groundSite) {
		// -- its own room, with doors onto the street
		impl_city_paint(
			building,
			ground,
			box(lobbyEnd + 1, 1, lobbyEnd + 1, back - 1),
			skImplCityWall
		);
		i32 const shopDoor = (lobbyEnd + 2 + last - 1) / 2;
		impl_city_dot(building, ground, at(shopDoor, 0), skImplCityDoor);
		impl_city_dot(building, ground, at(shopDoor + 1, 0), skImplCityDoor);
		u32 const site = impl_city_site(building, *slab.groundSite);
		impl_city_area(
			building,
			ground,
			box(lobbyEnd + 2, 1, last - 1, back - 1),
			slab.groundSite->name,
			(
				slab.groundSite->kind == csim::WorldSiteKind::Store
				? csim::WorldSiteAreaRole::General
				: csim::WorldSiteAreaRole::General
			),
			site
		);
		for (i32 along = lobbyEnd + 4; along < last - 2; along += 4) {
			for (i32 row = 4; row < back - 2; row += 4) {
				impl_city_dot(
					building,
					ground,
					at(along, row),
					skImplCityFurniture
				);
			}
		}
	}

	// -- floors of rooms along both sides of a corridor
	i32 const corridorLow = across / 2 - 1;
	i32 const wallLow = corridorLow - 1;
	i32 const wallHigh = corridorLow + 2;
	i32 const pitch = 5;
	i32 const roomsFrom = 4;
	i32 const columns = (last - roomsFrom) / pitch;
	i32 below = ground;
	for (u32 level = 1u; level <= slab.floors; ++level) {
		std::string const floorName = std::format(
			"{} floor {}",
			slab.name,
			level
		);
		i32 const floor = impl_city_floor(
			building,
			static_cast<i32>(level),
			floorName,
			slab.bounds,
			skImplCityWood
		);
		impl_city_walls(building, floor, box(0, 0, last, back), {});
		for (i32 along = 4; along < last - 1; along += 4) {
			impl_city_dot(building, floor, at(along, 0), skImplCityWindow);
			impl_city_dot(building, floor, at(along, back), skImplCityWindow);
		}

		// -- stairs from the floor below, by turns at either side
		i32 const first = level % 2u == 0u ? 1 : back - 4;
		for (i32 row = first; row < first + 4; ++row) {
			impl_city_stairs(building, below, at(2, row), floor, at(2, row));
		}

		// -- rooms both sides of the corridor
		impl_city_paint(
			building,
			floor,
			box(roomsFrom, wallLow, last, wallLow),
			skImplCityWall
		);
		impl_city_paint(
			building,
			floor,
			box(roomsFrom, wallHigh, last, wallHigh),
			skImplCityWall
		);
		for (bool const near : { true, false }) {
			i32 const top = near ? 1 : wallHigh + 1;
			i32 const bottom = near ? wallLow - 1 : back - 1;
			i32 const wall = near ? wallLow : wallHigh;
			for (i32 column = 0; column < columns; ++column) {
				i32 const left = roomsFrom + column * pitch;
				impl_city_paint(
					building,
					floor,
					box(left, top, left, bottom),
					skImplCityWall
				);
				impl_city_dot(building, floor, at(left + 2, wall), skImplCityDoor);
				i32bbox2 const room = box(left + 1, top, left + pitch - 1, bottom);
				i32 const unit = column * 2 + (near ? 1 : 2);
				std::string const name = (
					slab.roomsOf || info.address.empty()
					? std::format("{} {}{:02}", slab.name, level, unit)
					: std::format("flat {}{:02}, {}", level, unit, info.address)
				);
				if (slab.roomsOf) {
					impl_city_area(
						building,
						floor,
						room,
						name,
						csim::WorldSiteAreaRole::Bedroom,
						*slab.roomsOf
					);
					continue;
				}
				csim::SampleStream stream = csim::SampleStream::create(
					csim::SampleStreamCreateInfo {
						.worldSeed = info.seed,
						.time = level,
						.entity = static_cast<u64>(
							info.lotIndex
						) * 4096u + static_cast<u64>(
							column * 2 + (near ? 1 : 2)
						) + static_cast<u64>(
							corner.x
						) * 7u + static_cast<u64>(corner.y) * 13u,
						.tag = csim::hash_tag("city-flat-residents"),
					}
				);
				u32 const site = impl_city_site(
					building,
					csim::CitySite {
						.name = name,
						.kind = csim::WorldSiteKind::Home,
						.purpose = csim::CitySitePurpose::Home,
						.residents = stream.nextU32Range(1u, 3u),
						.venue = csim::VenueKind::Square,
						.venueSize = 0u,
						.faith = csim::Faith::None,
					}
				);
				impl_city_area(
					building,
					floor,
					room,
					name,
					csim::WorldSiteAreaRole::General,
					site
				);
			}
		}
		below = floor;
	}
}

// returns the site below flats for the use, if it is one
static
auto impl_city_ground_site(
	csim::CityTemplateInfo const & info
) -> std::optional<csim::CitySite>
{
	if (!info.groundUse) { return std::nullopt; }
	switch (*info.groundUse) {
		case csim::CityUse::Tavern:
			return impl_city_site_venue(
				info.groundName,
				csim::VenueKind::Tavern,
				info.venueSize
			);
		case csim::CityUse::Cafe:
			return impl_city_site_venue(
				info.groundName,
				csim::VenueKind::Cafe,
				info.venueSize
			);
		case csim::CityUse::Restaurant:
			return impl_city_site_venue(
				info.groundName,
				csim::VenueKind::Restaurant,
				info.venueSize
			);
		case csim::CityUse::CornerStore:
			return impl_city_site_place(
				info.groundName,
				csim::WorldSiteKind::Store,
				csim::CitySitePurpose::Store
			);
		default: return std::nullopt;
	}
}

// the depth of a slab of flats
static constexpr i32 skImplCitySlabDepth = 18;

auto impl_city_template_apartments(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-apartments")
	);
	u32 const floors = static_cast<u32>(
		info.lot->density >= 700u ? impl_city_pick(
			stream,
			5,
			7
		) : impl_city_pick(stream, 3, 5)
	);
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const slab = skImplCitySlabDepth;
	std::optional<csim::CitySite> const shop = impl_city_ground_site(info);

	// -- a single slab along the street on narrow lots
	bool const courtyard = frame.y >= slab * 2 + 6 && frame.x >= 24;
	if (!courtyard) {
		i32 const depth = i32_min(slab, frame.y);
		impl_city_slab(
			building,
			info,
			ImplCitySlabInfo {
				.bounds = impl_city_box(0, 0, frame.x, depth),
				.down = false,
				.floors = floors,
				.name = info.name,
				.roomsOf = std::nullopt,
				.groundSite = shop,
			}
		);
		return building;
	}

	// -- or slabs around a courtyard, front and back, and down both sides when
	//   there is room
	impl_city_slab(
		building,
		info,
		ImplCitySlabInfo {
			.bounds = impl_city_box(0, 0, frame.x, slab),
			.down = false,
			.floors = floors,
			.name = info.name + " north",
			.roomsOf = std::nullopt,
			.groundSite = shop,
		}
	);
	impl_city_slab(
		building,
		info,
		ImplCitySlabInfo {
			.bounds = impl_city_box(0, frame.y - slab, frame.x, slab),
			.down = false,
			.floors = floors,
			.name = info.name + " south",
			.roomsOf = std::nullopt,
			.groundSite = std::nullopt,
		}
	);
	i32 const sideLength = frame.y - slab * 2;
	bool const sides = sideLength >= 14 && frame.x >= slab * 2 + 6;
	if (sides) {
		for (bool const west : { true, false }) {
			impl_city_slab(
				building,
				info,
				ImplCitySlabInfo {
					.bounds = impl_city_box(
						west ? 0 : frame.x - slab,
						slab,
						slab,
						sideLength
					),
					.down = true,
					.floors = floors,
					.name = info.name + (west ? " west" : " east"),
					.roomsOf = std::nullopt,
					.groundSite = std::nullopt,
				}
			);
		}
	} else {
		// -- garden walls closing it off
		impl_city_paint(
			building,
			ground,
			{ { 0, slab }, { 0, frame.y - slab - 1 } },
			skImplCityWall
		);
		impl_city_paint(
			building,
			ground,
			{ { frame.x - 1, slab }, { frame.x - 1, frame.y - slab - 1 } },
			skImplCityWall
		);
	}

	// -- the courtyard, only reached through the buildings
	i32 const inset = sides ? slab : 1;
	i32bbox2 const yard {
		{ inset, slab },
		{ frame.x - 1 - inset, frame.y - slab - 1 },
	};
	impl_city_paint(building, ground, yard, skImplCityGrass);
	impl_city_dot(building, ground, yard.min + i32v2 { 1, 1 }, skImplCityHedge);
	impl_city_dot(
		building,
		ground,
		{ yard.max.x - 1, yard.min.y + 1 },
		skImplCityHedge
	);
	impl_city_dot(
		building,
		ground,
		{ yard.min.x + 1, yard.max.y - 1 },
		skImplCityHedge
	);
	impl_city_dot(building, ground, yard.max - i32v2 { 1, 1 }, skImplCityHedge);
	i32v2 const middle = csim::city_box_middle(yard);
	impl_city_paint(
		building,
		ground,
		{ middle - i32v2 { 1, 0 }, middle + i32v2 { 1, 0 } },
		skImplCityFurniture
	);
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { middle + i32v2 { -1, 1 }, middle + i32v2 { 1, 2 } },
			.name = info.name + " courtyard",
			.purpose = csim::CityRegionPurpose::Stroll,
		}
	);
	return building;
}

auto impl_city_template_residential_tower(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-tower")
	);
	u32 const floors = static_cast<u32>(impl_city_pick(stream, 9, 13));

	// -- a forecourt with planters before it
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const depth = i32_min(skImplCitySlabDepth, frame.y - 2);
	i32 const width = i32_min(frame.x - 2, 40);
	i32 const left = (frame.x - width) / 2;
	i32 const top = frame.y - depth;
	impl_city_slab(
		building,
		info,
		ImplCitySlabInfo {
			.bounds = impl_city_box(left, top, width, depth),
			.down = false,
			.floors = floors,
			.name = info.name,
			.roomsOf = std::nullopt,
			.groundSite = impl_city_ground_site(info),
		}
	);
	impl_city_paint(building, ground, { { 1, 1 }, { 2, 2 } }, skImplCityHedge);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 3, 1 }, { frame.x - 2, 2 } },
		skImplCityHedge
	);
	return building;
}

// -----------------------------------------------------------------------------
// -- palettes
// -----------------------------------------------------------------------------

// what a building's walls and floors are made of
struct ImplCityPalette {
	csim::TileMaterial wall;
	csim::TileMaterial floor;
};

// returns what the building is made of, from what it is for, with homes
//   varying from one to the next by how wealthy their street is
static
auto impl_city_palette(csim::CityTemplateInfo const & info) -> ImplCityPalette
{
	using csim::CityUse;
	using M = csim::TileMaterial;
	csim::SampleStream stream = (
		impl_city_stream(info, csim::hash_tag("city-palette"))
	);
	auto const pick = [&](std::initializer_list<M> const choices) {
		u32 const at = stream.nextU32Range(
			0u,
			static_cast<u32>(choices.size())
		);
		return *(choices.begin() + at);
	};
	u32 const wealth = info.lot->wealth;
	switch (info.use) {
		case CityUse::House: {
			M const wall = (
				wealth >= 680u ? pick({ M::Plaster, M::Stone })
				: wealth >= 330u ? pick({ M::Brick, M::Plaster, M::Wood })
				: pick({ M::Brick, M::Wood })
			);
			return { wall, pick({ M::Wood, M::Carpet, M::Tiles }) };
		}
		case CityUse::Farm: return { M::Wood, M::Wood };
		case CityUse::Apartments: {
			M const wall = pick({ M::Brick, M::Plaster });
			return { wall, pick({ M::Wood, M::Carpet }) };
		}
		case CityUse::ResidentialTower:
			return { pick({ M::Steel, M::Plaster }), M::Carpet };
		case CityUse::Office:
		case CityUse::OfficeTower:
			return { M::Steel, M::Carpet };
		case CityUse::Hotel: return { M::Plaster, M::Carpet };
		case CityUse::ParcelDepot:
		case CityUse::Warehouse:
			return { M::Steel, M::Tiles };
		case CityUse::CornerStore:
		case CityUse::Supermarket:
		case CityUse::StripMall:
			return { M::Plaster, M::Tiles };
		case CityUse::Mall: return { M::Stone, M::Tiles };
		case CityUse::Tavern: return { M::Brick, M::Wood };
		case CityUse::Cafe: return { M::Plaster, M::Tiles };
		case CityUse::Restaurant: return { M::Brick, M::Tiles };
		case CityUse::GamesHall: return { M::Steel, M::Carpet };
		case CityUse::PoliceStation: return { M::Stone, M::Tiles };
		case CityUse::CityHall: return { M::Stone, M::Carpet };
		case CityUse::Church: return { M::Stone, M::Carpet };
		default: break;
	}
	return { M::Brick, M::Wood };
}

// remakes the building's brick walls and wooden floors out of the palette
static
auto impl_city_palette_apply(
	csim::CityBuilding & building,
	ImplCityPalette const & palette
) -> void
{
	auto const recolor = [&](csim::Tile & tile) {
		if (tile == skImplCityWall) { tile.material = palette.wall; }
		if (tile == skImplCityWood) { tile.material = palette.floor; }
	};
	for (csim::CityPaint & paint : building.ground) { recolor(paint.tile); }
	for (csim::CityFloor & floor : building.floors) {
		recolor(floor.fill);
		for (csim::CityPaint & paint : floor.paints) { recolor(paint.tile); }
	}
}

// -----------------------------------------------------------------------------
// -- city templates
// -----------------------------------------------------------------------------

auto csim::city_template_build(CityTemplateInfo const & info) -> CityBuilding
{
	auto const build = [&]() -> CityBuilding {
		switch (info.use) {
			case CityUse::House: return impl_city_template_house(info);
			case CityUse::Apartments: return impl_city_template_apartments(info);
			case CityUse::ResidentialTower:
				return impl_city_template_residential_tower(info);
			case CityUse::Farm: return impl_city_template_farm(info);
			case CityUse::Office:
			case CityUse::OfficeTower:
				return impl_city_template_office(info);
			case CityUse::ParcelDepot: return impl_city_template_parcel_depot(
				info
			);
			case CityUse::Warehouse: return impl_city_template_warehouse(info);
			case CityUse::Hotel: return impl_city_template_hotel(info);
			case CityUse::CornerStore: return impl_city_template_corner_store(
				info
			);
			case CityUse::Supermarket: return impl_city_template_supermarket(info);
			case CityUse::StripMall: return impl_city_template_strip_mall(info);
			case CityUse::Mall: return impl_city_template_mall(info);
			case CityUse::Tavern:
			case CityUse::Cafe:
			case CityUse::Restaurant:
			case CityUse::GamesHall:
				return impl_city_template_venue(info);
			case CityUse::PoliceStation:
				return impl_city_template_police_station(info);
			case CityUse::CityHall:
				return impl_city_template_city_hall(info);
			case CityUse::Church: return impl_city_template_church(info);
			case CityUse::Park: return impl_city_template_park(info);
			case CityUse::SportsField: return impl_city_template_sports_field(
				info
			);
			case CityUse::Square: return impl_city_template_square(info);
			case CityUse::ParkingLot: return impl_city_template_parking_lot(info);
			case CityUse::Vacant: return impl_city_template_vacant(info);
			case CityUse::ConstructionSite: return impl_city_template_construction(
				info
			);
		}
		return {};
	};
	CityBuilding building = build();
	impl_city_palette_apply(building, impl_city_palette(info));
	building.lot = info.lotIndex;
	building.use = info.use;
	building.name = info.name;
	return building;
}

auto csim::city_template_frame_min(CityUse const use) -> i32v2
{
	switch (use) {
		case CityUse::House: return { 11, 14 };
		case CityUse::Apartments: return { 22, 18 };
		case CityUse::ResidentialTower: return { 22, 20 };
		case CityUse::Farm: return { 36, 22 };
		case CityUse::Office: return { 20, 16 };
		case CityUse::OfficeTower: return { 20, 20 };
		case CityUse::ParcelDepot: return { 16, 18 };
		case CityUse::Warehouse: return { 22, 20 };
		case CityUse::Hotel: return { 24, 22 };
		case CityUse::CornerStore: return { 12, 12 };
		case CityUse::Supermarket: return { 32, 30 };
		case CityUse::StripMall: return { 36, 26 };
		case CityUse::Mall: return { 48, 40 };
		case CityUse::Tavern: return { 16, 16 };
		case CityUse::Cafe: return { 12, 14 };
		case CityUse::Restaurant: return { 16, 16 };
		case CityUse::GamesHall: return { 22, 18 };
		case CityUse::PoliceStation: return { 20, 18 };
		case CityUse::CityHall: return { 20, 18 };
		case CityUse::Church: return { 22, 18 };
		case CityUse::Park: return { 24, 20 };
		case CityUse::SportsField: return { 40, 34 };
		case CityUse::Square: return { 20, 18 };
		case CityUse::ParkingLot: return { 12, 12 };
		case CityUse::Vacant: return { 1, 1 };
		case CityUse::ConstructionSite: return { 12, 12 };
	}
	return { 1, 1 };
}
