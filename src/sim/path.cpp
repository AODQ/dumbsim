#include <sim/path.hpp>

#include <core/core-macros.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// what a search knows of a tile
struct ImplPathTile {
	// the search that last reached it, anything else is left over from that
	u32 search;
	// lowest known cost from the start
	u32 cost;
	// tile the lowest cost path arrived from
	u32 parent;
};

struct ImplPathOpenNode {
	// estimated total cost through this node
	u32 cost;
	// estimated cost left from it
	u32 left;
	// tile index
	u32 index;
};

// a zone reachable in a world search
struct ImplWorldPathZone {
	csim::Zone zone;
	u32v2 dim;
	// index of the zone's first tile within the search
	u32 firstTile;
	// links to cross to the destination's zone
	u32 hops;
	// box around the destination, or the links that lead closer to it
	i32bbox2 ahead;
	// the least left to go once through those links
	u32 beyond;
};

// a link crossable in a world search, by indices of zones
struct ImplWorldPathLink {
	u32 from;
	u32 to;
	i32v2 position;
	i32v2 targetPosition;
};

// what a world search knows of a tile, as bits
static constexpr u8 skImplWorldPathTilePassable = 1u << 0u;
static constexpr u8 skImplWorldPathTileLink = 1u << 1u;
// set once it is known whether the tile is passable
static constexpr u8 skImplWorldPathTileChecked = 1u << 2u;
static constexpr u8 skImplWorldPathTileRoad = 1u << 3u;
// someone's lawn
static constexpr u8 skImplWorldPathTileLawn = 1u << 4u;
// a door, passable or not depending on who asks
static constexpr u8 skImplWorldPathTileDoor = 1u << 7u;

static constexpr u32 skImplPathUnreachable = UINT32_MAX;

// a step to a neighbouring tile
struct ImplPathStep {
	i32v2 direction;
	u32 cost;
};

static constexpr std::array<ImplPathStep, 8> skImplPathSteps {{
	{ { 1, 0 }, csim::skPathCostStraight },
	{ { -1, 0 }, csim::skPathCostStraight },
	{ { 0, 1 }, csim::skPathCostStraight },
	{ { 0, -1 }, csim::skPathCostStraight },
	{ { 1, 1 }, csim::skPathCostDiagonal },
	{ { 1, -1 }, csim::skPathCostDiagonal },
	{ { -1, 1 }, csim::skPathCostDiagonal },
	{ { -1, -1 }, csim::skPathCostDiagonal },
}};

struct ImplPathScratchData {
	// what is known of each tile, by index
	std::vector<ImplPathTile> tiles;
	// the search in progress, counted from one
	u32 search;
	// binary min-heap of tiles to visit
	std::vector<ImplPathOpenNode> open;
	std::vector<i32v2> steps;

	// -- world search
	std::vector<ImplWorldPathZone> worldZones;
	// the zones version everything known of the world was gathered at
	u64 worldVersion;
	// index of each zone, by its id
	std::unordered_map<u64, u32> worldZoneIndices;
	std::vector<ImplWorldPathLink> worldLinks;
	// bits of every zone's tiles, one zone after another
	std::vector<u8> worldTiles;
	std::vector<csim::ZonePosition> worldSteps;
};

static constexpr u32 skImplPathScratchMaxCount = 1024u;

using ImplPathScratchPool = // (
	srat::HandlePool<csim::PathScratch, ImplPathScratchData>
; // )

static
auto impl_path_scratch_pool() -> ImplPathScratchPool &
{
	static ImplPathScratchPool sPool = (
		ImplPathScratchPool::create(skImplPathScratchMaxCount, "path-scratch")
	);
	return sPool;
}

