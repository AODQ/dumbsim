#include <city/city-template-impl.hpp>

#include <format>

// -----------------------------------------------------------------------------
// -- going out
// -----------------------------------------------------------------------------

auto impl_city_template_venue(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- how each kind is laid out: its hall, and the tables in it
	struct Layout {
		csim::VenueKind kind;
		i32v2 hall;
		i32v2 furniture;
		i32v2 pitch;
		// tables out front, behind a fence
		bool terrace;
	};
	Layout const layout = [&]() -> Layout {
		switch (info.use) {
			case csim::CityUse::Cafe:
				return {
					.kind = csim::VenueKind::Cafe,
					.hall = { 16, 12 },
					.furniture = { 1, 1 },
					.pitch = { 4, 4 },
					.terrace = true,
				};
			case csim::CityUse::Restaurant:
				return {
					.kind = csim::VenueKind::Restaurant,
					.hall = { 22, 16 },
					.furniture = { 2, 1 },
					.pitch = { 5, 4 },
					.terrace = false,
				};
			case csim::CityUse::GamesHall:
				return {
					.kind = csim::VenueKind::GamesHall,
					.hall = { 28, 16 },
					.furniture = { 2, 2 },
					.pitch = { 6, 5 },
					.terrace = false,
				};
			default:
				return {
					.kind = csim::VenueKind::Tavern,
					.hall = { 22, 16 },
					.furniture = { 1, 1 },
					.pitch = { 6, 5 },
					.terrace = false,
				};
		}
	}();

	// -- paved, the hall set back from the street
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const front = layout.terrace ? 5 : 2;
	i32 const width = i32_min(frame.x - 2, layout.hall.x);
	i32 const depth = i32_min(frame.y - front - 1, layout.hall.y);
	i32 const left = (frame.x - width) / 2;
	i32bbox2 const hall = impl_city_box(left, front, width, depth);
	(void)impl_city_hall(
		building,
		hall,
		impl_city_site_venue(info.name, layout.kind, info.venueSize),
		layout.furniture,
		layout.pitch
	);

	// -- a bar along the back of a tavern
	if (layout.kind == csim::VenueKind::Tavern) {
		impl_city_paint(
			building,
			ground,
			{
				{ hall.min.x + 3, hall.max.y - 2 },
				{ hall.max.x - 3, hall.max.y - 2 }
			},
			skImplCityFurniture
		);
	}

	// -- or a terrace of tables before a cafe, behind a low fence
	if (layout.terrace) {
		i32 const doorX = (hall.min.x + hall.max.x) / 2;
		impl_city_paint(
			building,
			ground,
			{ { left, 1 }, { doorX - 1, 1 } },
			skImplCityPicket
		);
		impl_city_paint(
			building,
			ground,
			{ { doorX + 2, 1 }, { hall.max.x, 1 } },
			skImplCityPicket
		);
		for (i32 x = left + 1; x < hall.max.x; x += 3) {
			bool const inWay = x >= doorX - 1 && x <= doorX + 2;
			if (inWay) { continue; }
			impl_city_dot(building, ground, { x, 3 }, skImplCityFurniture);
		}
	}
	return building;
}

// -----------------------------------------------------------------------------
// -- police
// -----------------------------------------------------------------------------

auto impl_city_template_police_station(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- paved, the station set back behind its steps
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const width = i32_min(frame.x - 2, 18);
	i32 const depth = i32_min(frame.y - 4, 14);
	i32 const left = (frame.x - width) / 2;
	i32 const top = 3;
	i32bbox2 const hall = impl_city_box(left, top, width, depth);
	i32 const doorX = (hall.min.x + hall.max.x) / 2;
	srat::array<i32v2, 2> const doors {{
		{ doorX, hall.min.y },
		{ doorX + 1, hall.min.y },
	}};
	impl_city_walls(building, ground, hall, { doors.ptr(), doors.size() });
	for (i32 const side : { -3, 4 }) {
		impl_city_dot(
			building,
			ground,
			{ doorX + side, hall.min.y },
			skImplCityWindow
		);
	}

	// -- a cell walled off in the far corner, with no way in
	i32bbox2 const cell {
		{ hall.max.x - 4, hall.max.y - 4 },
		hall.max,
	};
	impl_city_walls(building, ground, cell, {});
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { cell.min + i32v2 { 1, 1 }, cell.max - i32v2 { 1, 1 } },
			.name = info.name + " cell",
			.purpose = csim::CityRegionPurpose::Cell,
		}
	);

	// -- the steps out front, where anyone let go is put
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { { doorX, top - 2 }, { doorX + 1, top - 1 } },
			.name = info.name + " steps",
			.purpose = csim::CityRegionPurpose::Release,
		}
	);

	// -- the desks, away from the cell
	u32 const site = impl_city_site(
		building,
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::Police
		)
	);
	impl_city_area(
		building,
		ground,
		{ hall.min + i32v2 { 1, 1 }, { hall.max.x - 5, hall.max.y - 1 } },
		info.name + " desks",
		csim::WorldSiteAreaRole::Desks,
		site
	);
	for (i32 y = hall.min.y + 3; y < hall.max.y - 1; y += 3) {
		impl_city_paint(
			building,
			ground,
			{ { hall.min.x + 2, y }, { hall.min.x + 3, y } },
			skImplCityFurniture
		);
	}
	return building;
}

