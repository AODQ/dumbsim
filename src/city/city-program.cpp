#include <city/city-program.hpp>

#include <city/city-template.hpp>

#include <sim/sampler.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <format>
#include <optional>

// -----------------------------------------------------------------------------
// -- impl names
// -----------------------------------------------------------------------------

static constexpr srat::array<char const *, 24> skImplCityTavernNames {{
	"red fox", "golden crown", "three bells", "old mill", "black swan",
	"grey goose", "rusty anchor", "drowned rat", "lucky hare", "silver stag",
	"blind owl", "laughing pike", "copper kettle", "white hart", "brass lamp",
	"crooked oak", "sleeping dog", "wandering wolf", "green man", "iron gate",
	"salt barrel", "broken wheel", "jolly piper", "hidden cellar",
}};

static constexpr srat::array<char const *, 24> skImplCityWords {{
	"ash", "birch", "cedar", "elm", "fern", "hazel", "ivy", "juniper",
	"linden", "maple", "oak", "pine", "rowan", "willow", "alder", "laurel",
	"bramble", "clover", "heather", "thistle", "yarrow", "sorrel", "aspen",
	"poplar",
}};

static constexpr srat::array<char const *, 20> skImplCitySurnames {{
	"ashford", "bramwell", "carrow", "dunmore", "everly", "fairholt",
	"greaves", "hallam", "inchley", "jarrow", "kestrel", "lowther",
	"marlow", "netherby", "oakhurst", "pemberton", "quill", "radley",
	"stanmore", "thorne",
}};

static constexpr srat::array<char const *, 10> skImplCityTrades {{
	"insurance", "shipping", "ledgers", "printing", "surveyors",
	"lawyers", "brokers", "assurance", "trading", "bank",
}};

// returns a name for the use, the nth of its kind
static
auto impl_city_name(
	csim::CityUse const use,
	u32 const nth,
	u64 const seed
) -> std::string
{
	u64 const pick = csim::hash_u64_combine(
		seed,
		static_cast<u64>(use) * 1000u + nth
	);
	auto const word = [&](auto const & list, u64 const salt) {
		return std::string {
			list[csim::hash_u64_combine(pick, salt) % list.size()]
		};
	};
	switch (use) {
		case csim::CityUse::Tavern:
			return "the " + std::string {
				skImplCityTavernNames[(pick + nth) % skImplCityTavernNames.size()]
			};
		case csim::CityUse::Cafe: return word(skImplCityWords, 1u) + " cafe";
		case csim::CityUse::Restaurant: return word(
			skImplCityWords,
			2u
		) + " kitchen";
		case csim::CityUse::GamesHall: return word(
			skImplCityWords,
			3u
		) + " games hall";
		case csim::CityUse::Park: return word(skImplCityWords, 4u) + " park";
		case csim::CityUse::SportsField: return word(
			skImplCityWords,
			5u
		) + " field";
		case csim::CityUse::Square:
			return nth == 0u ? std::string { "market square" } : word(
				skImplCityWords,
				6u
			) + " square";
		case csim::CityUse::Supermarket: return word(
			skImplCitySurnames,
			7u
		) + " market";
		case csim::CityUse::StripMall: return word(skImplCityWords, 8u) + " row";
		case csim::CityUse::Mall: return word(skImplCitySurnames, 9u) + " arcade";
		case csim::CityUse::Hotel: return "hotel " + word(
			skImplCitySurnames,
			10u
		);
		case csim::CityUse::CornerStore: return word(
			skImplCitySurnames,
			11u
		) + " corner store";
		case csim::CityUse::ParcelDepot: return std::format(
			"parcel depot {}",
			nth + 1u
		);
		case csim::CityUse::Warehouse: return word(
			skImplCitySurnames,
			12u
		) + " warehouse";
		case csim::CityUse::Office:
			return word(
				skImplCitySurnames,
				13u
			) + " " + word(skImplCityTrades, 14u);
		case csim::CityUse::OfficeTower: return word(
			skImplCitySurnames,
			15u
		) + " tower";
		case csim::CityUse::ResidentialTower: return word(
			skImplCityWords,
			16u
		) + " heights";
		case csim::CityUse::Apartments: return word(
			skImplCityWords,
			17u
		) + " court";
		case csim::CityUse::Farm: return word(skImplCitySurnames, 18u) + " farm";
		case csim::CityUse::ParkingLot: return "parking";
		case csim::CityUse::Vacant: return "empty lot";
		case csim::CityUse::ConstructionSite: return "building site";
		case csim::CityUse::House: return "house";
		case csim::CityUse::Church: return "church";
		case csim::CityUse::PoliceStation: return "police station";
		case csim::CityUse::CityHall: return "city hall";
	}
	return "lot";
}

