#include <city/city-lot.hpp>

#include <sim/sampler.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how lots of a zone are cut: how deep at the most, and how wide, from the
//   poorest to the wealthiest
struct ImplCityLotSize {
	i32 depthMax;
	i32 widthPoor;
	i32 widthRich;
	// how much wider than the least a lot may be
	i32 widthSpread;
};

static
auto impl_city_lot_size(csim::CityZone const zone) -> ImplCityLotSize
{
	switch (zone) {
		case csim::CityZone::Core: return { 34, 24, 30, 6 };
		case csim::CityZone::Urban: return { 26, 22, 28, 10 };
		case csim::CityZone::Commercial: return { 36, 20, 28, 12 };
		case csim::CityZone::Residential: return { 24, 12, 19, 3 };
		case csim::CityZone::Rural: return { 56, 36, 48, 20 };
	}
	return {};
}

// blocks of these zones no larger than this become a single lot
static constexpr i32 skImplCityWholeBlockMax = 84;

// returns the stretch along the side, from its lowest tile to its highest
static
auto impl_city_side_span(
	i32bbox2 const land,
	csim::CitySide const side
) -> i32v2
{
	bool const across = side == csim::CitySide::Up || side == csim::CitySide::Down;
	return across ? i32v2 { land.min.x, land.max.x } : i32v2 { land.min.y, land.max.y };
}

// returns the lot box for the stretch along the side, reaching the depth into
//   the land
static
auto impl_city_lot_box(
	i32bbox2 const land,
	csim::CitySide const side,
	i32 const low,
	i32 const high,
	i32 const depth
) -> i32bbox2
{
	switch (side) {
		case csim::CitySide::Up:
			return { { low, land.min.y }, { high, land.min.y + depth - 1 } };
		case csim::CitySide::Down:
			return { { low, land.max.y - depth + 1 }, { high, land.max.y } };
		case csim::CitySide::Left:
			return { { land.min.x, low }, { land.min.x + depth - 1, high } };
		case csim::CitySide::Right:
			return { { land.max.x - depth + 1, low }, { land.max.x, high } };
	}
	return {};
}

// returns the two sides at the ends of this one
static
auto impl_city_side_ends(
	csim::CitySide const side
) -> srat::array<csim::CitySide, 2>
{
	bool const across = side == csim::CitySide::Up || side == csim::CitySide::Down;
	if (across) { return {{ csim::CitySide::Left, csim::CitySide::Right }}; }
	return {{ csim::CitySide::Up, csim::CitySide::Down }};
}

struct ImplCityLotCut {
	csim::CityLotsCreateInfo const * createInfo;
	u32 blockIndex;
	csim::CityBlock const * block;
	std::vector<csim::CityLot> * lots;
};

// returns a lot filled in with what the land is like at its middle
static
auto impl_city_lot(
	ImplCityLotCut const & cut,
	i32bbox2 const bounds,
	csim::CitySide const side,
	bool const corner,
	bool const whole
) -> csim::CityLot
{
	csim::CityFields const & fields = *cut.createInfo->fields;
	i32v2 const middle = csim::city_box_middle(bounds);
	u32 const density = csim::city_fields_density_at(fields, middle);
	return csim::CityLot {
		.bounds = bounds,
		.front = side,
		.block = cut.blockIndex,
		.road = cut.block->roads[static_cast<usize>(side)],
		.zone = cut.block->zone,
		.density = density,
		.wealth = csim::city_fields_wealth_at(fields, middle),
		.corner = corner,
		.whole = whole,
	};
}

// cuts lots along one side of the block, as deep as given
static
auto impl_city_lots_side(
	ImplCityLotCut const & cut,
	csim::CitySide const side,
	i32 const depth
) -> void
{
	// -- only where the street runs
	csim::CityBlock const & block = *cut.block;
	std::optional<i32v2> const frontage = (
		csim::city_block_frontage(*cut.createInfo->roads, block, side)
	);
	if (!frontage || depth <= 0) { return; }

	// -- how wide, from the wealth there
	ImplCityLotSize const size = impl_city_lot_size(block.zone);
	i32v2 const middle = csim::city_box_middle(block.land);
	i32 const wealth = static_cast<i32>(
		csim::city_fields_wealth_at(*cut.createInfo->fields, middle)
	);
	i32 const widthMin = (
		size.widthPoor
		+ (size.widthRich - size.widthPoor) * wealth
			/ static_cast<i32>(csim::skCityFieldMax)
	);
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = cut.createInfo->seed,
			.time = cut.blockIndex,
			.entity = static_cast<u64>(side),
			.tag = csim::hash_tag("city-lot-width"),
		}
	);

	// -- corners, where the streets at the ends run
	srat::array<csim::CitySide, 2> const ends = impl_city_side_ends(side);
	i32v2 const span = impl_city_side_span(block.land, side);
	std::optional<i32v2> const lowEnd = (
		csim::city_block_frontage(*cut.createInfo->roads, block, ends[0])
	);
	std::optional<i32v2> const highEnd = (
		csim::city_block_frontage(*cut.createInfo->roads, block, ends[1])
	);

	// -- one after another, the last taking what is left
	i32 at = frontage->x;
	while (frontage->y - at + 1 >= widthMin) {
		i32 const width = static_cast<i32>(
			stream.nextU32Range(
				static_cast<u32>(widthMin),
				static_cast<u32>(widthMin + size.widthSpread) + 1u
			)
		);
		i32 const left = frontage->y - at + 1;
		i32 const taken = left - width < widthMin ? left : width;
		i32 const high = at + taken - 1;
		bool const corner = (
			(at == span.x && lowEnd.has_value())
			|| (high == span.y && highEnd.has_value())
		);
		cut.lots->emplace_back(
			impl_city_lot(
				cut,
				impl_city_lot_box(block.land, side, at, high, depth),
				side,
				corner,
				false
			)
		);
		at = high + 1;
	}
}

