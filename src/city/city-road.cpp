#include <city/city-road.hpp>

#include <sim/sampler.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how large blocks of each zone grow before a street splits them, across
//   their short and long sides, and how small a split may leave them
struct ImplCityBlockSize {
	i32 shortMax;
	i32 longMax;
	i32 childMin;
	// where along the side splits fall, in percent
	i32 splitLow;
	i32 splitHigh;
};

static
auto impl_city_block_size(csim::CityZone const zone) -> ImplCityBlockSize
{
	switch (zone) {
		case csim::CityZone::Core: return { 62, 76, 34, 40, 60 };
		case csim::CityZone::Urban: return { 60, 84, 36, 35, 65 };
		case csim::CityZone::Commercial: return { 64, 112, 36, 35, 65 };
		case csim::CityZone::Residential: return { 50, 150, 30, 45, 55 };
		case csim::CityZone::Rural: return { 0, 0, 0, 0, 0 };
	}
	return {};
}

// the land between roads, waiting to be split or kept as a block
struct ImplCityRect {
	i32bbox2 land;
	srat::array<u32, 4> roads;
};

// how far apart density is checked along a road, and how far to its sides
static constexpr i32 skImplCityRoadSampleStep = 8;
static constexpr i32 skImplCityRoadSampleSide = 12;

// stretches of road shorter than this are not built
static constexpr i32 skImplCityRoadLaidMin = 16;

// built stretches that stop this close to the end of a road reach it
static constexpr i32 skImplCityRoadSnap = 24;

// distance between crosswalks along a road away from crossings
static constexpr i32 skImplCityCrosswalkSpacing = 64;

// returns the index of the side in a box's sides
static
auto impl_city_side(csim::CitySide const side) -> usize
{
	return static_cast<usize>(side);
}

// returns how dense the land is on either side of the road at a point along it
static
auto impl_city_road_density(
	csim::CityFields const & fields,
	csim::CityRoad const & road,
	i32 const along
) -> u32
{
	i32 const before = road.band - skImplCityRoadSampleSide;
	i32 const after = road.band + road.width + skImplCityRoadSampleSide;
	auto const at = [&](i32 const across) {
		i32v2 const tile = road.vertical ? i32v2 { across, along } : i32v2 { along, across };
		return csim::city_fields_density_at(fields, tile);
	};
	return std::max(at(before), at(after));
}

// creates a road of the class along the band, between the roads at its ends
static
auto impl_city_road(
	csim::CityRoadClass const roadClass,
	bool const vertical,
	i32 const band,
	i32 const from,
	i32 const to,
	u32 const roadFrom,
	u32 const roadTo
) -> csim::CityRoad
{
	bool const avenue = roadClass == csim::CityRoadClass::Avenue;
	return csim::CityRoad {
		.roadClass = roadClass,
		.vertical = vertical,
		.band = band,
		.width = avenue ? csim::skCityAvenueWidth : csim::skCityStreetWidth,
		.sidewalk = (
			avenue ? csim::skCityAvenueSidewalk : csim::skCityStreetSidewalk
		),
		.from = from,
		.to = to,
		.roadFrom = roadFrom,
		.roadTo = roadTo,
		.laid = avenue,
		.laidFrom = from,
		.laidTo = to,
		.paving = {},
		.asphalt = {},
	};
}

// returns the box across the road's band over the stretch along it
static
auto impl_city_road_box(
	csim::CityRoad const & road,
	i32 const acrossLow,
	i32 const acrossHigh,
	i32 const alongLow,
	i32 const alongHigh
) -> i32bbox2
{
	if (road.vertical) {
		return { { acrossLow, alongLow }, { acrossHigh, alongHigh } };
	}
	return { { alongLow, acrossLow }, { alongHigh, acrossHigh } };
}

// returns the box over the road's asphalt, across its whole band
static
auto impl_city_road_asphalt_across(csim::CityRoad const & road) -> i32v2
{
	return {
		road.band + road.sidewalk,
		road.band + road.width - 1 - road.sidewalk,
	};
}

