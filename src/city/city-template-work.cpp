#include <city/city-template-impl.hpp>

#include <format>

// -----------------------------------------------------------------------------
// -- offices
// -----------------------------------------------------------------------------

auto impl_city_office(
	csim::CityBuilding & building,
	i32bbox2 const bounds,
	u32 const floors,
	std::string const & name
) -> u32
{
	i32 const ground = csim::skCityFloorGround;
	i32v2 const corner = bounds.min;
	i32v2 const size = bounds.max - bounds.min + i32v2 { 1, 1 };
	auto const box = [&](
		i32 const x0,
		i32 const y0,
		i32 const x1,
		i32 const y1
	) {
		return i32bbox2 { corner + i32v2 { x0, y0 }, corner + i32v2 { x1, y1 } };
	};
	i32 const middle = size.y / 2;
	i32 const right = size.x - 1;
	i32 const bottom = size.y - 1;

	// -- ground floor, doors in the middle of the front, and the back when deep
	i32 const doorX = size.x / 2;
	std::vector<i32v2> doors {
		corner + i32v2 { doorX, 0 },
		corner + i32v2 { doorX + 1, 0 },
	};
	if (size.y >= 20) {
		doors.emplace_back(corner + i32v2 { doorX, bottom });
		doors.emplace_back(corner + i32v2 { doorX + 1, bottom });
	}
	impl_city_walls(
		building,
		ground,
		bounds,
		{ doors.data(), doors.size() },
		skImplCityConcrete
	);
	for (i32 x = 3; x < right - 1; x += 3) {
		bool const nearDoor = x >= doorX - 1 && x <= doorX + 2;
		if (nearDoor) { continue; }
		impl_city_dot(
			building,
			ground,
			corner + i32v2 { x, 0 },
			skImplCityWindow
		);
	}
	u32 const site = impl_city_site(
		building,
		impl_city_site_place(
			name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::Office
		)
	);
	i32bbox2 const stairwell = box(1, middle - 3, 4, middle + 2);
	impl_city_area(
		building,
		ground,
		box(5, 1, right - 1, bottom - 1),
		name + " lobby",
		csim::WorldSiteAreaRole::Entrance,
		site
	);
	impl_city_area(
		building,
		ground,
		stairwell,
		name + " stairs",
		csim::WorldSiteAreaRole::Stairwell,
		site
	);

	// -- a single floor keeps its desks on the ground
	if (floors == 0u) {
		impl_city_area(
			building,
			ground,
			box(7, 1, right - 1, bottom - 1),
			name + " desks",
			csim::WorldSiteAreaRole::Desks,
			site
		);
		return site;
	}

	// -- floors above, each with stairs down to the one below
	i32 below = ground;
	for (u32 level = 1u; level <= floors; ++level) {
		std::string const floorName = std::format("{} floor {}", name, level);
		i32 const floor = impl_city_floor(
			building,
			static_cast<i32>(level),
			floorName,
			bounds,
			skImplCityConcrete
		);
		impl_city_walls(building, floor, bounds, {}, skImplCityConcrete);
		for (i32 x = 3; x < right - 1; x += 3) {
			impl_city_dot(
				building,
				floor,
				corner + i32v2 { x, 0 },
				skImplCityWindow
			);
			impl_city_dot(
				building,
				floor,
				corner + i32v2 { x, bottom },
				skImplCityWindow
			);
		}
		impl_city_area(
			building,
			floor,
			stairwell,
			floorName + " stairs",
			csim::WorldSiteAreaRole::Stairwell,
			site
		);
		for (i32 y = middle - 2; y <= middle + 1; ++y) {
			impl_city_stairs(
				building,
				below,
				corner + i32v2 { 2, y },
				floor,
				corner + i32v2 { 2, y }
			);
		}

		// -- desks at the far end from the stairs, both sides of a walkway
		srat::array<i32bbox2, 2> const halves {{
			box(7, 1, right - 1, middle - 2),
			box(7, middle + 1, right - 1, bottom - 1),
		}};
		srat::array<char const *, 2> const sides {{ "north", "south" }};
		for (usize half = 0u; half < halves.size(); ++half) {
			i32bbox2 const desks = halves[half];
			if (desks.max.y < desks.min.y) { continue; }
			impl_city_area(
				building,
				floor,
				desks,
				std::format("{} {} desks", floorName, sides[half]),
				csim::WorldSiteAreaRole::Desks,
				site
			);
			for (i32 y = desks.min.y + 1; y < desks.max.y; y += 3) {
				for (i32 x = desks.min.x + 2; x + 1 < desks.max.x; x += 4) {
					impl_city_paint(
						building,
						floor,
						{ { x, y }, { x + 1, y } },
						skImplCityFurniture
					);
				}
			}
		}
		below = floor;
	}
	return site;
}