// -----------------------------------------------------------------------------
// -- city hall
// -----------------------------------------------------------------------------

auto impl_city_template_city_hall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- paved, the hall set back behind its steps
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const width = i32_min(frame.x - 2, 18);
	i32 const depth = i32_min(frame.y - 4, 14);
	i32 const left = (frame.x - width) / 2;
	i32 const top = 3;
	i32bbox2 const hall = impl_city_box(left, top, width, depth);
	i32 const doorX = (hall.min.x + hall.max.x) / 2;
	srat::array<i32v2, 2> const doors {{
		{ doorX, hall.min.y },
		{ doorX + 1, hall.min.y },
	}};
	impl_city_walls(building, ground, hall, { doors.ptr(), doors.size() });
	for (i32 const side : { -3, 4 }) {
		impl_city_dot(
			building,
			ground,
			{ doorX + side, hall.min.y },
			skImplCityWindow
		);
	}

	// -- one hall of desks, where the records are kept
	u32 const site = impl_city_site(
		building,
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::CityHall
		)
	);
	impl_city_area(
		building,
		ground,
		{ hall.min + i32v2 { 1, 1 }, hall.max - i32v2 { 1, 1 } },
		info.name + " desks",
		csim::WorldSiteAreaRole::Desks,
		site
	);
	for (i32 x = hall.min.x + 3; x < hall.max.x - 2; x += 4) {
		impl_city_paint(
			building,
			ground,
			{ { x, hall.max.y - 3 }, { x + 1, hall.max.y - 3 } },
			skImplCityFurniture
		);
	}
	return building;
}

// -----------------------------------------------------------------------------
// -- churches
// -----------------------------------------------------------------------------

auto impl_city_template_church(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- a churchyard, hedged along the sides
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityLawn
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { 0, frame.y - 1 } },
		skImplCityHedge
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 1, 0 }, { frame.x - 1, frame.y - 1 } },
		skImplCityHedge
	);

	// -- the nave, double doors at the front
	i32 const depth = i32_min(frame.y - 4, 22);
	i32bbox2 const hall { { 2, 2 }, { frame.x - 3, 2 + depth - 1 } };
	i32 const doorX = (hall.min.x + hall.max.x) / 2;
	impl_city_paint(
		building,
		ground,
		{ { doorX, 0 }, { doorX + 1, 1 } },
		skImplCityConcrete
	);
	csim::CitySite site = impl_city_site_place(
		info.name,
		csim::WorldSiteKind::Meeting,
		csim::CitySitePurpose::Church
	);
	site.faith = info.faith;
	(void)impl_city_hall(building, hall, site, { 1, 1 }, { 64, 64 });

	// -- pews either side of the aisle, the altar at the far end
	for (i32 y = hall.min.y + 4; y < hall.max.y - 3; y += 2) {
		impl_city_paint(
			building,
			ground,
			{ { hall.min.x + 2, y }, { doorX - 2, y } },
			skImplCityFurniture
		);
		impl_city_paint(
			building,
			ground,
			{ { doorX + 3, y }, { hall.max.x - 2, y } },
			skImplCityFurniture
		);
	}
	impl_city_paint(
		building,
		ground,
		{ { doorX - 1, hall.max.y - 2 }, { doorX + 2, hall.max.y - 2 } },
		skImplCityStone
	);

	// -- graves behind it
	for (i32 y = hall.max.y + 2; y < frame.y - 1; y += 2) {
		for (i32 x = 2; x < frame.x - 2; x += 3) {
			impl_city_dot(building, ground, { x, y }, skImplCityStone);
		}
	}
	return building;
}

// -----------------------------------------------------------------------------
// -- open air
// -----------------------------------------------------------------------------