// lays the stretch of the road that the land beside it needs, if any
static
auto impl_city_road_lay(
	csim::CityFields const & fields,
	csim::CityRoad & road
) -> void
{
	// -- the developed stretch
	std::optional<i32> low {};
	i32 high = road.from;
	for (i32 along = road.from; along <= road.to; along += skImplCityRoadSampleStep) {
		u32 const density = impl_city_road_density(fields, road, along);
		if (csim::city_zone_of_density(density) == csim::CityZone::Rural) {
			continue;
		}
		if (!low) { low = along; }
		high = i32_min(along + skImplCityRoadSampleStep - 1, road.to);
	}
	if (!low || high - *low + 1 < skImplCityRoadLaidMin) { return; }

	// -- reaching the ends when close to them
	road.laid = true;
	road.laidFrom = *low - road.from < skImplCityRoadSnap ? road.from : *low;
	road.laidTo = road.to - high < skImplCityRoadSnap ? road.to : high;
}

// makes sure the road covers the stretch along it
static
auto impl_city_road_cover(
	csim::CityRoad & road,
	i32 const low,
	i32 const high
) -> void
{
	if (!road.laid) {
		road.laid = true;
		road.laidFrom = low;
		road.laidTo = high;
		return;
	}
	road.laidFrom = i32_min(road.laidFrom, low);
	road.laidTo = i32_max(road.laidTo, high);
}

// joins every built road to the road at one of its ends, building more of
//   the roads it joins where needed
static
auto impl_city_roads_join(std::vector<csim::CityRoad> & roads) -> void
{
	// -- the newest first, as every road was split off one before it
	for (usize index = roads.size(); index-- > 0u;) {
		csim::CityRoad & road = roads[index];
		if (!road.laid || road.roadClass == csim::CityRoadClass::Avenue) {
			continue;
		}

		// -- reach whichever end is closest, unless one is reached
		bool const reachesFrom = (
			road.laidFrom == road.from && road.roadFrom != csim::skCityRoadSentinel
		);
		bool const reachesTo = (
			road.laidTo == road.to && road.roadTo != csim::skCityRoadSentinel
		);
		if (!reachesFrom && !reachesTo) {
			bool const fromOpen = road.roadFrom != csim::skCityRoadSentinel;
			bool const toOpen = road.roadTo != csim::skCityRoadSentinel;
			bool const towardsFrom = (
				fromOpen
				&& (!toOpen || road.laidFrom - road.from <= road.to - road.laidTo)
			);
			if (towardsFrom) {
				road.laidFrom = road.from;
			} else {
				road.laidTo = road.to;
			}
		}

		// -- the roads it reaches, built where it meets them
		i32 const low = road.band;
		i32 const high = road.band + road.width - 1;
		if (road.laidFrom == road.from && road.roadFrom != csim::skCityRoadSentinel) {
			impl_city_road_cover(roads[road.roadFrom], low, high);
		}
		if (road.laidTo == road.to && road.roadTo != csim::skCityRoadSentinel) {
			impl_city_road_cover(roads[road.roadTo], low, high);
		}
	}
}

// returns where the road's paving starts or ends along it, into the road at
//   that end when it reaches it
static
auto impl_city_road_end(
	std::vector<csim::CityRoad> const & roads,
	csim::CityRoad const & road,
	bool const atFrom
) -> i32
{
	i32 const laid = atFrom ? road.laidFrom : road.laidTo;
	i32 const end = atFrom ? road.from : road.to;
	u32 const other = atFrom ? road.roadFrom : road.roadTo;
	if (laid != end || other == csim::skCityRoadSentinel) { return laid; }

	// -- up to the far side of the other road's asphalt
	csim::CityRoad const & joined = roads[other];
	i32v2 const asphalt = impl_city_road_asphalt_across(joined);
	return atFrom ? asphalt.x : asphalt.y;
}

