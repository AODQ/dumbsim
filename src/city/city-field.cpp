#include <city/city-field.hpp>

#include <sim/sampler.hpp>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// lowest density of each zone, from the busiest
static constexpr u32 skImplCityCoreDensity = 720u;
static constexpr u32 skImplCityUrbanDensity = 600u;
static constexpr u32 skImplCityCommercialDensity = 440u;
static constexpr u32 skImplCityResidentialDensity = 200u;

// how dense the middle of a village is
static constexpr i32 skImplCityVillagePeak = 540;

// cells between the points noise is picked at
static constexpr i32 skImplCityDensityNoiseCells = 12;
static constexpr i32 skImplCityWealthNoiseCells = 10;
static constexpr i32 skImplCityWealthDetailCells = 4;

// how far noise moves density either way
static constexpr i32 skImplCityDensityNoise = 90;

// how far the side of town moves wealth either way
static constexpr i32 skImplCityWealthBias = 300;

// fixed point one, for blending between noise points
static constexpr i32 skImplCityBlendOne = 1024;

// returns a value from 0 to skCityFieldMax picked for the lattice point
static
auto impl_city_lattice(
	u64 const seed,
	u64 const tag,
	i32 const x,
	i32 const y
) -> i32
{
	u64 const a = csim::hash_u64_combine(seed, tag);
	u64 const b = csim::hash_u64_combine(
		a,
		static_cast<u64>(static_cast<u32>(x))
	);
	u64 const c = csim::hash_u64_combine(
		b,
		static_cast<u64>(static_cast<u32>(y))
	);
	return static_cast<i32>(c % (csim::skCityFieldMax + 1u));
}

// returns the eased blend weight, both in fixed point
static
auto impl_city_ease(i32 const t) -> i32
{
	// -- smoothstep
	i64 const t64 = t;
	i64 const eased = (
		t64 * t64 * (3 * skImplCityBlendOne - 2 * t64)
		/ (skImplCityBlendOne * skImplCityBlendOne)
	);
	return static_cast<i32>(eased);
}

// returns the blend from a to b by the weight, in fixed point
static
auto impl_city_lerp(i32 const a, i32 const b, i32 const weight) -> i32
{
	return a + (b - a) * weight / skImplCityBlendOne;
}

// returns smooth noise from 0 to skCityFieldMax at the cell, varying over the
//   spacing in cells
static
auto impl_city_noise(
	u64 const seed,
	u64 const tag,
	i32v2 const cell,
	i32 const spacing
) -> i32
{
	// -- lattice points around the cell
	i32 const x0 = cell.x / spacing;
	i32 const y0 = cell.y / spacing;
	i32 const tx = (cell.x % spacing) * skImplCityBlendOne / spacing;
	i32 const ty = (cell.y % spacing) * skImplCityBlendOne / spacing;
	i32 const v00 = impl_city_lattice(seed, tag, x0, y0);
	i32 const v10 = impl_city_lattice(seed, tag, x0 + 1, y0);
	i32 const v01 = impl_city_lattice(seed, tag, x0, y0 + 1);
	i32 const v11 = impl_city_lattice(seed, tag, x0 + 1, y0 + 1);

	// -- blend between them
	i32 const ex = impl_city_ease(tx);
	i32 const ey = impl_city_ease(ty);
	i32 const top = impl_city_lerp(v00, v10, ex);
	i32 const bottom = impl_city_lerp(v01, v11, ex);
	return impl_city_lerp(top, bottom, ey);
}

// returns how dense a place is the given distance from a peak
static
auto impl_city_peak(i32 const peak, i32 const distance, i32 const reach) -> i32
{
	if (distance >= reach) { return 0; }
	return peak - peak * distance / reach;
}