// returns the name of a church of the faith
static
auto impl_city_church_name(csim::Faith const faith) -> std::string
{
	switch (faith) {
		case csim::Faith::Hearth: return "hearth church";
		case csim::Faith::Tide: return "tide church";
		case csim::Faith::Lantern: return "lantern church";
		case csim::Faith::None: break;
	}
	return "church";
}

// -----------------------------------------------------------------------------
// -- impl program
// -----------------------------------------------------------------------------

struct ImplCityProgram {
	csim::CityProgramInfo const * info;
	std::vector<csim::CityLot> * lots;
	std::vector<std::optional<csim::CityPlacement>> placed;
	std::vector<bool> removed;
	// how many of each use have been named
	srat::array<u32, 32> named;
};

// a requirement on the lots a use may go on
struct ImplCityWant {
	csim::CityUse use;
	// zones it may go in, by bit
	u32 zones;
	// stays this far from others of its use where it can
	i32 spacing;
	// takes a whole block
	bool block;
	// prefers being close to the middle of town, or away from it
	i32 towardsCenter;
	bool cornerBonus;
	bool avenueBonus;
};

// returns the bit of the zone
static
auto impl_city_zone_bit(csim::CityZone const zone) -> u32
{
	return 1u << static_cast<u32>(zone);
}

// returns true if the next lot continues the strip of this one
static
auto impl_city_lot_next(
	csim::CityLot const & lot,
	csim::CityLot const & next
) -> bool
{
	if (lot.block != next.block || lot.front != next.front) { return false; }
	bool const across = csim::city_side_across(lot.front);
	if (across) {
		return (
			next.bounds.min.x == lot.bounds.max.x + 1
			&& next.bounds.min.y == lot.bounds.min.y
			&& next.bounds.max.y == lot.bounds.max.y
		);
	}
	return (
		next.bounds.min.y == lot.bounds.max.y + 1
		&& next.bounds.min.x == lot.bounds.min.x
		&& next.bounds.max.x == lot.bounds.max.x
	);
}

// returns how many lots from this one, in its strip, make it wide enough, or
//   nothing when they can't
static
auto impl_city_lot_span(
	ImplCityProgram const & program,
	usize const index,
	i32v2 const need
) -> std::optional<usize>
{
	std::vector<csim::CityLot> const & lots = *program.lots;
	i32v2 const frame = csim::city_lot_frame(lots[index]);
	if (frame.y < need.y) { return std::nullopt; }
	i32 width = frame.x;
	usize count = 1u;
	while (width < need.x) {
		usize const next = index + count;
		if (next >= lots.size()) { return std::nullopt; }
		bool const free = !program.removed[next] && !program.placed[next];
		if (!free || !impl_city_lot_next(lots[next - 1u], lots[next])) {
			return std::nullopt;
		}
		width += csim::city_lot_frame(lots[next]).x;
		count += 1u;
	}
	return count;
}

// joins the lot with those after it in its strip
static
auto impl_city_lot_join(
	ImplCityProgram & program,
	usize const index,
	usize const count
) -> void
{
	std::vector<csim::CityLot> & lots = *program.lots;
	for (usize other = index + 1u; other < index + count; ++other) {
		lots[index].bounds.min.x = i32_min(
			lots[index].bounds.min.x,
			lots[other].bounds.min.x
		);
		lots[index].bounds.min.y = i32_min(
			lots[index].bounds.min.y,
			lots[other].bounds.min.y
		);
		lots[index].bounds.max.x = i32_max(
			lots[index].bounds.max.x,
			lots[other].bounds.max.x
		);
		lots[index].bounds.max.y = i32_max(
			lots[index].bounds.max.y,
			lots[other].bounds.max.y
		);
		lots[index].corner = lots[index].corner || lots[other].corner;
		program.removed[other] = true;
	}
}

