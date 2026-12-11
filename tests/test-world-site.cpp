#include <sim/world-site.hpp>

#include <doctest/doctest.h>

#include <algorithm>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

// two zones, standing in for a ground floor and the floor above it
struct TestWorldSite {
	csim::Zone ground;
	csim::Zone upstairs;
	csim::ZoneRegion lobby;
	csim::ZoneRegion desks;
	csim::ZoneRegion outside;
};

static
auto test_world_site_create(TestWorldSite & test) -> void
{
	for (csim::Zone * const zone : { &test.ground, &test.upstairs }) {
		*zone = csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "test",
				.worldOrigin = { 0, 0 },
				.level = zone == &test.ground ? 0 : 1,
				.dim = { 20u, 20u },
				.fill = skTestFloor,
			}
		);
	}
	auto const region = [](csim::Zone const zone, i32bbox2 const bounds) {
		return csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = "test",
				.zone = zone,
				.bounds = bounds,
			}
		);
	};
	test.lobby = region(test.ground, { { 2, 2 }, { 6, 6 } });
	test.desks = region(test.upstairs, { { 2, 2 }, { 10, 10 } });
	test.outside = region(test.ground, { { 12, 12 }, { 15, 15 } });
}

static
auto test_world_site_destroy(TestWorldSite & test) -> void
{
	csim::zone_region_destroy(test.outside);
	csim::zone_region_destroy(test.desks);
	csim::zone_region_destroy(test.lobby);
	csim::zone_destroy(test.upstairs);
	csim::zone_destroy(test.ground);
}

TEST_CASE("world site [areas across floors belong to one site]") {
	// arrange
	TestWorldSite test;
	test_world_site_create(test);

	// act
	csim::WorldSite const office = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "office",
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	csim::world_site_area_add(
		office,
		{ .region = test.lobby, .role = csim::WorldSiteAreaRole::Entrance }
	);
	csim::world_site_area_add(
		office,
		{ .region = test.desks, .role = csim::WorldSiteAreaRole::Desks }
	);

	// check
	CHECK(csim::world_site_areas(office).size() == 2u);
	CHECK(csim::world_site_kind(office) == csim::WorldSiteKind::Workplace);
	CHECK(csim::world_site_of_region(test.desks)->id == office.id);
	CHECK_FALSE(csim::world_site_of_region(test.outside).has_value());
	CHECK(
		csim::world_site_area_of_role(office, csim::WorldSiteAreaRole::Desks)
		== test.desks
	);

	// -- found from a position on either floor, not from outside it
	csim::ZonePosition const atDesk {
		.zone = test.upstairs,
		.position = { 5, 5 },
	};
	csim::ZonePosition const outside {
		.zone = test.ground,
		.position = { 13, 13 },
	};
	CHECK(csim::world_site_at(atDesk)->id == office.id);
	CHECK_FALSE(csim::world_site_at(outside).has_value());

	// -- gone from the list once destroyed
	csim::world_site_destroy(office);
	bool const listed = (
		std::ranges::any_of(
			csim::world_sites(),
			[&](csim::WorldSite const site) { return site.id == office.id; }
		)
	);
	CHECK_FALSE(listed);

	test_world_site_destroy(test);
}
