#include <sim/path.hpp>

#include <core/core-macros.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <array>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplPathOpenNode {
	// estimated total cost through this node
	u32 cost;
	// tile index for zone searches, state index for world searches
	u32 index;
};

// a position reached during a world search
struct ImplWorldPathState {
	csim::ZonePosition position;
	// lowest known cost from the start
	u32 cost;
	// state the lowest cost path arrived from
	u32 parent;
	// link crossed to arrive here, only valid if `viaLink`
	csim::ZoneLink link;
	bool viaLink;
};

struct ImplPathScratchData {
	// -- zone search
	// lowest known cost from the start, indexed by tile
	std::vector<u32> costs;
	// tile the lowest cost path arrived from, indexed by tile
	std::vector<u32> parents;
	// binary min-heap of tiles to visit
	std::vector<ImplPathOpenNode> open;
	std::vector<i32v2> steps;

	// -- world search
	std::vector<ImplWorldPathState> worldStates;
	// binary min-heap of states to visit
	std::vector<ImplPathOpenNode> worldOpen;
	// states from the start to the destination
	std::vector<u32> worldChain;
	std::vector<csim::ZonePosition> worldSteps;
};

static constexpr u32 skImplPathUnreachable = UINT32_MAX;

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

// returns true if `a` should be visited after `b`
static
auto impl_path_open_node_after(
	ImplPathOpenNode const & a,
	ImplPathOpenNode const & b
) -> bool
{
	if (a.cost != b.cost) { return a.cost > b.cost; }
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

// returns true if a one-tile step in `direction` from `position` is passable
static
auto impl_path_can_step(
	csim::Zone const zone,
	i32v2 const position,
	i32v2 const direction
) -> bool
{
	// -- check the destination tile is passable
	if (!csim::tile_passable(csim::zone_tile(zone, position + direction))) {
		return false;
	}
	// -- diagonal steps only allowed when both adjacent straight steps are
	bool const isDiagonal = direction.x != 0 && direction.y != 0;
	if (!isDiagonal) { return true; }
	i32v2 const sideX = position + i32v2 { direction.x, 0 };
	i32v2 const sideY = position + i32v2 { 0, direction.y };
	return (
		csim::tile_passable(csim::zone_tile(zone, sideX))
		&& csim::tile_passable(csim::zone_tile(zone, sideY))
	);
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
	// -- REVIEW create every worker's scratch once
	// REVIEW static initialization is thread safe, so workers may race here
	using Scratches = srat::array<PathScratch, skPathScratchWorkerMax>;
	static Scratches const sScratches = InlineExpr {
		Scratches scratches {};
		for (PathScratch & scratch : scratches) {
			scratch = path_scratch_create();
		}
		return scratches;
	};
	return sScratches[worker];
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
	u32 constexpr unvisited = UINT32_MAX;
	scratch.costs.assign(tileCount, unvisited);
	scratch.parents.assign(tileCount, unvisited);
	scratch.open.clear();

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
	struct Step { i32v2 direction; u32 cost; };
	static constexpr std::array<Step, 8> skSteps {{
		{ { 1, 0 }, skPathCostStraight },
		{ { -1, 0 }, skPathCostStraight },
		{ { 0, 1 }, skPathCostStraight },
		{ { 0, -1 }, skPathCostStraight },
		{ { 1, 1 }, skPathCostDiagonal },
		{ { 1, -1 }, skPathCostDiagonal },
		{ { -1, 1 }, skPathCostDiagonal },
		{ { -1, -1 }, skPathCostDiagonal },
	}};

	u32 const start = tileIndex(info.src);
	u32 const goal = tileIndex(info.dst);
	scratch.costs[start] = 0u;

	// -- push the start tile onto the open list
	impl_path_open_push(
		scratch.open,
		ImplPathOpenNode {
			.cost = impl_path_estimate(info.src, info.dst),
			.index = start,
		}
	);

	// -- main search loop
	while (!scratch.open.empty()) {
		ImplPathOpenNode const node = impl_path_open_pop(scratch.open);
		if (node.index == goal) { break; }
		i32v2 const position = tilePosition(node.index);
		u32 const cost = scratch.costs[node.index];
		// -- skip entries superseded by a cheaper route
		if (node.cost - impl_path_estimate(position, info.dst) > cost) {
			continue;
		}
		// -- check all 8 possible steps from this tile
		for (Step const & step : skSteps) {
			if (!impl_path_can_step(info.zone, position, step.direction)) {
				continue;
			}
			i32v2 const next = position + step.direction;
			u32 const nextIndex = tileIndex(next);
			u32 const nextCost = cost + step.cost;
			if (nextCost >= scratch.costs[nextIndex]) { continue; }
			// -- update scratch with cheaper found path to this tile
			scratch.costs[nextIndex] = nextCost;
			scratch.parents[nextIndex] = node.index;
			impl_path_open_push(
				scratch.open,
				ImplPathOpenNode {
					.cost = nextCost + impl_path_estimate(next, info.dst),
					.index = nextIndex,
				}
			);
		}
	}

	// -- walk back from the goal to build the steps
	if (scratch.parents[goal] == unvisited) { return {}; }
	for (u32 index = goal; index != start; index = scratch.parents[index]) {
		scratch.steps.emplace_back(tilePosition(index));
	}
	std::reverse(scratch.steps.begin(), scratch.steps.end());
	return { scratch.steps.data(), scratch.steps.size() };
}

// -----------------------------------------------------------------------------
// -- world path
// -----------------------------------------------------------------------------

// returns the cost to walk between two positions within a zone, or
// skImplPathUnreachable if there is no path
static
auto impl_path_walk_cost(
	csim::Zone const zone,
	i32v2 const src,
	i32v2 const dst,
	csim::PathScratch const scratch
) -> u32
{
	if (src == dst) { return 0u; }
	srat::slice<i32v2 const> const steps = csim::zone_path_find(
		csim::ZonePathFindInfo {
			.zone = zone,
			.src = src,
			.dst = dst,
			.scratch = scratch,
		}
	);
	if (steps.empty()) { return skImplPathUnreachable; }

	// -- sum the cost of every step
	u32 cost = 0u;
	i32v2 previous = src;
	for (i32v2 const step : steps) {
		bool const isDiagonal = step.x != previous.x && step.y != previous.y;
		cost += (
			isDiagonal ? csim::skPathCostDiagonal : csim::skPathCostStraight
		);
		previous = step;
	}
	return cost;
}

// returns the index of the state at the position, adding it if new
static
auto impl_world_path_state_index(
	std::vector<ImplWorldPathState> & states,
	csim::ZonePosition const & position
) -> u32
{
	for (u32 index = 0u; index < states.size(); ++index) {
		if (states[index].position == position) { return index; }
	}
	states.emplace_back(
		ImplWorldPathState {
			.position = position,
			.cost = skImplPathUnreachable,
			.parent = skImplPathUnreachable,
			.link = {},
			.viaLink = false,
		}
	);
	return static_cast<u32>(states.size() - 1u);
}

// searches over every position reachable by crossing zone links, returns
// the destination's state index or skImplPathUnreachable
static
auto impl_world_path_search(
	csim::WorldPathFindInfo const & info,
	ImplPathScratchData & scratch
) -> u32
{
	std::vector<ImplWorldPathState> & states = scratch.worldStates;
	states.clear();
	scratch.worldOpen.clear();

	// -- lowers the cost of reaching a state, recording how it was reached
	auto const relax = [&scratch, &states](
		u32 const index,
		u32 const parent,
		u32 const cost,
		csim::ZoneLink const * const link
	) {
		if (cost >= states[index].cost) { return; }
		states[index].cost = cost;
		states[index].parent = parent;
		states[index].viaLink = link != nullptr;
		if (link != nullptr) { states[index].link = *link; }
		impl_path_open_push(
			scratch.worldOpen,
			ImplPathOpenNode { .cost = cost, .index = index }
		);
	};

	u32 const start = impl_world_path_state_index(states, info.src);
	u32 const goal = impl_world_path_state_index(states, info.dst);
	relax(start, skImplPathUnreachable, 0u, nullptr);

	while (!scratch.worldOpen.empty()) {
		ImplPathOpenNode const node = impl_path_open_pop(scratch.worldOpen);
		if (node.index == goal) { return goal; }
		// -- copied, as adding states may reallocate
		ImplWorldPathState const state = states[node.index];
		if (node.cost > state.cost) { continue; }
		csim::Zone const zone = state.position.zone;

		// -- walk to the destination
		if (zone.id == info.dst.zone.id) {
			u32 const walk = impl_path_walk_cost(
				zone, state.position.position, info.dst.position, info.scratch
			);
			if (walk != skImplPathUnreachable) {
				relax(goal, node.index, state.cost + walk, nullptr);
			}
		}

		// -- walk to and cross every passable link
		for (csim::ZoneLink const & link : csim::zone_links(zone)) {
			if (!csim::zone_link_passable(link)) { continue; }
			if (!csim::zone_valid(link.target)) { continue; }
			u32 const walk = impl_path_walk_cost(
				zone, state.position.position, link.position, info.scratch
			);
			if (walk == skImplPathUnreachable) { continue; }
			u32 const arrival = impl_world_path_state_index(
				states,
				csim::ZonePosition {
					.zone = link.target,
					.position = link.targetPosition,
				}
			);
			u32 const cost = state.cost + walk + csim::skPathCostLink;
			relax(arrival, node.index, cost, &link);
		}
	}
	return skImplPathUnreachable;
}

// appends the steps walking between two positions within a zone
static
auto impl_world_path_append_walk(
	std::vector<csim::ZonePosition> & steps,
	csim::Zone const zone,
	i32v2 const src,
	i32v2 const dst,
	csim::PathScratch const scratch
) -> void
{
	srat::slice<i32v2 const> const walk = csim::zone_path_find(
		csim::ZonePathFindInfo {
			.zone = zone,
			.src = src,
			.dst = dst,
			.scratch = scratch,
		}
	);
	for (i32v2 const position : walk) {
		steps.emplace_back(
			csim::ZonePosition { .zone = zone, .position = position }
		);
	}
}

auto csim::world_path_find(
	WorldPathFindInfo const & info
) -> srat::slice<ZonePosition const>
{
	ImplPathScratchData & scratch = impl_path_scratch_data(info.scratch);
	scratch.worldSteps.clear();
	if (info.src == info.dst) { return {}; }

	// -- within a single zone, try walking directly first
	if (info.src.zone.id == info.dst.zone.id) {
		impl_world_path_append_walk(
			scratch.worldSteps,
			info.src.zone,
			info.src.position,
			info.dst.position,
			info.scratch
		);
		if (!scratch.worldSteps.empty()) {
			return { scratch.worldSteps.data(), scratch.worldSteps.size() };
		}
	}

	// -- search across zone links
	u32 const goal = impl_world_path_search(info, scratch);
	if (goal == skImplPathUnreachable) { return {}; }

	// -- collect the states from the start to the destination
	scratch.worldChain.clear();
	for (
		u32 index = goal;
		index != skImplPathUnreachable;
		index = scratch.worldStates[index].parent
	) {
		scratch.worldChain.emplace_back(index);
	}
	std::reverse(scratch.worldChain.begin(), scratch.worldChain.end());

	// -- walk each leg, crossing a link at the end of every leg but the last
	for (usize leg = 1u; leg < scratch.worldChain.size(); ++leg) {
		ImplWorldPathState const & from = (
			scratch.worldStates[scratch.worldChain[leg - 1u]]
		);
		ImplWorldPathState const & to = (
			scratch.worldStates[scratch.worldChain[leg]]
		);
		i32v2 const walkDst = (
			to.viaLink ? to.link.position : to.position.position
		);
		impl_world_path_append_walk(
			scratch.worldSteps,
			from.position.zone,
			from.position.position,
			walkDst,
			info.scratch
		);
		if (to.viaLink) { scratch.worldSteps.emplace_back(to.position); }
	}
	return { scratch.worldSteps.data(), scratch.worldSteps.size() };
}