// returns true if no lot of the block is in use
static
auto impl_city_block_free(
	ImplCityProgram const & program,
	u32 const block
) -> bool
{
	std::vector<csim::CityLot> const & lots = *program.lots;
	for (usize index = 0u; index < lots.size(); ++index) {
		bool const used = (
			lots[index].block == block
			&& !program.removed[index]
			&& program.placed[index].has_value()
		);
		if (used) { return false; }
	}
	return true;
}

// replaces every lot of the block with a single lot over all of it
// returns its index, or nothing when the block has a lot in use
static
auto impl_city_block_take(
	ImplCityProgram & program,
	u32 const block
) -> std::optional<usize>
{
	std::vector<csim::CityLot> & lots = *program.lots;
	std::optional<usize> first {};
	for (usize index = 0u; index < lots.size(); ++index) {
		if (lots[index].block != block || program.removed[index]) { continue; }
		if (program.placed[index]) { return std::nullopt; }
		if (!first) { first = index; }
	}
	if (!first) { return std::nullopt; }
	for (usize index = 0u; index < lots.size(); ++index) {
		if (lots[index].block == block && index != *first) {
			program.removed[index] = true;
		}
	}
	csim::CityLot & lot = lots[*first];
	lot.bounds = program.info->roads->blocks[block].land;
	lot.whole = true;
	lot.corner = true;
	return first;
}

// returns the name for the next of the use
static
auto impl_city_name_next(
	ImplCityProgram & program,
	csim::CityUse const use
) -> std::string
{
	u32 & count = program.named[static_cast<usize>(use)];
	std::string const name = impl_city_name(use, count, program.info->seed);
	count += 1u;
	return name;
}

// returns true if the lot is this far from every lot of the use
static
auto impl_city_lot_spaced(
	ImplCityProgram const & program,
	usize const index,
	csim::CityUse const use,
	i32 const spacing
) -> bool
{
	std::vector<csim::CityLot> const & lots = *program.lots;
	i32v2 const middle = csim::city_box_middle(lots[index].bounds);
	for (usize other = 0u; other < lots.size(); ++other) {
		if (program.removed[other] || !program.placed[other]) { continue; }
		if (program.placed[other]->use != use) { continue; }
		i32v2 const there = csim::city_box_middle(lots[other].bounds);
		if (csim::city_distance(middle, there) < spacing) { return false; }
	}
	return true;
}