// sets the paving and asphalt of every built road
static
auto impl_city_roads_pave(std::vector<csim::CityRoad> & roads) -> void
{
	for (csim::CityRoad & road : roads) {
		if (!road.laid) { continue; }
		i32 const low = impl_city_road_end(roads, road, true);
		i32 const high = impl_city_road_end(roads, road, false);

		// -- sidewalk around ends that stop short
		bool const deadFrom = low == road.laidFrom && low != road.from;
		bool const deadTo = high == road.laidTo && high != road.to;
		i32 const asphaltLow = deadFrom ? low + road.sidewalk : low;
		i32 const asphaltHigh = deadTo ? high - road.sidewalk : high;
		i32v2 const across = impl_city_road_asphalt_across(road);
		road.paving = impl_city_road_box(
			road,
			road.band,
			road.band + road.width - 1,
			low,
			high
		);
		road.asphalt = impl_city_road_box(
			road,
			across.x,
			across.y,
			asphaltLow,
			asphaltHigh
		);
	}
}

// adds crosswalks where the road meets the road at its end: across it along
//   the other road's sidewalk, across the other road along its sidewalks,
//   and where vehicles take turns in the middle
static
auto impl_city_junction_crosswalks(
	std::vector<csim::CityCrosswalk> & crosswalks,
	csim::CityRoad const & road,
	csim::CityRoad const & joined,
	bool const atFrom
) -> void
{
	i32v2 const asphalt = impl_city_road_asphalt_across(road);
	i32v2 const joinedAsphalt = impl_city_road_asphalt_across(joined);

	// -- in the middle of the crossing
	crosswalks.emplace_back(
		csim::CityCrosswalk {
			.bounds = impl_city_road_box(
				road,
				asphalt.x,
				asphalt.y,
				joinedAsphalt.x,
				joinedAsphalt.y
			),
			.painted = false,
		}
	);

	// -- across this road, along the other's sidewalk on this side
	i32 const sidewalkLow = (
		atFrom
		? joined.band + joined.width - joined.sidewalk
		: joined.band
	);
	crosswalks.emplace_back(
		csim::CityCrosswalk {
			.bounds = impl_city_road_box(
				road,
				asphalt.x,
				asphalt.y,
				sidewalkLow,
				sidewalkLow + joined.sidewalk - 1
			),
			.painted = true,
		}
	);

	// -- across the other road, along both of this road's sidewalks
	for (i32 const low : { road.band, road.band + road.width - road.sidewalk }) {
		crosswalks.emplace_back(
			csim::CityCrosswalk {
				.bounds = impl_city_road_box(
					joined,
					joinedAsphalt.x,
					joinedAsphalt.y,
					low,
					low + road.sidewalk - 1
				),
				.painted = true,
			}
		);
	}
}

// returns true if the stretch along the road is near where another road
//   meets it
static
auto impl_city_near_junction(
	std::vector<csim::CityRoad> const & roads,
	usize const index,
	i32 const along
) -> bool
{
	csim::CityRoad const & road = roads[index];
	i32 const margin = skImplCityCrosswalkSpacing / 4;
	for (csim::CityRoad const & other : roads) {
		if (!other.laid || other.vertical == road.vertical) { continue; }
		bool const meets = (
			other.band - margin <= along
			&& along <= other.band + other.width + margin
		);
		if (!meets) { continue; }
		// -- crossing this road or ending at it
		i32bbox2 const paving = other.paving;
		i32 const reachLow = road.vertical ? paving.min.x : paving.min.y;
		i32 const reachHigh = road.vertical ? paving.max.x : paving.max.y;
		bool const touches = (
			reachLow <= road.band + road.width && reachHigh >= road.band - 1
		);
		if (touches) { return true; }
	}
	return false;
}