// returns the value of the field at the tile, blended between cells
static
auto impl_city_field_at(
	csim::CityFields const & fields,
	std::vector<u16> const & values,
	i32v2 const tile
) -> u32
{
	// -- cells around the tile, by their middles
	i32 const half = csim::skCityFieldCell / 2;
	i32 const lastX = static_cast<i32>(fields.cells.x) - 1;
	i32 const lastY = static_cast<i32>(fields.cells.y) - 1;
	i32 const fx = i32_max(tile.x - half, 0);
	i32 const fy = i32_max(tile.y - half, 0);
	i32 const x0 = i32_min(fx / csim::skCityFieldCell, lastX);
	i32 const y0 = i32_min(fy / csim::skCityFieldCell, lastY);
	i32 const x1 = i32_min(x0 + 1, lastX);
	i32 const y1 = i32_min(y0 + 1, lastY);
	i32 const tx = (
		(fx % csim::skCityFieldCell) * skImplCityBlendOne / csim::skCityFieldCell
	);
	i32 const ty = (
		(fy % csim::skCityFieldCell) * skImplCityBlendOne / csim::skCityFieldCell
	);

	// -- blend
	auto const value = [&](i32 const x, i32 const y) -> i32 {
		usize const index = (
			static_cast<usize>(y) * fields.cells.x + static_cast<u32>(x)
		);
		return values[index];
	};
	i32 const top = impl_city_lerp(value(x0, y0), value(x1, y0), tx);
	i32 const bottom = impl_city_lerp(value(x0, y1), value(x1, y1), tx);
	return static_cast<u32>(impl_city_lerp(top, bottom, ty));
}

// -----------------------------------------------------------------------------
// -- city zone
// -----------------------------------------------------------------------------

auto csim::city_zone_of_density(u32 const density) -> CityZone
{
	if (density >= skImplCityCoreDensity) { return CityZone::Core; }
	if (density >= skImplCityUrbanDensity) { return CityZone::Urban; }
	if (density >= skImplCityCommercialDensity) { return CityZone::Commercial; }
	if (density >= skImplCityResidentialDensity) {
		return CityZone::Residential;
	}
	return CityZone::Rural;
}

// -----------------------------------------------------------------------------
// -- city fields
// -----------------------------------------------------------------------------

auto csim::city_isqrt(u64 const value) -> u32
{
	// -- binary search for the largest root that fits
	u64 low = 0u;
	u64 high = u64 { 1u } << 32u;
	while (high - low > 1u) {
		u64 const middle = (low + high) / 2u;
		if (middle * middle <= value) {
			low = middle;
		} else {
			high = middle;
		}
	}
	return static_cast<u32>(low);
}

auto csim::city_distance(i32v2 const a, i32v2 const b) -> i32
{
	i64 const dx = a.x - b.x;
	i64 const dy = a.y - b.y;
	return static_cast<i32>(city_isqrt(static_cast<u64>(dx * dx + dy * dy)));
}

auto csim::city_box_middle(i32bbox2 const box) -> i32v2
{
	return { (box.min.x + box.max.x) / 2, (box.min.y + box.max.y) / 2 };
}