// returns a hash of the tile, to scatter things over a lot
static
auto impl_city_scatter(
	csim::CityTemplateInfo const & info,
	i32v2 const at,
	u64 const tag
) -> u64
{
	u64 const a = csim::hash_u64_combine(info.seed, tag);
	u64 const b = csim::hash_u64_combine(a, info.lotIndex);
	u64 const c = csim::hash_u64_combine(
		b,
		static_cast<u64>(static_cast<u32>(at.x))
	);
	return csim::hash_u64_combine(c, static_cast<u64>(static_cast<u32>(at.y)));
}

auto impl_city_template_park(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	i32v2 const middle { frame.x / 2, frame.y / 2 };

	// -- grass, hedged around, with gaps in the middle of each side
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityGrass
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { frame.x - 1, 0 } },
		skImplCityHedge
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, frame.y - 1 }, { frame.x - 1, frame.y - 1 } },
		skImplCityHedge
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { 0, frame.y - 1 } },
		skImplCityHedge
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 1, 0 }, { frame.x - 1, frame.y - 1 } },
		skImplCityHedge
	);

	// -- paths crossing in the middle, out through the gaps
	impl_city_paint(
		building,
		ground,
		{ { middle.x - 1, 0 }, { middle.x, frame.y - 1 } },
		skImplCityConcrete
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, middle.y - 1 }, { frame.x - 1, middle.y } },
		skImplCityConcrete
	);

	// -- a pond in one corner when there is room
	i32v2 const quarter { (middle.x - 2) , (middle.y - 2) };
	if (quarter.x >= 10 && quarter.y >= 8) {
		i32bbox2 const pond {
			{ middle.x + 2 + quarter.x / 4, middle.y + 2 + quarter.y / 4 },
			{ middle.x + 1 + quarter.x * 3 / 4, middle.y + 1 + quarter.y * 3 / 4 },
		};
		impl_city_paint(building, ground, pond, skImplCityWater);
		impl_city_paint(
			building,
			ground,
			{ pond.min + i32v2 { -1, 1 }, { pond.min.x - 1, pond.max.y - 1 } },
			skImplCityStone
		);
	}

	// -- trees scattered over the grass, benches along the paths
	for (i32 y = 2; y < frame.y - 2; y += 3) {
		for (i32 x = 2; x < frame.x - 2; x += 3) {
			bool const nearPath = (
				(x >= middle.x - 2 && x <= middle.x + 1)
				|| (y >= middle.y - 2 && y <= middle.y + 1)
			);
			if (nearPath) { continue; }
			bool const tree = impl_city_scatter(
				info,
				{ x, y },
				csim::hash_tag("city-park-tree")
			) % 3u == 0u;
			if (tree) {
				impl_city_dot(building, ground, { x, y }, skImplCityHedge);
			}
		}
	}
	for (i32 y = 4; y < middle.y - 3; y += 6) {
		impl_city_dot(building, ground, { middle.x - 2, y }, skImplCityFurniture);
		impl_city_dot(
			building,
			ground,
			{ middle.x + 1, frame.y - 1 - y },
			skImplCityFurniture
		);
	}

	// -- a venue over all of it, and the crossing to stroll to
	u32 const site = impl_city_site(
		building,
		impl_city_site_venue(info.name, csim::VenueKind::Park, info.venueSize)
	);
	impl_city_area(
		building,
		ground,
		{ { 1, 1 }, { frame.x - 2, frame.y - 2 } },
		info.name,
		csim::WorldSiteAreaRole::General,
		site
	);
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { middle - i32v2 { 1, 1 }, middle },
			.name = info.name + " crossing",
			.purpose = csim::CityRegionPurpose::Stroll,
		}
	);
	return building;
}

auto impl_city_template_sports_field(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- grass behind a wire fence, gates at the front corners
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityGrass
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { frame.x - 1, 0 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, frame.y - 1 }, { frame.x - 1, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { 0, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 1, 0 }, { frame.x - 1, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { 2, 0 }, { 4, 0 } },
		skImplCityConcrete
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 5, 0 }, { frame.x - 3, 0 } },
		skImplCityConcrete
	);

	// -- the venue, a pitch and stands to watch it from
	i32bbox2 const lawn { { 1, 1 }, { frame.x - 2, frame.y - 2 } };
	u32 const site = impl_city_site(
		building,
		impl_city_site_venue(
			info.name,
			csim::VenueKind::SportsField,
			info.venueSize
		)
	);
	impl_city_area(
		building,
		ground,
		lawn,
		info.name,
		csim::WorldSiteAreaRole::General,
		site
	);
	i32 const height = lawn.max.y - lawn.min.y + 1;
	i32 const standsBottom = lawn.min.y + height / 5;
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = {
				{ lawn.min.x + 2, standsBottom + 2 },
				{ lawn.max.x - 2, lawn.max.y - height / 5 },
			},
			.name = info.name + " pitch",
			.purpose = csim::CityRegionPurpose::Pitch,
		}
	);
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { lawn.min, { lawn.max.x, standsBottom } },
			.name = info.name + " stands",
			.purpose = csim::CityRegionPurpose::Stands,
		}
	);
	return building;
}