auto impl_city_template_office(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-office")
	);
	bool const tower = info.use == csim::CityUse::OfficeTower;

	// -- how tall, the busier the taller
	i32 const busier = i32_max(static_cast<i32>(info.lot->density) - 700, 0);
	u32 const floors = static_cast<u32>(
		tower
		? impl_city_pick(stream, 5, 5 + busier / 30)
		: impl_city_pick(stream, 1, 3)
	);

	// -- paved, a forecourt before it, and parking beside it when there is room
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const forecourt = tower ? 6 : 4;
	bool const parking = !tower && frame.x >= 36;
	i32 const width = parking ? 22 : frame.x - 2;
	i32 const depth = i32_min(frame.y - forecourt - 1, tower ? 34 : 26);
	impl_city_office(
		building,
		impl_city_box(1, forecourt, width, depth),
		floors,
		info.name
	);
	if (parking) {
		i32 const left = width + 3;
		impl_city_parking(
			building,
			{ { left, 0 }, { frame.x - 2, frame.y - 2 } }
		);
		impl_city_driveway(building, info, left + 1, 4);
	}
	if (tower) {
		impl_city_paint(
			building,
			ground,
			{ { 1, 1 }, { 2, 2 } },
			skImplCityHedge
		);
		impl_city_paint(
			building,
			ground,
			{ { frame.x - 3, 1 }, { frame.x - 2, 2 } },
			skImplCityHedge
		);
	}
	if (info.newsstand) {
		impl_city_newsstand(building, info.newsstandName, { 4, forecourt - 1 });
	}
	return building;
}

auto impl_city_template_hotel(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-hotel")
	);
	u32 const floors = static_cast<u32>(impl_city_pick(stream, 4, 8));
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);

	// -- rooms on every floor, all of them the hotel's
	u32 const site = impl_city_site(
		building,
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::Office
		)
	);
	i32 const width = i32_min(frame.x - 2, 44);
	i32 const depth = 18;
	i32 const top = 3;
	i32bbox2 const slab = impl_city_box(1, top, width, depth);
	impl_city_slab(
		building,
		info,
		ImplCitySlabInfo {
			.bounds = slab,
			.down = false,
			.floors = floors,
			.name = info.name,
			.roomsOf = site,
			.groundSite = std::nullopt,
		}
	);

	// -- a lobby with a reception desk behind it
	impl_city_area(
		building,
		ground,
		{ slab.min + i32v2 { 4, 1 }, { slab.max.x - 1, slab.min.y + 8 } },
		info.name + " lobby",
		csim::WorldSiteAreaRole::Entrance,
		site
	);
	impl_city_area(
		building,
		ground,
		{ { slab.min.x + 4, slab.min.y + 10 }, slab.max - i32v2 { 1, 1 } },
		info.name + " reception",
		csim::WorldSiteAreaRole::Desks,
		site
	);
	impl_city_paint(
		building,
		ground,
		{
			{ slab.min.x + 8, slab.min.y + 9 },
			{ slab.max.x - 4, slab.min.y + 9 }
		},
		skImplCityFurniture
	);

	// -- an awning of hedges framing the door
	i32 const doorX = 1 + width / 2;
	impl_city_dot(building, ground, { doorX - 2, 1 }, skImplCityHedge);
	impl_city_dot(building, ground, { doorX + 3, 1 }, skImplCityHedge);
	return building;
}

// -----------------------------------------------------------------------------
// -- depots and warehouses
// -----------------------------------------------------------------------------