// adds every crosswalk: at each crossing, and along roads between them
static
auto impl_city_crosswalks_create(
	std::vector<csim::CityRoad> const & roads,
	csim::CityFields const & fields
) -> std::vector<csim::CityCrosswalk>
{
	std::vector<csim::CityCrosswalk> crosswalks {};

	// -- where roads meet
	for (csim::CityRoad const & road : roads) {
		if (!road.laid) { continue; }
		bool const reachesFrom = (
			road.laidFrom == road.from && road.roadFrom != csim::skCityRoadSentinel
		);
		bool const reachesTo = (
			road.laidTo == road.to && road.roadTo != csim::skCityRoadSentinel
		);
		if (reachesFrom) {
			impl_city_junction_crosswalks(
				crosswalks,
				road,
				roads[road.roadFrom],
				true
			);
		}
		if (reachesTo) {
			impl_city_junction_crosswalks(
				crosswalks,
				road,
				roads[road.roadTo],
				false
			);
		}
	}

	// -- where the avenues cross
	for (usize a = 0u; a < roads.size(); ++a) {
		for (usize b = 0u; b < roads.size(); ++b) {
			csim::CityRoad const & across = roads[a];
			csim::CityRoad const & down = roads[b];
			bool const avenues = (
				across.roadClass == csim::CityRoadClass::Avenue
				&& down.roadClass == csim::CityRoadClass::Avenue
				&& !across.vertical
				&& down.vertical
			);
			if (!avenues) { continue; }
			impl_city_junction_crosswalks(crosswalks, down, across, true);
			impl_city_junction_crosswalks(crosswalks, down, across, false);
		}
	}

	// -- along roads in town, away from crossings
	for (usize index = 0u; index < roads.size(); ++index) {
		csim::CityRoad const & road = roads[index];
		if (!road.laid) { continue; }
		i32v2 const asphalt = impl_city_road_asphalt_across(road);
		i32 const first = road.laidFrom + skImplCityCrosswalkSpacing / 2;
		for (
			i32 along = first;
			along + 1 < road.laidTo;
			along += skImplCityCrosswalkSpacing
		) {
			u32 const density = impl_city_road_density(fields, road, along);
			bool const inTown = (
				csim::city_zone_of_density(density) != csim::CityZone::Rural
			);
			if (!inTown || impl_city_near_junction(roads, index, along)) {
				continue;
			}
			crosswalks.emplace_back(
				csim::CityCrosswalk {
					.bounds = impl_city_road_box(
						road,
						asphalt.x,
						asphalt.y,
						along,
						along + 1
					),
					.painted = true,
				}
			);
		}
	}

	// -- each only once
	std::vector<csim::CityCrosswalk> unique {};
	for (csim::CityCrosswalk const & crosswalk : crosswalks) {
		auto const same = [&](csim::CityCrosswalk const & other) {
			return (
				other.bounds.min == crosswalk.bounds.min
				&& other.bounds.max == crosswalk.bounds.max
			);
		};
		if (std::ranges::any_of(unique, same)) { continue; }
		unique.emplace_back(crosswalk);
	}
	return unique;
}

// distance between trees along an avenue, and how far they keep from
//   crossings
static constexpr i32 skImplCityTreeSpacing = 10;
static constexpr i32 skImplCityTreeClear = 6;