auto csim::city_fields_create(
	CityFieldsCreateInfo const & createInfo
) -> CityFields
{
	// -- one cell for every few tiles, covering the whole map
	u32v2 const cells {
		(createInfo.dim.x + skCityFieldCell - 1u) / skCityFieldCell,
		(createInfo.dim.y + skCityFieldCell - 1u) / skCityFieldCell,
	};
	CityFields fields {
		.cells = cells,
		.density = std::vector<u16>(cells.x * cells.y, u16 { 0u }),
		.wealth = std::vector<u16>(cells.x * cells.y, u16 { 0u }),
	};

	// -- which side of town is wealthier
	srat::array<i32v2, 8> const directions {{
		{ 1000, 0 }, { -1000, 0 }, { 0, 1000 }, { 0, -1000 },
		{ 707, 707 }, { -707, 707 }, { 707, -707 }, { -707, -707 },
	}};
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = createInfo.seed,
			.time = 0u,
			.entity = 0u,
			.tag = hash_tag("city-wealth-side"),
		}
	);
	i32v2 const rich = directions[stream.nextU32Range(0u, 8u)];

	for (u32 y = 0u; y < cells.y; ++y) {
		for (u32 x = 0u; x < cells.x; ++x) {
			// -- middle of the cell
			i32v2 const cell { static_cast<i32>(x), static_cast<i32>(y) };
			i32v2 const tile {
				cell.x * skCityFieldCell + skCityFieldCell / 2,
				cell.y * skCityFieldCell + skCityFieldCell / 2,
			};

			// -- the town and its villages, whichever is denser
			i32 base = impl_city_peak(
				static_cast<i32>(skCityFieldMax),
				city_distance(tile, createInfo.center),
				createInfo.reach
			);
			for (CityVillage const & village : createInfo.villages) {
				base = i32_max(
					base,
					impl_city_peak(
						skImplCityVillagePeak,
						city_distance(tile, village.center),
						village.radius
					)
				);
			}

			// -- roughened by noise
			i32 const roughness = (
				impl_city_noise(
					createInfo.seed,
					hash_tag("city-density-noise"),
					cell,
					skImplCityDensityNoiseCells
				)
				- static_cast<i32>(skCityFieldMax) / 2
			);
			i32 const density = i32_clamp(
				base + roughness * skImplCityDensityNoise * 2
					/ static_cast<i32>(skCityFieldMax),
				0,
				static_cast<i32>(skCityFieldMax)
			);

			// -- wealth, from noise leaning towards one side of town
			i32 const broad = impl_city_noise(
				createInfo.seed,
				hash_tag("city-wealth-noise"),
				cell,
				skImplCityWealthNoiseCells
			);
			i32 const detail = impl_city_noise(
				createInfo.seed,
				hash_tag("city-wealth-detail"),
				cell,
				skImplCityWealthDetailCells
			);
			i32v2 const offset = tile - createInfo.center;
			i64 const along = (
				static_cast<i64>(offset.x) * rich.x
				+ static_cast<i64>(offset.y) * rich.y
			);
			i32 const bias = static_cast<i32>(
				along * skImplCityWealthBias
				/ (static_cast<i64>(createInfo.reach) * 1000)
			);
			i32 const wealth = i32_clamp(
				(broad * 7 + detail * 3) / 10 + bias,
				0,
				static_cast<i32>(skCityFieldMax)
			);

			// -- store
			usize const index = static_cast<usize>(y) * cells.x + x;
			fields.density[index] = static_cast<u16>(density);
			fields.wealth[index] = static_cast<u16>(wealth);
		}
	}
	return fields;
}

auto csim::city_fields_density_at(
	CityFields const & fields,
	i32v2 const tile
) -> u32
{
	return impl_city_field_at(fields, fields.density, tile);
}

auto csim::city_fields_wealth_at(
	CityFields const & fields,
	i32v2 const tile
) -> u32
{
	return impl_city_field_at(fields, fields.wealth, tile);
}

auto csim::city_fields_density_max(
	CityFields const & fields,
	i32bbox2 const box
) -> u32
{
	// -- every cell the box touches
	i32 const lastX = static_cast<i32>(fields.cells.x) - 1;
	i32 const lastY = static_cast<i32>(fields.cells.y) - 1;
	i32 const x0 = i32_clamp(box.min.x / skCityFieldCell, 0, lastX);
	i32 const y0 = i32_clamp(box.min.y / skCityFieldCell, 0, lastY);
	i32 const x1 = i32_clamp(box.max.x / skCityFieldCell, 0, lastX);
	i32 const y1 = i32_clamp(box.max.y / skCityFieldCell, 0, lastY);
	u32 highest = 0u;
	for (i32 y = y0; y <= y1; ++y) {
		for (i32 x = x0; x <= x1; ++x) {
			usize const index = (
				static_cast<usize>(y) * fields.cells.x + static_cast<u32>(x)
			);
			highest = std::max<u32>(highest, fields.density[index]);
		}
	}
	return highest;
}