auto impl_city_template_square(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	i32v2 const middle { frame.x / 2, frame.y / 2 };

	// -- paved, a fountain in the middle and trees at the corners
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	impl_city_paint(
		building,
		ground,
		{ middle - i32v2 { 2, 2 }, middle + i32v2 { 1, 1 } },
		skImplCityStone
	);
	impl_city_paint(
		building,
		ground,
		{ middle - i32v2 { 1, 1 }, middle },
		skImplCityWater
	);
	for (
		i32v2 const corner : {
			i32v2 { 2, 2 },
			i32v2 { frame.x - 3, 2 },
			i32v2 { 2, frame.y - 3 },
			i32v2 { frame.x - 3, frame.y - 3 }
		}
	) {
		impl_city_dot(building, ground, corner, skImplCityHedge);
	}
	impl_city_paint(
		building,
		ground,
		{ { middle.x - 5, middle.y + 4 }, { middle.x - 4, middle.y + 4 } },
		skImplCityFurniture
	);
	impl_city_paint(
		building,
		ground,
		{ { middle.x + 3, middle.y + 4 }, { middle.x + 4, middle.y + 4 } },
		skImplCityFurniture
	);

	// -- the venue over all of it, and the fountain to stroll to
	u32 const site = impl_city_site(
		building,
		impl_city_site_venue(info.name, csim::VenueKind::Square, info.venueSize)
	);
	impl_city_area(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		info.name,
		csim::WorldSiteAreaRole::General,
		site
	);
	building.regions.emplace_back(
		csim::CityRegion {
			.bounds = { middle + i32v2 { -1, 2 }, middle + i32v2 { 0, 2 } },
			.name = info.name + " fountain",
			.purpose = csim::CityRegionPurpose::Stroll,
		}
	);
	if (info.newsstand) {
		impl_city_newsstand(
			building,
			info.newsstandName,
			{ frame.x - 6, frame.y - 2 }
		);
	}
	return building;
}

auto impl_city_template_parking_lot(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	impl_city_parking(building, { { 1, 0 }, { frame.x - 2, frame.y - 2 } });
	impl_city_driveway(building, info, 2, 4);
	return building;
}

// -----------------------------------------------------------------------------
// -- nothing yet
// -----------------------------------------------------------------------------

auto impl_city_template_vacant(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- overgrown, a sign out front
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityGrass
	);
	for (i32 y = 2; y < frame.y; y += 2) {
		for (i32 x = 1; x < frame.x - 1; x += 2) {
			bool const bush = impl_city_scatter(
				info,
				{ x, y },
				csim::hash_tag("city-vacant-bush")
			) % 5u == 0u;
			if (bush) {
				impl_city_dot(building, ground, { x, y }, skImplCityHedge);
			}
		}
	}
	impl_city_dot(building, ground, { 1, 0 }, skImplCityFurniture);
	return building;
}

auto impl_city_template_construction(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- dug up ground behind a wire fence, a gate at the front
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCitySoil
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { frame.x - 1, 0 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, frame.y - 1 }, { frame.x - 1, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { 0, 0 }, { 0, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 1, 0 }, { frame.x - 1, frame.y - 1 } },
		skImplCityChainlink
	);
	impl_city_paint(building, ground, { { 2, 0 }, { 4, 0 } }, skImplCitySoil);

	// -- the walls going up, and stacks of materials
	i32bbox2 const frameWalls { { 3, 4 }, { frame.x - 4, frame.y - 3 } };
	impl_city_paint(
		building,
		ground,
		{ frameWalls.min, { frameWalls.max.x, frameWalls.min.y } },
		skImplCityWall
	);
	impl_city_paint(
		building,
		ground,
		{ frameWalls.min, { frameWalls.min.x, frameWalls.max.y - 3 } },
		skImplCityWall
	);
	impl_city_paint(
		building,
		ground,
		{
			{ frameWalls.min.x + 3, frameWalls.min.y },
			{ frameWalls.min.x + 4, frameWalls.min.y }
		},
		skImplCitySoil
	);
	impl_city_paint(
		building,
		ground,
		{ { frame.x - 4, 2 }, { frame.x - 3, 2 } },
		skImplCityFurniture
	);
	impl_city_paint(
		building,
		ground,
		{ { 6, frame.y - 2 }, { 8, frame.y - 2 } },
		skImplCityFurniture
	);
	return building;
}