auto impl_city_template_parcel_depot(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- a loading yard the vans turn into, the depot behind it
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32v2 const dim { i32_min(frame.x - 2, 16), 10 };
	i32 const top = frame.y - dim.y - 1;
	i32 const left = (frame.x - dim.x) / 2;
	impl_city_paint(
		building,
		ground,
		{ { 1, 0 }, { frame.x - 2, top - 1 } },
		skImplCityParking
	);
	impl_city_driveway(building, info, left + dim.x / 2 - 2, 4);
	(void)impl_city_hall(
		building,
		impl_city_box(left, top, dim.x, dim.y),
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::ParcelDepot
		),
		{ 2, 1 },
		{ 4, 3 }
	);
	return building;
}

auto impl_city_template_warehouse(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- a yard, and a long hall of racks
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const yard = 6;
	impl_city_paint(
		building,
		ground,
		{ { 1, 0 }, { frame.x - 2, yard - 1 } },
		skImplCityParking
	);
	impl_city_driveway(building, info, 2, 4);
	(void)impl_city_hall(
		building,
		{ { 1, yard }, { frame.x - 2, frame.y - 2 } },
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Workplace,
			csim::CitySitePurpose::Office
		),
		{ 6, 1 },
		{ 8, 3 }
	);
	return building;
}

// -----------------------------------------------------------------------------
// -- shops
// -----------------------------------------------------------------------------

auto impl_city_template_corner_store(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- close to the street, a bench out front
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const width = i32_min(frame.x - 2, 14);
	i32 const depth = i32_min(frame.y - 3, 11);
	(void)impl_city_hall(
		building,
		impl_city_box((frame.x - width) / 2, 2, width, depth),
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Store,
			csim::CitySitePurpose::Store
		),
		{ 4, 1 },
		{ 6, 3 }
	);
	impl_city_paint(
		building,
		ground,
		{ { 1, 0 }, { 2, 0 } },
		skImplCityFurniture
	);
	return building;
}

auto impl_city_template_supermarket(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);

	// -- parking out front, a walkway through it to the doors
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const parking = 12;
	impl_city_parking(building, { { 1, 0 }, { frame.x - 2, parking - 2 } });
	i32 const doorX = 1 + (frame.x - 2) / 2;
	impl_city_paint(
		building,
		ground,
		{ { doorX - 1, 0 }, { doorX + 2, parking - 1 } },
		skImplCityConcrete
	);
	impl_city_driveway(building, info, 2, 4);
	impl_city_driveway(building, info, frame.x - 6, 4);

	// -- the store, rows of shelves and tills by the doors
	i32bbox2 const hall { { 1, parking }, { frame.x - 2, frame.y - 2 } };
	(void)impl_city_hall(
		building,
		hall,
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Store,
			csim::CitySitePurpose::Store
		),
		{ 7, 1 },
		{ 9, 4 }
	);
	return building;
}

// kinds of small shop in a row
static constexpr srat::array<char const *, 10> skImplCityShopKinds {{
	"bakery", "pharmacy", "hardware store", "tailor", "bookshop",
	"butcher", "florist", "barber", "laundry", "toy shop",
}};

auto impl_city_template_strip_mall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-strip-mall")
	);

	// -- shops in a row at the back
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);
	i32 const depth = 12;
	i32 const top = frame.y - depth - 1;
	i32 const count = i32_max(2, (frame.x - 2) / 12);
	i32 const width = (frame.x - 2) / count;
	u32 const first = stream.nextU32Range(
		0u,
		static_cast<u32>(skImplCityShopKinds.size())
	);
	for (i32 index = 0; index < count; ++index) {
		usize const pick = first + static_cast<u32>(index);
		char const * const kind = (
			skImplCityShopKinds[pick % skImplCityShopKinds.size()]
		);
		(void)impl_city_hall(
			building,
			impl_city_box(1 + index * width, top, width, depth),
			impl_city_site_place(
				std::format("{} {}", info.name, kind),
				csim::WorldSiteKind::Store,
				csim::CitySitePurpose::Store
			),
			{ 1, 1 },
			{ 4, 3 }
		);
	}

	// -- a covered walk along their fronts, and parking before it
	impl_city_paint(
		building,
		ground,
		{ { 1, top - 2 }, { frame.x - 2, top - 1 } },
		skImplCityConcrete
	);
	impl_city_parking(building, { { 1, 0 }, { frame.x - 2, top - 3 } });
	impl_city_driveway(building, info, 2, 4);
	impl_city_driveway(building, info, frame.x - 6, 4);
	return building;
}