// places the use on the best lot for it
// returns the lot, or nothing when no lot fits
static
auto impl_city_want_place(
	ImplCityProgram & program,
	ImplCityWant const & want,
	csim::CityPlacement const & placement
) -> std::optional<usize>
{
	std::vector<csim::CityLot> & lots = *program.lots;
	csim::CityRoads const & roads = *program.info->roads;
	i32v2 const need = csim::city_template_frame_min(want.use);

	// -- the best scoring lot, spaced out where possible
	struct Best { usize index; i64 score; usize span; };
	std::optional<Best> spaced {};
	std::optional<Best> any {};
	for (usize index = 0u; index < lots.size(); ++index) {
		csim::CityLot const & lot = lots[index];
		if (program.removed[index] || program.placed[index]) { continue; }
		if ((want.zones & impl_city_zone_bit(lot.zone)) == 0u) { continue; }

		// -- large enough, alone, with its neighbours or as a whole block
		usize span = 1u;
		if (want.block) {
			if (!impl_city_block_free(program, lot.block)) { continue; }
			i32bbox2 const land = roads.blocks[lot.block].land;
			i32v2 const size = land.max - land.min + i32v2 { 1, 1 };
			bool const fits = (
				i32_max(size.x, size.y) >= i32_max(need.x, need.y)
				&& i32_min(size.x, size.y) >= i32_min(need.x, need.y)
				&& size.x <= 110 && size.y <= 110
			);
			if (!fits) { continue; }
		} else {
			std::optional<usize> const fits = impl_city_lot_span(
				program,
				index,
				need
			);
			if (!fits) { continue; }
			span = *fits;
		}

		// -- where it would rather be
		i32v2 const middle = csim::city_box_middle(lot.bounds);
		i64 score = static_cast<i64>(want.towardsCenter) * csim::city_distance(
			middle,
			program.info->center
		) * -1;
		if (want.cornerBonus && lot.corner) { score += 200; }
		bool const avenue = (
			lot.road != csim::skCityRoadSentinel
			&& roads.roads[lot.road].roadClass == csim::CityRoadClass::Avenue
		);
		if (want.avenueBonus && avenue) { score += 300; }
		score -= static_cast<i64>(span) * 20;
		score += static_cast<i64>(
			csim::hash_u64_combine(program.info->seed, index) % 50u
		);
		Best const candidate { index, score, span };
		if (!any || score > any->score) { any = candidate; }
		bool const apart = impl_city_lot_spaced(
			program,
			index,
			want.use,
			want.spacing
		);
		if (apart && (!spaced || score > spaced->score)) { spaced = candidate; }
	}
	std::optional<Best> const best = spaced ? spaced : any;
	if (!best) { return std::nullopt; }

	// -- take it
	usize index = best->index;
	if (want.block) {
		std::optional<usize> const taken = impl_city_block_take(
			program,
			lots[index].block
		);
		if (!taken) { return std::nullopt; }
		index = *taken;
	} else {
		impl_city_lot_join(program, index, best->span);
	}
	program.placed[index] = placement;
	return index;
}

// returns a placement of the use with nothing else to it
static
auto impl_city_placement(
	csim::CityUse const use,
	std::string const & name
) -> csim::CityPlacement
{
	return csim::CityPlacement {
		.use = use,
		.name = name,
		.faith = csim::Faith::None,
		.groundUse = std::nullopt,
		.groundName = {},
		.newsstand = false,
		.newsstandName = {},
	};
}

// places as many of the use as wanted
static
auto impl_city_want_many(
	ImplCityProgram & program,
	ImplCityWant const & want,
	u32 const count
) -> void
{
	for (u32 index = 0u; index < count; ++index) {
		csim::CityPlacement const placement = impl_city_placement(
			want.use,
			impl_city_name_next(program, want.use)
		);
		if (!impl_city_want_place(program, want, placement)) { return; }
	}
}

// returns the use a lot left over is built with, by its zone
static
auto impl_city_default_use(
	ImplCityProgram const & program,
	usize const index
) -> csim::CityUse
{
	using csim::CityUse;
	csim::CityLot const & lot = (*program.lots)[index];
	i32v2 const frame = csim::city_lot_frame(lot);
	u64 const roll = csim::hash_u64_combine(
		program.info->seed ^ 0x5eedu,
		index
	) % 100u;
	auto const fits = [&](CityUse const use) {
		i32v2 const need = csim::city_template_frame_min(use);
		return frame.x >= need.x && frame.y >= need.y;
	};
	auto const pick = [&](CityUse const use, CityUse const fallback) {
		return fits(use) ? use : (fits(fallback) ? fallback : CityUse::Vacant);
	};
	switch (lot.zone) {
		case csim::CityZone::Core:
			if (roll < 62u) { return pick(CityUse::OfficeTower, CityUse::Office); }
			return pick(CityUse::ResidentialTower, CityUse::Apartments);
		case csim::CityZone::Urban:
			return pick(CityUse::Apartments, CityUse::House);
		case csim::CityZone::Commercial:
			if (roll < 50u) { return pick(CityUse::Office, CityUse::ParkingLot); }
			if (roll < 62u) { return pick(CityUse::ParkingLot, CityUse::Vacant); }
			if (roll < 74u) { return pick(CityUse::Warehouse, CityUse::Office); }
			if (roll < 80u) {
				return pick(CityUse::ConstructionSite, CityUse::Vacant);
			}
			return pick(CityUse::Apartments, CityUse::Office);
		case csim::CityZone::Residential:
			if (roll < 2u && !lot.corner) {
				return pick(CityUse::Vacant, CityUse::Vacant);
			}
			if (roll < 3u && !lot.corner) {
				return pick(CityUse::ConstructionSite, CityUse::House);
			}
			return pick(CityUse::House, CityUse::Vacant);
		case csim::CityZone::Rural:
			return pick(CityUse::Farm, CityUse::House);
	}
	return CityUse::Vacant;
}