// returns where trees stand along both sides of every avenue, clear of roads
//   crossing it
static
auto impl_city_trees_plant(
	std::vector<csim::CityRoad> const & roads
) -> std::vector<i32v2>
{
	std::vector<i32v2> trees {};
	for (usize index = 0u; index < roads.size(); ++index) {
		csim::CityRoad const & road = roads[index];
		if (road.roadClass != csim::CityRoadClass::Avenue) { continue; }
		for (i32 along = road.from + 4; along <= road.to - 4; along += skImplCityTreeSpacing) {
			// -- away from crossings
			bool clear = true;
			for (csim::CityRoad const & other : roads) {
				if (!other.laid || other.vertical == road.vertical) { continue; }
				bool const near = (
					along >= other.band - skImplCityTreeClear
					&& along <= other.band + other.width + skImplCityTreeClear
				);
				i32 const reachLow = road.vertical ? other.paving.min.x : other.paving.min.y;
				i32 const reachHigh = road.vertical ? other.paving.max.x : other.paving.max.y;
				bool const touches = reachLow <= road.band + road.width && reachHigh >= road.band - 1;
				if (near && touches) { clear = false; }
			}
			if (!clear) { continue; }

			// -- a row in from the outer edge of both sidewalks
			for (i32 const across : { road.band + 1, road.band + road.width - 2 }) {
				trees.emplace_back(road.vertical ? i32v2 { across, along } : i32v2 { along, across });
			}
		}
	}
	return trees;
}

// splits the land with a street, or keeps it as a block once it is the size
//   its zone wants
static
auto impl_city_rect_split(
	csim::CityRoadsCreateInfo const & createInfo,
	ImplCityRect const & rect,
	std::vector<csim::CityRoad> & roads,
	std::vector<ImplCityRect> & pending,
	std::vector<csim::CityBlock> & blocks
) -> void
{
	using csim::CitySide;

	// -- the busiest part of it decides
	csim::CityFields const & fields = *createInfo.fields;
	u32 const density = csim::city_fields_density_max(fields, rect.land);
	csim::CityZone const zone = csim::city_zone_of_density(density);
	i32 const width = rect.land.max.x - rect.land.min.x + 1;
	i32 const height = rect.land.max.y - rect.land.min.y + 1;
	auto const keep = [&]() {
		i32v2 const middle = csim::city_box_middle(rect.land);
		blocks.emplace_back(
			csim::CityBlock {
				.land = rect.land,
				.roads = rect.roads,
				.zone = csim::city_zone_of_density(
					csim::city_fields_density_at(fields, middle)
				),
			}
		);
	};
	if (zone == csim::CityZone::Rural) {
		keep();
		return;
	}

	// -- across the long side when too long, along it when too deep
	ImplCityBlockSize const size = impl_city_block_size(zone);
	i32 const longSide = i32_max(width, height);
	i32 const shortSide = i32_min(width, height);
	bool const wide = width >= height;
	bool vertical = false;
	if (longSide > size.longMax) {
		vertical = wide;
	} else if (shortSide > size.shortMax) {
		vertical = !wide;
	} else {
		keep();
		return;
	}

	// -- somewhere in the middle, leaving both sides large enough
	i32 const low = vertical ? rect.land.min.x : rect.land.min.y;
	i32 const length = vertical ? width : height;
	i32 const street = csim::skCityStreetWidth;
	i32 const first = i32_max(low + length * size.splitLow / 100, low + size.childMin);
	i32 const last = i32_min(
		low + length * size.splitHigh / 100 - street,
		low + length - size.childMin - street
	);
	if (last < first) {
		keep();
		return;
	}
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = createInfo.seed,
			.time = static_cast<u64>(static_cast<u32>(rect.land.min.x)),
			.entity = static_cast<u64>(static_cast<u32>(rect.land.min.y)),
			.tag = csim::hash_tag("city-road-split"),
		}
	);
	i32 const band = static_cast<i32>(
		stream.nextU32Range(
			static_cast<u32>(first),
			static_cast<u32>(last) + 1u
		)
	);

	// -- the street, between the roads on the sides it runs to
	u32 const index = static_cast<u32>(roads.size());
	u32 const roadFrom = (
		vertical
		? rect.roads[impl_city_side(CitySide::Up)]
		: rect.roads[impl_city_side(CitySide::Left)]
	);
	u32 const roadTo = (
		vertical
		? rect.roads[impl_city_side(CitySide::Down)]
		: rect.roads[impl_city_side(CitySide::Right)]
	);
	csim::CityRoad road = impl_city_road(
		csim::CityRoadClass::Street,
		vertical,
		band,
		vertical ? rect.land.min.y : rect.land.min.x,
		vertical ? rect.land.max.y : rect.land.max.x,
		roadFrom,
		roadTo
	);
	impl_city_road_lay(fields, road);
	roads.emplace_back(road);

	// -- the land on either side
	ImplCityRect before = rect;
	ImplCityRect after = rect;
	if (vertical) {
		before.land.max.x = band - 1;
		before.roads[impl_city_side(CitySide::Right)] = index;
		after.land.min.x = band + street;
		after.roads[impl_city_side(CitySide::Left)] = index;
	} else {
		before.land.max.y = band - 1;
		before.roads[impl_city_side(CitySide::Down)] = index;
		after.land.min.y = band + street;
		after.roads[impl_city_side(CitySide::Up)] = index;
	}
	pending.emplace_back(after);
	pending.emplace_back(before);
}