auto impl_city_template_mall(
	csim::CityTemplateInfo const & info
) -> csim::CityBuilding
{
	csim::CityBuilding building {};
	i32 const ground = csim::skCityFloorGround;
	i32v2 const frame = csim::city_lot_frame(*info.lot);
	csim::SampleStream stream = impl_city_stream(
		info,
		csim::hash_tag("city-mall")
	);
	impl_city_paint(
		building,
		ground,
		impl_city_box(0, 0, frame.x, frame.y),
		skImplCityConcrete
	);

	// -- parking out front when deep enough
	i32 const parking = frame.y >= 60 ? 14 : 2;
	if (parking > 2) {
		impl_city_parking(building, { { 1, 0 }, { frame.x - 2, parking - 2 } });
		impl_city_driveway(building, info, 2, 4);
	}

	// -- outer walls, a concourse through the middle open at both ends
	i32bbox2 const outer { { 1, parking }, { frame.x - 2, frame.y - 2 } };
	i32 const middle = (outer.min.x + outer.max.x) / 2;
	i32 const low = middle - 2;
	i32 const high = middle + 2;
	std::vector<i32v2> doors {};
	for (i32 x = low; x <= high; ++x) {
		doors.emplace_back(i32v2 { x, outer.min.y });
		doors.emplace_back(i32v2 { x, outer.max.y });
	}
	impl_city_walls(building, ground, outer, { doors.data(), doors.size() });
	impl_city_paint(
		building,
		ground,
		{ { low - 1, outer.min.y + 1 }, { low - 1, outer.max.y - 1 } },
		skImplCityWall
	);
	impl_city_paint(
		building,
		ground,
		{ { high + 1, outer.min.y + 1 }, { high + 1, outer.max.y - 1 } },
		skImplCityWall
	);
	u32 const concourse = impl_city_site(
		building,
		impl_city_site_place(
			info.name,
			csim::WorldSiteKind::Meeting,
			csim::CitySitePurpose::Place
		)
	);
	impl_city_area(
		building,
		ground,
		{ { low, outer.min.y + 1 }, { high, outer.max.y - 1 } },
		info.name + " concourse",
		csim::WorldSiteAreaRole::General,
		concourse
	);
	for (i32 y = outer.min.y + 6; y < outer.max.y - 4; y += 8) {
		impl_city_dot(building, ground, { middle, y }, skImplCityFurniture);
	}

	// -- shops down both sides, each with a door onto the concourse
	i32 const pitch = 10;
	u32 const first = stream.nextU32Range(
		0u,
		static_cast<u32>(skImplCityShopKinds.size())
	);
	u32 shop = 0u;
	for (bool const west : { true, false }) {
		i32 const x0 = west ? outer.min.x + 1 : high + 2;
		i32 const x1 = west ? low - 2 : outer.max.x - 1;
		i32 const doorX = west ? low - 1 : high + 1;
		for (i32 y = outer.min.y + 1; y + pitch - 2 < outer.max.y; y += pitch) {
			// the last shop reaches the back wall
			bool const last = y + pitch * 2 - 2 >= outer.max.y;
			i32 const y1 = last ? outer.max.y - 1 : y + pitch - 2;
			if (!last) {
				impl_city_paint(
					building,
					ground,
					{ { x0, y1 + 1 }, { x1, y1 + 1 } },
					skImplCityWall
				);
			}
			impl_city_dot(
				building,
				ground,
				{ doorX, (y + y1) / 2 },
				skImplCityDoor
			);
			usize const pick = first + shop;
			char const * const kind = (
				skImplCityShopKinds[pick % skImplCityShopKinds.size()]
			);
			std::string const name = std::format("{} {}", info.name, kind);
			u32 const site = impl_city_site(
				building,
				impl_city_site_place(
					name,
					csim::WorldSiteKind::Store,
					csim::CitySitePurpose::Store
				)
			);
			impl_city_area(
				building,
				ground,
				{ { x0, y }, { x1, y1 } },
				name,
				csim::WorldSiteAreaRole::General,
				site
			);
			shop += 1u;
		}
	}
	return building;
}