static
auto impl_path_scratch_data(
	csim::PathScratch const scratch
) -> ImplPathScratchData &
{
	ImplPathScratchData * const data = impl_path_scratch_pool().get(scratch);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// returns the cheapest possible cost between two positions, ignoring walls
static
auto impl_path_estimate(i32v2 const src, i32v2 const dst) -> u32
{
	// -- octile distance
	u32 const dx = static_cast<u32>(i32_abs(dst.x - src.x));
	u32 const dy = static_cast<u32>(i32_abs(dst.y - src.y));
	u32 const straight = u32_max(dx, dy) - u32_min(dx, dy);
	u32 const diagonal = u32_min(dx, dy);
	return (
		straight * csim::skPathCostStraight
		+ diagonal * csim::skPathCostDiagonal
	);
}

// returns the estimated cost left, twice what it would be in the open, so that
//   searches head for the end at the price of slightly longer paths
static
auto impl_path_left(i32v2 const src, i32v2 const dst) -> u32
{
	u32 const estimate = impl_path_estimate(src, dst);
	return estimate * 2u;
}

// returns the extra cost of stepping onto the tile for someone minding the
//   crowd, when another person they can see stands on it
static
auto impl_path_crowd_cost(
	csim::PathCrowd const & crowd,
	csim::Zone const zone,
	i32v2 const position
) -> u32
{
	if (crowd.zone.id == 0u || crowd.zone.id != zone.id) { return 0u; }
	i32v2 const apart = position - crowd.viewer;
	bool const near = (
		i32_abs(apart.x) <= crowd.radius && i32_abs(apart.y) <= crowd.radius
	);
	if (!near) { return 0u; }
	csim::Occupant const occupant = csim::zone_occupant(zone, position);
	bool const someone = (
		occupant != csim::skOccupantSentinel && occupant != crowd.self
	);
	return someone ? csim::skPathCostCrowd : 0u;
}

// returns true if `a` should be visited after `b`
static
auto impl_path_open_node_after(
	ImplPathOpenNode const & a,
	ImplPathOpenNode const & b
) -> bool
{
	// among equals, whichever is closest to the end
	if (a.cost != b.cost) { return a.cost > b.cost; }
	if (a.left != b.left) { return a.left > b.left; }
	return a.index > b.index;
}

static
auto impl_path_open_push(
	std::vector<ImplPathOpenNode> & open,
	ImplPathOpenNode const node
) -> void
{
	open.emplace_back(node);
	std::push_heap(open.begin(), open.end(), impl_path_open_node_after);
}

static
auto impl_path_open_pop(
	std::vector<ImplPathOpenNode> & open
) -> ImplPathOpenNode
{
	std::pop_heap(open.begin(), open.end(), impl_path_open_node_after);
	ImplPathOpenNode const node = open.back();
	open.pop_back();
	return node;
}

// starts a search over the number of tiles, with none of them reached
static
auto impl_path_search_begin(
	ImplPathScratchData & scratch,
	usize const tileCount
) -> void
{
	scratch.open.clear();
	if (scratch.tiles.size() < tileCount) {
		scratch.tiles.resize(tileCount, ImplPathTile {});
	}

	// -- start over once out of numbers
	if (scratch.search == UINT32_MAX) {
		scratch.search = 0u;
		std::ranges::fill(scratch.tiles, ImplPathTile {});
	}
	scratch.search += 1u;
}

// returns the lowest known cost of the tile, skImplPathUnreachable when it
//   hasn't been reached
static
auto impl_path_cost(
	ImplPathScratchData const & scratch,
	u32 const index
) -> u32
{
	ImplPathTile const & tile = scratch.tiles[index];
	return tile.search == scratch.search ? tile.cost : skImplPathUnreachable;
}

// -----------------------------------------------------------------------------
// -- path scratch
// -----------------------------------------------------------------------------

auto csim::path_scratch_create(
	std::source_location const loc
) -> PathScratch
{
	return impl_path_scratch_pool().allocate(ImplPathScratchData {}, loc);
}

auto csim::path_scratch_destroy(PathScratch const scratch) -> void
{
	impl_path_scratch_pool().free(scratch);
}

auto csim::path_scratch_worker(u32 const worker) -> PathScratch
{
	SRAT_ASSERT(worker < skPathScratchWorkerMax);
	// -- every worker's path scratch, made once and freed at exit, before the
	//   pool they come from, which was made first
	struct Scratches {
		srat::array<PathScratch, skPathScratchWorkerMax> scratches {};

		Scratches()
		{
			for (PathScratch & scratch : scratches) {
				scratch = path_scratch_create();
			}
		}

		~Scratches()
		{
			for (PathScratch const scratch : scratches) {
				path_scratch_destroy(scratch);
			}
		}

		Scratches(Scratches const &) = delete;
		auto operator=(Scratches const &) -> Scratches & = delete;
	};
	static Scratches const sScratches {};
	return sScratches.scratches[worker];
}

// -----------------------------------------------------------------------------
// -- zone path
// -----------------------------------------------------------------------------

auto csim::zone_path_find(
	ZonePathFindInfo const & info
) -> srat::slice<i32v2 const>
{
	ImplPathScratchData & scratch = impl_path_scratch_data(info.scratch);
	scratch.steps.clear();

	// -- reject trivial and unreachable requests
	if (info.src == info.dst) { return {}; }
	if (!zone_contains(info.zone, info.src)) { return {}; }
	if (!tile_passable(zone_tile(info.zone, info.dst))) { return {}; }

	// -- reset scratch to the zone's size
	u32v2 const dim = zone_dim(info.zone);
	u32 const tileCount = dim.x * dim.y;
	impl_path_search_begin(scratch, tileCount);

	// -- helpers
	auto const tileIndex = [dim](i32v2 const position) {
		u32 const x = static_cast<u32>(position.x);
		u32 const y = static_cast<u32>(position.y);
		return y * dim.x + x;
	};
	auto const tilePosition = [dim](u32 const index) {
		return i32v2 {
			static_cast<i32>(index % dim.x),
			static_cast<i32>(index / dim.x),
		};
	};

	// -- search setup
	u32 const start = tileIndex(info.src);
	u32 const goal = tileIndex(info.dst);
	scratch.tiles[start] = {
		.search = scratch.search,
		.cost = 0u,
		.parent = skImplPathUnreachable,
	};

	// -- push the start tile onto the open list
	impl_path_open_push(
		scratch.open,
		ImplPathOpenNode {
			.cost = impl_path_left(info.src, info.dst),
			.left = impl_path_left(info.src, info.dst),
			.index = start,
		}
	);

	// -- which neighbouring tiles can be walked on
	srat::slice<Tile const> const tiles = zone_tiles(info.zone);
	i32v2 const extent { static_cast<i32>(dim.x), static_cast<i32>(dim.y) };
	auto const passable = [&](i32v2 const position) {
		bool const inside = (
			position.x >= 0 && position.x < extent.x
			&& position.y >= 0 && position.y < extent.y
		);
		if (!inside) { return false; }
		Tile const & tile = tiles[tileIndex(position)];
		if (!tile_passable(tile)) { return false; }
		bool const filtered = (
			tile.kind == TileKind::Door && info.doors.open != nullptr
		);
		return (
			!filtered
			|| info.doors.open(info.doors.context, info.zone, position)
		);
	};

	// -- main search loop, until the goal or the budget is reached
	u32 visits = 0u;
	while (!scratch.open.empty()) {
		ImplPathOpenNode const node = impl_path_open_pop(scratch.open);
		if (node.index == goal) { break; }
		visits += 1u;
		if (info.visitMax != 0u && visits > info.visitMax) { return {}; }
		i32v2 const position = tilePosition(node.index);
		u32 const cost = impl_path_cost(scratch, node.index);
		// -- skip entries superseded by a cheaper route
		if (node.cost - node.left > cost) {
			continue;
		}
		// -- check all 8 possible steps from this tile
		for (ImplPathStep const & step : skImplPathSteps) {
			// a diagonal step also needs the tiles on both sides of it
			i32v2 const direction = step.direction;
			bool const diagonal = direction.x != 0 && direction.y != 0;
			bool const open = (
				passable(position + direction)
				&& (
					!diagonal
					|| (
						passable(position + i32v2 { direction.x, 0 })
						&& passable(position + i32v2 { 0, direction.y })
					)
				)
			);
			if (!open) { continue; }
			i32v2 const next = position + step.direction;
			u32 const nextIndex = tileIndex(next);
			bool const road = tile_road(tiles[nextIndex]);
			bool const lawn = (
				!info.trespass
				&& tiles[nextIndex].material == TileMaterial::Lawn
			);
			u32 const scale = (
				road ? skPathCostRoadScale
				: lawn ? skPathCostLawnScale
				: 1u
			);
			u32 const nextCost = (
				cost + step.cost * scale
				+ impl_path_crowd_cost(info.crowd, info.zone, next)
			);
			if (nextCost >= impl_path_cost(scratch, nextIndex)) { continue; }
			// -- update scratch with cheaper found path to this tile
			scratch.tiles[nextIndex] = {
				.search = scratch.search,
				.cost = nextCost,
				.parent = node.index,
			};
			u32 const left = impl_path_left(next, info.dst);
			impl_path_open_push(
				scratch.open,
				ImplPathOpenNode {
					.cost = nextCost + left,
					.left = left,
					.index = nextIndex,
				}
			);
		}
	}

	// -- walk back from the goal to build the steps
	if (impl_path_cost(scratch, goal) == skImplPathUnreachable) { return {}; }
	for (u32 index = goal; index != start; index = scratch.tiles[index].parent) {
		scratch.steps.emplace_back(tilePosition(index));
	}
	std::reverse(scratch.steps.begin(), scratch.steps.end());
	return { scratch.steps.data(), scratch.steps.size() };
}

// -----------------------------------------------------------------------------
// -- world path
// -----------------------------------------------------------------------------

// returns the world search's record of the zone, adding it if new
static
auto impl_world_path_zone_index(
	ImplPathScratchData & scratch,
	csim::Zone const zone
) -> u32
{
	// -- already known
	std::vector<ImplWorldPathZone> & zones = scratch.worldZones;
	auto const [known, isNew] = (
		scratch.worldZoneIndices.try_emplace(
			zone.id,
			static_cast<u32>(zones.size())
		)
	);
	if (!isNew) { return known->second; }

	// -- add its tiles after those of the zones before it
	u32v2 const dim = csim::zone_dim(zone);
	u32 const firstTile = static_cast<u32>(scratch.worldTiles.size());
	zones.emplace_back(
		ImplWorldPathZone {
			.zone = zone,
			.dim = dim,
			.firstTile = firstTile,
			.hops = skImplPathUnreachable,
			.ahead = {},
			.beyond = 0u,
		}
	);
	scratch.worldTiles.resize(firstTile + dim.x * dim.y, u8 { 0u });
	return static_cast<u32>(zones.size() - 1u);
}

// returns the index of the zone's tile within the world search
static
auto impl_world_path_tile_index(
	ImplWorldPathZone const & zone,
	i32v2 const position
) -> u32
{
	u32 const x = static_cast<u32>(position.x);
	u32 const y = static_cast<u32>(position.y);
	return zone.firstTile + y * zone.dim.x + x;
}

// returns the zone the tile within the world search is in
static
auto impl_world_path_tile_zone(
	ImplPathScratchData const & scratch,
	u32 const index
) -> ImplWorldPathZone const &
{
	// -- last zone starting at or before the tile
	std::vector<ImplWorldPathZone> const & zones = scratch.worldZones;
	auto const after = (
		std::ranges::upper_bound(
			zones,
			index,
			{},
			&ImplWorldPathZone::firstTile
		)
	);
	return *(after - 1);
}

// returns where the tile within the world search is
static
auto impl_world_path_tile_position(
	ImplPathScratchData const & scratch,
	u32 const index
) -> csim::ZonePosition
{
	ImplWorldPathZone const & zone = impl_world_path_tile_zone(scratch, index);
	u32 const local = index - zone.firstTile;
	return csim::ZonePosition {
		.zone = zone.zone,
		.position = {
			static_cast<i32>(local % zone.dim.x),
			static_cast<i32>(local / zone.dim.x),
		},
	};
}

// returns the estimated cost left from the position in the zone: to the links
//   leading on, and the least it takes from there
static
auto impl_world_path_zone_left(
	ImplWorldPathZone const & zone,
	i32v2 const position
) -> u32
{
	i32v2 const ahead {
		std::clamp(position.x, zone.ahead.min.x, zone.ahead.max.x),
		std::clamp(position.y, zone.ahead.min.y, zone.ahead.max.y),
	};
	u32 const beyond = (
		zone.beyond == skImplPathUnreachable ? 0u : zone.beyond
	);
	return impl_path_left(position, ahead) + beyond;
}

// gathers every zone that can be reached, and how many links each is from the
//   destination's zone, returns false if it can't be reached
static
auto impl_world_path_zones_gather(
	csim::WorldPathFindInfo const & info,
	ImplPathScratchData & scratch
) -> bool
{
	// -- keep what earlier searches found, as long as it still holds
	std::vector<ImplWorldPathZone> & zones = scratch.worldZones;
	if (scratch.worldVersion != csim::zones_version()) {
		scratch.worldVersion = csim::zones_version();
		zones.clear();
		scratch.worldZoneIndices.clear();
		scratch.worldLinks.clear();
		scratch.worldTiles.clear();
	}

	// -- every zone reachable from the start, unless known already
	u32 const known = static_cast<u32>(zones.size());
	u32 const start = impl_world_path_zone_index(scratch, info.src.zone);
	for (u32 index = known; index < zones.size(); ++index) {
		csim::Zone const zone = zones[index].zone;
		for (csim::ZoneLink const & link : csim::zone_links(zone)) {
			if (!csim::zone_link_passable(link)) { continue; }
			if (!csim::zone_valid(link.target)) { continue; }
			u32 const target = impl_world_path_zone_index(scratch, link.target);
			scratch.worldLinks.emplace_back(
				ImplWorldPathLink {
					.from = index,
					.to = target,
					.position = link.position,
					.targetPosition = link.targetPosition,
				}
			);
			scratch.worldTiles[
				impl_world_path_tile_index(zones[index], link.position)
			] |= skImplWorldPathTileLink;
		}
	}

	// -- links between each zone and the destination's
	for (ImplWorldPathZone & zone : zones) {
		bool const end = zone.zone.id == info.dst.zone.id;
		zone.hops = end ? 0u : skImplPathUnreachable;
	}
	for (bool changed = true; changed;) {
		changed = false;
		for (ImplWorldPathLink const & link : scratch.worldLinks) {
			u32 const hops = zones[link.to].hops;
			if (hops == skImplPathUnreachable) { continue; }
			if (hops + 1u >= zones[link.from].hops) { continue; }
			zones[link.from].hops = hops + 1u;
			changed = true;
		}
	}

	// -- tiles to head for in each zone
	// an empty box, grown by every link that leads closer
	for (ImplWorldPathZone & zone : zones) {
		i32v2 const dst = info.dst.position;
		zone.ahead = {
			{ INT32_MAX, INT32_MAX },
			{ INT32_MIN, INT32_MIN },
		};
		if (zone.hops == 0u) { zone.ahead = { dst, dst }; }
	}
	for (ImplWorldPathLink const & link : scratch.worldLinks) {
		ImplWorldPathZone & zone = zones[link.from];
		if (zones[link.to].hops >= zone.hops) { continue; }
		i32v2 const at = link.position;
		i32bbox2 const box = zone.ahead;
		zone.ahead = {
			{ std::min(box.min.x, at.x), std::min(box.min.y, at.y) },
			{ std::max(box.max.x, at.x), std::max(box.max.y, at.y) },
		};
	}
	// -- the least left to go past those links, nearest zones first
	for (ImplWorldPathZone & zone : zones) {
		zone.beyond = zone.hops == 0u ? 0u : skImplPathUnreachable;
	}
	for (bool changed = true; changed;) {
		changed = false;
		for (ImplWorldPathLink const & link : scratch.worldLinks) {
			ImplWorldPathZone const & next = zones[link.to];
			ImplWorldPathZone & zone = zones[link.from];
			bool const closer = (
				next.hops != skImplPathUnreachable && next.hops < zone.hops
				&& next.beyond != skImplPathUnreachable
			);
			if (!closer) { continue; }
			u32 const beyond = (
				csim::skPathCostLink
				+ impl_world_path_zone_left(next, link.targetPosition)
			);
			if (beyond >= zone.beyond) { continue; }
			zone.beyond = beyond;
			changed = true;
		}
	}
	return zones[start].hops != skImplPathUnreachable;
}

// searches tile by tile over every reachable zone, returns the index of the
//   destination's tile or skImplPathUnreachable
static
auto impl_world_path_search(
	csim::WorldPathFindInfo const & info,
	ImplPathScratchData & scratch
) -> u32
{
	// -- zones, and scratch to fit them
	if (!impl_world_path_zones_gather(info, scratch)) {
		return skImplPathUnreachable;
	}
	std::vector<ImplWorldPathZone> const & zones = scratch.worldZones;
	impl_path_search_begin(scratch, scratch.worldTiles.size());

	// -- helpers
	auto const estimate = [](
		ImplWorldPathZone const & zone,
		i32v2 const position
	) {
		return impl_world_path_zone_left(zone, position);
	};
	auto const relax = [&](
		ImplWorldPathZone const & zone,
		i32v2 const position,
		u32 const parent,
		u32 const cost
	) {
		u32 const index = impl_world_path_tile_index(zone, position);
		if (cost >= impl_path_cost(scratch, index)) { return; }
		scratch.tiles[index] = {
			.search = scratch.search,
			.cost = cost,
			.parent = parent,
		};
		u32 const left = estimate(zone, position);
		impl_path_open_push(
			scratch.open,
			ImplPathOpenNode {
				.cost = cost + left,
				.left = left,
				.index = index,
			}
		);
	};

	// -- search from the start
	u32 const goalZone = impl_world_path_zone_index(scratch, info.dst.zone);
	u32 const goal = (
		impl_world_path_tile_index(zones[goalZone], info.dst.position)
	);
	u32 const startZone = impl_world_path_zone_index(scratch, info.src.zone);
	relax(zones[startZone], info.src.position, skImplPathUnreachable, 0u);
	u32 visits = 0u;
	while (!scratch.open.empty()) {
		ImplPathOpenNode const node = impl_path_open_pop(scratch.open);
		if (node.index == goal) { return goal; }
		visits += 1u;
		if (info.visitMax != 0u && visits > info.visitMax) {
			return skImplPathUnreachable;
		}

		// -- skip entries superseded by a cheaper route
		csim::ZonePosition const at = (
			impl_world_path_tile_position(scratch, node.index)
		);
		ImplWorldPathZone const & zone = (
			impl_world_path_tile_zone(scratch, node.index)
		);
		u32 const cost = impl_path_cost(scratch, node.index);
		if (node.cost - node.left > cost) { continue; }

		// -- walk to the tiles around
		auto const passable = [&](i32v2 const direction) {
			i32v2 const position = at.position + direction;
			bool const inside = (
				position.x >= 0 && position.x < static_cast<i32>(zone.dim.x)
				&& position.y >= 0 && position.y < static_cast<i32>(zone.dim.y)
			);
			if (!inside) { return false; }
			u32 const index = impl_world_path_tile_index(zone, position);
			u8 & tile = scratch.worldTiles[index];
			if ((tile & skImplWorldPathTileChecked) == 0u) {
				tile |= skImplWorldPathTileChecked;
				csim::Tile const data = csim::zone_tile(at.zone, position);
				if (csim::tile_passable(data)) {
					tile |= skImplWorldPathTilePassable;
				}
				if (data.kind == csim::TileKind::Door) {
					tile |= skImplWorldPathTileDoor;
				}
				if (csim::tile_road(data)) { tile |= skImplWorldPathTileRoad; }
				if (data.material == csim::TileMaterial::Lawn) {
					tile |= skImplWorldPathTileLawn;
				}
			}

			// doors depend on who asks, so they are never kept
			bool const shut = (
				(tile & skImplWorldPathTileDoor) != 0u
				&& info.doors.open != nullptr
				&& !info.doors.open(info.doors.context, at.zone, position)
			);
			return (tile & skImplWorldPathTilePassable) != 0u && !shut;
		};
		for (ImplPathStep const & step : skImplPathSteps) {
			i32v2 const direction = step.direction;
			bool const open = (
				passable(direction)
				&& (direction.x == 0 || passable({ direction.x, 0 }))
				&& (direction.y == 0 || passable({ 0, direction.y }))
			);
			if (!open) { continue; }
			i32v2 const next = at.position + direction;
			u32 const index = impl_world_path_tile_index(zone, next);
			u8 const bits = scratch.worldTiles[index];
			bool const road = (bits & skImplWorldPathTileRoad) != 0u;
			bool const lawn = (
				!info.trespass && (bits & skImplWorldPathTileLawn) != 0u
			);
			u32 const scale = (
				road ? csim::skPathCostRoadScale
				: lawn ? csim::skPathCostLawnScale
				: 1u
			);
			u32 const crowd = impl_path_crowd_cost(info.crowd, at.zone, next);
			relax(zone, next, node.index, cost + step.cost * scale + crowd);
		}

		// -- cross the links here
		if ((scratch.worldTiles[node.index] & skImplWorldPathTileLink) == 0u) {
			continue;
		}
		for (csim::ZoneLink const & link : csim::zone_links(at.zone)) {
			if (link.position != at.position) { continue; }
			if (!csim::zone_link_passable(link)) { continue; }
			if (!csim::zone_valid(link.target)) { continue; }
			ImplWorldPathZone const & target = (
				zones[impl_world_path_zone_index(scratch, link.target)]
			);
			if (target.hops == skImplPathUnreachable) { continue; }
			relax(
				target,
				link.targetPosition,
				node.index,
				cost + csim::skPathCostLink
			);
		}
	}
	return skImplPathUnreachable;
}

auto csim::world_path_find(
	WorldPathFindInfo const & info
) -> srat::slice<ZonePosition const>
{
	// -- reject trivial and unreachable requests
	ImplPathScratchData & scratch = impl_path_scratch_data(info.scratch);
	scratch.worldSteps.clear();
	if (info.src == info.dst) { return {}; }
	if (!zone_contains(info.src.zone, info.src.position)) { return {}; }
	if (!tile_passable(zone_tile(info.dst.zone, info.dst.position))) {
		return {};
	}

	// -- within a single zone, try walking directly first
	if (info.src.zone.id == info.dst.zone.id) {
		srat::slice<i32v2 const> const walk = zone_path_find(
			ZonePathFindInfo {
				.zone = info.src.zone,
				.src = info.src.position,
				.dst = info.dst.position,
				.scratch = info.scratch,
				.doors = info.doors,
				.trespass = info.trespass,
				.crowd = info.crowd,
				.visitMax = info.visitMax,
			}
		);
		for (i32v2 const position : walk) {
			scratch.worldSteps.emplace_back(
				ZonePosition { .zone = info.src.zone, .position = position }
			);
		}
		if (!scratch.worldSteps.empty()) {
			return { scratch.worldSteps.data(), scratch.worldSteps.size() };
		}
	}

	// -- search across zone links
	u32 const goal = impl_world_path_search(info, scratch);
	if (goal == skImplPathUnreachable) { return {}; }

	// -- walk back from the destination to build the steps
	for (
		u32 index = goal;
		scratch.tiles[index].parent != skImplPathUnreachable;
		index = scratch.tiles[index].parent
	) {
		scratch.worldSteps.emplace_back(
			impl_world_path_tile_position(scratch, index)
		);
	}
	std::ranges::reverse(scratch.worldSteps);
	return { scratch.worldSteps.data(), scratch.worldSteps.size() };
}

// cost of changing floor, for the walk to the stairs and the climb
static constexpr u32 skImplPathLevelCost = 150u;

auto csim::path_walk_estimate(
	ZonePosition const & from,
	ZonePosition const & to
) -> u32
{
	// -- in world space, as floors lie over each other
	u32 const walk = impl_path_estimate(
		zone_local_to_world(from.zone, from.position),
		zone_local_to_world(to.zone, to.position)
	);
	i32 const levels = zone_level(to.zone) - zone_level(from.zone);
	u32 const climb = static_cast<u32>(levels < 0 ? -levels : levels);
	return walk + climb * skImplPathLevelCost;
}

auto csim::path_steps_cost(PathStepsCostInfo const & info) -> u32
{
	u32 total = 0u;
	ZonePosition from = info.src;
	for (ZonePosition const & to : info.steps) {
		if (to.zone.id != from.zone.id) {
			total += skPathCostLink;
			from = to;
			continue;
		}
		bool const diagonal = (
			to.position.x != from.position.x && to.position.y != from.position.y
		);
		Tile const tile = zone_tile(to.zone, to.position);
		bool const lawn = (
			!info.trespass && tile.material == TileMaterial::Lawn
		);
		u32 const scale = (
			tile_road(tile) ? skPathCostRoadScale
			: lawn ? skPathCostLawnScale
			: 1u
		);
		u32 const step = diagonal ? skPathCostDiagonal : skPathCostStraight;
		total += (
			step * scale
			+ impl_path_crowd_cost(info.crowd, to.zone, to.position)
		);
		from = to;
	}
	return total;
}