// -----------------------------------------------------------------------------
// -- city roads
// -----------------------------------------------------------------------------

auto csim::city_roads_create(
	CityRoadsCreateInfo const & createInfo
) -> CityRoads
{
	CityRoads result {};
	std::vector<CityRoad> & roads = result.roads;
	i32 const width = static_cast<i32>(createInfo.dim.x);
	i32 const height = static_cast<i32>(createInfo.dim.y);

	// -- avenues crossing in the middle of town, edge to edge
	i32 const avenue = skCityAvenueWidth;
	i32 const across = createInfo.center.y - avenue / 2;
	i32 const down = createInfo.center.x - avenue / 2;
	roads.emplace_back(
		impl_city_road(
			CityRoadClass::Avenue,
			false,
			across,
			0,
			width - 1,
			skCityRoadSentinel,
			skCityRoadSentinel
		)
	);
	roads.emplace_back(
		impl_city_road(
			CityRoadClass::Avenue,
			true,
			down,
			0,
			height - 1,
			skCityRoadSentinel,
			skCityRoadSentinel
		)
	);

	// -- the four quarters between them, split until each is a block
	u32 const none = skCityRoadSentinel;
	std::vector<ImplCityRect> pending {
		{ { { 0, 0 }, { down - 1, across - 1 } }, {{ none, 0u, none, 1u }} },
		{
			{ { down + avenue, 0 }, { width - 1, across - 1 } },
			{{ none, 0u, 1u, none }},
		},
		{
			{ { 0, across + avenue }, { down - 1, height - 1 } },
			{{ 0u, none, none, 1u }},
		},
		{
			{ { down + avenue, across + avenue }, { width - 1, height - 1 } },
			{{ 0u, none, 1u, none }},
		},
	};
	while (!pending.empty()) {
		ImplCityRect const rect = pending.back();
		pending.pop_back();
		impl_city_rect_split(createInfo, rect, roads, pending, result.blocks);
	}

	// -- joined up, paved and crossable
	impl_city_roads_join(roads);
	impl_city_roads_pave(roads);
	result.crosswalks = impl_city_crosswalks_create(roads, *createInfo.fields);
	result.trees = impl_city_trees_plant(roads);
	return result;
}

auto csim::city_block_frontage(
	CityRoads const & roads,
	CityBlock const & block,
	CitySide const side
) -> std::optional<i32v2>
{
	// -- the built stretch of the road beside it
	u32 const index = block.roads[impl_city_side(side)];
	if (index == skCityRoadSentinel) { return std::nullopt; }
	CityRoad const & road = roads.roads[index];
	if (!road.laid) { return std::nullopt; }

	// -- where it runs past the block
	bool const across = side == CitySide::Up || side == CitySide::Down;
	i32 const low = across ? block.land.min.x : block.land.min.y;
	i32 const high = across ? block.land.max.x : block.land.max.y;
	i32 const from = i32_max(low, road.laidFrom);
	i32 const to = i32_min(high, road.laidTo);
	if (to < from) { return std::nullopt; }
	return i32v2 { from, to };
}
