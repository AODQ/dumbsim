#include <city/city-field.hpp>
#include <city/city-lot.hpp>
#include <city/city-road.hpp>

#include <doctest/doctest.h>

#include <vector>

// -----------------------------------------------------------------------------
// -- helpers
// -----------------------------------------------------------------------------

static constexpr u32v2 skTestCityDim { 640u, 512u };

struct TestCity {
	csim::CityFields fields;
	csim::CityRoads roads;
	std::vector<csim::CityLot> lots;
};

static
auto test_city_create(u64 const seed) -> TestCity
{
	i32v2 const center { 300, 250 };
	TestCity city {};
	city.fields = csim::city_fields_create(
		csim::CityFieldsCreateInfo {
			.seed = seed,
			.dim = skTestCityDim,
			.center = center,
			.reach = 320,
			.villages = {{ .center = { 560, 250 }, .radius = 90 }},
		}
	);
	city.roads = csim::city_roads_create(
		csim::CityRoadsCreateInfo {
			.seed = seed,
			.dim = skTestCityDim,
			.center = center,
			.fields = &city.fields,
		}
	);
	city.lots = csim::city_lots_create(
		csim::CityLotsCreateInfo {
			.seed = seed,
			.roads = &city.roads,
			.fields = &city.fields,
		}
	);
	return city;
}

static
auto test_city_overlap(i32bbox2 const a, i32bbox2 const b) -> bool
{
	return (
		a.min.x <= b.max.x && b.min.x <= a.max.x
		&& a.min.y <= b.max.y && b.min.y <= a.max.y
	);
}

static
auto test_city_inside(i32bbox2 const inner, i32bbox2 const outer) -> bool
{
	return (
		inner.min.x >= outer.min.x && inner.max.x <= outer.max.x
		&& inner.min.y >= outer.min.y && inner.max.y <= outer.max.y
	);
}

// -----------------------------------------------------------------------------
// -- fields
// -----------------------------------------------------------------------------

TEST_CASE("city fields: busiest at the center, emptiest far from it")
{
	TestCity const city = test_city_create(1u);
	u32 const center = csim::city_fields_density_at(city.fields, { 300, 250 });
	u32 const corner = csim::city_fields_density_at(city.fields, { 4, 500 });
	CHECK(csim::city_zone_of_density(center) == csim::CityZone::Core);
	CHECK(csim::city_zone_of_density(corner) == csim::CityZone::Rural);
}

TEST_CASE("city fields: the same seed gives the same fields")
{
	TestCity const a = test_city_create(7u);
	TestCity const b = test_city_create(7u);
	CHECK(a.fields.density == b.fields.density);
	CHECK(a.fields.wealth == b.fields.wealth);
}

TEST_CASE("city: isqrt rounds down")
{
	CHECK(csim::city_isqrt(0u) == 0u);
	CHECK(csim::city_isqrt(15u) == 3u);
	CHECK(csim::city_isqrt(16u) == 4u);
	CHECK(csim::city_isqrt(1'000'000'000'000u) == 1'000'000u);
}

// -----------------------------------------------------------------------------
// -- roads
// -----------------------------------------------------------------------------

TEST_CASE("city roads: every built road lies on the map")
{
	for (u64 seed = 1u; seed <= 8u; ++seed) {
		TestCity const city = test_city_create(seed);
		i32bbox2 const map {
			{ 0, 0 },
			{
				static_cast<i32>(skTestCityDim.x) - 1,
				static_cast<i32>(skTestCityDim.y) - 1,
			},
		};
		for (csim::CityRoad const & road : city.roads.roads) {
			if (!road.laid) { continue; }
			CHECK(test_city_inside(road.paving, map));
			CHECK(test_city_inside(road.asphalt, road.paving));
		}
	}
}

TEST_CASE("city roads: blocks keep off every road")
{
	for (u64 seed = 1u; seed <= 8u; ++seed) {
		TestCity const city = test_city_create(seed);
		for (csim::CityBlock const & block : city.roads.blocks) {
			for (csim::CityRoad const & road : city.roads.roads) {
				if (!road.laid) { continue; }
				CHECK_FALSE(test_city_overlap(block.land, road.paving));
			}
		}
	}
}

TEST_CASE("city roads: every built road is joined to the avenues")
{
	for (u64 seed = 1u; seed <= 8u; ++seed) {
		TestCity const city = test_city_create(seed);
		std::vector<csim::CityRoad> const & roads = city.roads.roads;

		// -- spread out from the avenues through roads whose paving touches
		std::vector<bool> reached(roads.size(), false);
		reached[0] = true;
		reached[1] = true;
		bool grew = true;
		while (grew) {
			grew = false;
			for (usize a = 0u; a < roads.size(); ++a) {
				if (!roads[a].laid || reached[a]) { continue; }
				for (usize b = 0u; b < roads.size(); ++b) {
					if (!reached[b]) { continue; }
					if (!test_city_overlap(roads[a].asphalt, roads[b].asphalt)) {
						continue;
					}
					reached[a] = true;
					grew = true;
					break;
				}
			}
		}
		for (usize index = 0u; index < roads.size(); ++index) {
			if (!roads[index].laid) { continue; }
			CHECK(reached[index]);
		}
	}
}

TEST_CASE("city roads: the town has many streets")
{
	TestCity const city = test_city_create(3u);
	usize laid = 0u;
	for (csim::CityRoad const & road : city.roads.roads) {
		laid += road.laid ? 1u : 0u;
	}
	CHECK(laid > 20u);
	CHECK(city.roads.crosswalks.size() > 40u);
}

// -----------------------------------------------------------------------------
// -- lots
// -----------------------------------------------------------------------------

TEST_CASE("city lots: inside their block, never overlapping")
{
	for (u64 seed = 1u; seed <= 8u; ++seed) {
		TestCity const city = test_city_create(seed);
		CHECK(city.lots.size() > 100u);
		for (usize a = 0u; a < city.lots.size(); ++a) {
			csim::CityLot const & lot = city.lots[a];
			CHECK(test_city_inside(lot.bounds, city.roads.blocks[lot.block].land));
			for (usize b = a + 1u; b < city.lots.size(); ++b) {
				CHECK_FALSE(test_city_overlap(lot.bounds, city.lots[b].bounds));
			}
		}
	}
}

TEST_CASE("city lots: every lot faces a built road")
{
	TestCity const city = test_city_create(5u);
	for (csim::CityLot const & lot : city.lots) {
		REQUIRE(lot.road != csim::skCityRoadSentinel);
		CHECK(city.roads.roads[lot.road].laid);
	}
}