// cuts the block into lots
static
auto impl_city_block_cut(ImplCityLotCut const & cut) -> void
{
	using csim::CitySide;
	csim::CityBlock const & block = *cut.block;
	csim::CityRoads const & roads = *cut.createInfo->roads;
	i32 const width = block.land.max.x - block.land.min.x + 1;
	i32 const height = block.land.max.y - block.land.min.y + 1;

	// -- which sides face a street
	srat::array<bool, 4> fronted {};
	u32 frontedCount = 0u;
	for (usize side = 0u; side < 4u; ++side) {
		fronted[side] = (
			csim::city_block_frontage(roads, block, static_cast<CitySide>(side))
				.has_value()
		);
		frontedCount += fronted[side] ? 1u : 0u;
	}
	if (frontedCount == 0u) { return; }

	// -- small apartment blocks are built over whole, around a courtyard
	bool const small = (
		width <= skImplCityWholeBlockMax && height <= skImplCityWholeBlockMax
	);
	bool const urban = block.zone == csim::CityZone::Urban;
	if (urban && small && frontedCount >= 2u) {
		// -- facing the street that runs furthest along it
		CitySide best = CitySide::Up;
		i32 longest = -1;
		for (usize side = 0u; side < 4u; ++side) {
			std::optional<i32v2> const frontage = (
				csim::city_block_frontage(roads, block, static_cast<CitySide>(side))
			);
			if (!frontage) { continue; }
			i32 const length = frontage->y - frontage->x + 1;
			if (length > longest) {
				longest = length;
				best = static_cast<CitySide>(side);
			}
		}
		cut.lots->emplace_back(impl_city_lot(cut, block.land, best, true, true));
		return;
	}

	// -- along the long sides, back to back when both face a street
	ImplCityLotSize const size = impl_city_lot_size(block.zone);
	bool const wide = width >= height;
	srat::array<CitySide, 2> const sides = (
		wide
		? srat::array<CitySide, 2> {{ CitySide::Up, CitySide::Down }}
		: srat::array<CitySide, 2> {{ CitySide::Left, CitySide::Right }}
	);
	i32 const across = wide ? height : width;
	bool const both = (
		fronted[static_cast<usize>(sides[0])]
		&& fronted[static_cast<usize>(sides[1])]
	);
	i32 const depth = i32_min(size.depthMax, both ? across / 2 : across);
	bool const anyLong = (
		fronted[static_cast<usize>(sides[0])]
		|| fronted[static_cast<usize>(sides[1])]
	);
	if (anyLong) {
		// -- towers reach through shallow blocks, facing a single street
		bool const through = block.zone == csim::CityZone::Core && across <= 44;
		if (through) {
			bool const first = fronted[static_cast<usize>(sides[0])];
			impl_city_lots_side(cut, first ? sides[0] : sides[1], across);
			return;
		}
		for (CitySide const side : sides) {
			impl_city_lots_side(cut, side, depth);
		}
		return;
	}

	// -- or along the short sides when only they do
	srat::array<CitySide, 2> const ends = impl_city_side_ends(sides[0]);
	i32 const along = wide ? width : height;
	bool const bothEnds = (
		fronted[static_cast<usize>(ends[0])]
		&& fronted[static_cast<usize>(ends[1])]
	);
	i32 const endDepth = i32_min(size.depthMax, bothEnds ? along / 2 : along);
	for (CitySide const end : ends) {
		impl_city_lots_side(cut, end, endDepth);
	}
}

// -----------------------------------------------------------------------------
// -- city lots
// -----------------------------------------------------------------------------

auto csim::city_lots_create(
	CityLotsCreateInfo const & createInfo
) -> std::vector<CityLot>
{
	std::vector<CityLot> lots {};
	CityRoads const & roads = *createInfo.roads;
	for (usize index = 0u; index < roads.blocks.size(); ++index) {
		impl_city_block_cut(
			ImplCityLotCut {
				.createInfo = &createInfo,
				.blockIndex = static_cast<u32>(index),
				.block = &roads.blocks[index],
				.lots = &lots,
			}
		);
	}
	return lots;
}

auto csim::city_lot_frame(CityLot const & lot) -> i32v2
{
	i32v2 const size = lot.bounds.max - lot.bounds.min + i32v2 { 1, 1 };
	bool const across = lot.front == CitySide::Up || lot.front == CitySide::Down;
	return across ? size : i32v2 { size.y, size.x };
}