// returns about how many live on a lot once built with its zone's homes
static
auto impl_city_lot_people(csim::CityLot const & lot) -> u32
{
	i32v2 const frame = csim::city_lot_frame(lot);
	u32 const roomsAlong = static_cast<u32>(i32_max(frame.x - 5, 0) / 5) * 2u;
	switch (lot.zone) {
		case csim::CityZone::Core: return roomsAlong * 11u * 3u / 2u * 38u / 100u;
		case csim::CityZone::Urban: {
			u32 const sides = frame.y >= 42 ? 2u : 1u;
			return roomsAlong * sides * 4u * 3u / 2u;
		}
		case csim::CityZone::Commercial: return roomsAlong * 4u * 3u / 2u / 5u;
		case csim::CityZone::Residential: return 4u;
		case csim::CityZone::Rural: return 4u;
	}
	return 0u;
}

// -----------------------------------------------------------------------------
// -- city program
// -----------------------------------------------------------------------------

auto csim::city_program_people_estimate(
	std::vector<CityLot> const & lots
) -> u32
{
	u32 people = 0u;
	for (CityLot const & lot : lots) {
		people += impl_city_lot_people(lot);
	}
	return people;
}

auto csim::city_program_assign(
	CityProgramInfo const & info
) -> std::vector<CityPlacement>
{
	std::vector<CityLot> & lots = *info.lots;
	ImplCityProgram program {
		.info = &info,
		.lots = info.lots,
		.placed = std::vector<std::optional<CityPlacement>>(lots.size()),
		.removed = std::vector<bool>(lots.size(), false),
		.named = {},
	};
	u32 const people = std::min(
		city_program_people_estimate(lots),
		info.peopleMax
	);
	u32 const core = impl_city_zone_bit(CityZone::Core);
	u32 const urban = impl_city_zone_bit(CityZone::Urban);
	u32 const commercial = impl_city_zone_bit(CityZone::Commercial);
	u32 const residential = impl_city_zone_bit(CityZone::Residential);

	// -- the square, in the middle of town
	impl_city_want_many(
		program,
		{
			CityUse::Square,
			core | urban | commercial,
			300,
			false,
			10,
			false,
			false
		},
		1u + people / 5000u
	);

	// -- whole blocks of green, spread over town
	impl_city_want_many(
		program,
		{
			CityUse::Park,
			urban | commercial | residential,
			220,
			true,
			0,
			false,
			false
		},
		std::max(1u, people / 900u)
	);
	impl_city_want_many(
		program,
		{
			CityUse::SportsField,
			commercial | residential,
			220,
			true,
			-1,
			false,
			false
		},
		std::max(1u, people / 800u)
	);
	if (people >= 2500u) {
		impl_city_want_many(
			program,
			{ CityUse::Mall, core | commercial, 400, true, 3, false, true },
			1u
		);
	}

	// -- the one police station, close to the middle on a main road
	impl_city_want_many(
		program,
		ImplCityWant {
			.use = CityUse::PoliceStation,
			.zones = core | urban | commercial,
			.spacing = 0,
			.block = false,
			.towardsCenter = 3,
			.cornerBonus = false,
			.avenueBonus = true,
		},
		1u
	);

	// -- the one city hall, in the middle
	impl_city_want_many(
		program,
		ImplCityWant {
			.use = CityUse::CityHall,
			.zones = core | urban | commercial,
			.spacing = 0,
			.block = false,
			.towardsCenter = 3,
			.cornerBonus = false,
			.avenueBonus = true,
		},
		1u
	);

	// -- a church of every faith in every part of town
	u32 const parishes = std::max(1u, people / 1800u);
	for (u32 parish = 0u; parish < parishes; ++parish) {
		for (Faith const faith : { Faith::Hearth, Faith::Tide, Faith::Lantern }) {
			CityPlacement placement = impl_city_placement(
				CityUse::Church,
				impl_city_church_name(faith)
			);
			placement.faith = faith;
			(void)impl_city_want_place(
				program,
				{
					CityUse::Church,
					urban | commercial | residential,
					160,
					false,
					1,
					true,
					false
				},
				placement
			);
		}
	}

	// -- shopping and work along the main roads
	impl_city_want_many(
		program,
		{ CityUse::Supermarket, commercial, 180, false, 0, false, true },
		std::max(1u, people / 1000u)
	);
	impl_city_want_many(
		program,
		{ CityUse::StripMall, commercial, 140, false, -1, false, true },
		people / 1400u
	);
	impl_city_want_many(
		program,
		{ CityUse::Hotel, core | commercial, 200, false, 2, false, true },
		1u + people / 4000u
	);
	if (people >= 600u) {
		impl_city_want_many(
			program,
			{
				CityUse::ParcelDepot,
				commercial | urban,
				260,
				false,
				-1,
				false,
				true
			},
			std::max(1u, people / 1800u)
		);
	}

	// -- places to go out to
	impl_city_want_many(
		program,
		{ CityUse::Tavern, commercial, 60, false, 1, true, false },
		std::clamp(people / 450u, 2u, 10u)
	);
	impl_city_want_many(
		program,
		{ CityUse::Restaurant, core | commercial, 90, false, 2, true, false },
		std::clamp(people / 900u, 1u, 6u)
	);
	impl_city_want_many(
		program,
		{ CityUse::Cafe, core | commercial, 60, false, 2, true, false },
		std::clamp(people / 400u, 2u, 10u)
	);
	impl_city_want_many(
		program,
		{ CityUse::GamesHall, commercial, 200, false, 1, false, false },
		std::clamp(people / 1500u, 1u, 3u)
	);
	impl_city_want_many(
		program,
		{ CityUse::CornerStore, residential, 140, false, 0, true, false },
		people / 600u
	);

	// -- everything else by its zone
	for (usize index = 0u; index < lots.size(); ++index) {
		if (program.removed[index] || program.placed[index]) { continue; }
		CityUse const use = impl_city_default_use(program, index);
		program.placed[index] = impl_city_placement(
			use,
			impl_city_name_next(program, use)
		);
	}

	// -- shops and bars below some of the flats, newsstands before offices
	u32 const newsstands = people / 150u;
	u32 standing = 0u;
	for (usize index = 0u; index < lots.size(); ++index) {
		if (program.removed[index]) { continue; }
		CityPlacement & placement = *program.placed[index];
		u64 const roll = hash_u64_combine(info.seed ^ 0x9e0du, index) % 100u;
		bool const flats = (
			placement.use == CityUse::Apartments
			|| placement.use == CityUse::ResidentialTower
		);
		if (flats && lots[index].zone != CityZone::Commercial && roll < 30u) {
			CityUse const below = (
				roll < 8u ? CityUse::Tavern
				: roll < 17u ? CityUse::Cafe
				: roll < 22u ? CityUse::Restaurant
				: CityUse::CornerStore
			);
			placement.groundUse = below;
			placement.groundName = impl_city_name_next(program, below);
		}
		bool const stand = (
			placement.use == CityUse::OfficeTower
			|| placement.use == CityUse::Office
			|| placement.use == CityUse::Square
		);
		if (stand && standing < newsstands && roll % 2u == 0u) {
			placement.newsstand = true;
			placement.newsstandName = std::format("newsstand {}", standing + 1u);
			standing += 1u;
		}
	}

	// -- only the lots still standing
	std::vector<CityLot> kept {};
	std::vector<CityPlacement> placements {};
	for (usize index = 0u; index < lots.size(); ++index) {
		if (program.removed[index]) { continue; }
		kept.emplace_back(lots[index]);
		placements.emplace_back(*program.placed[index]);
	}
	lots = kept;
	return placements;
}
