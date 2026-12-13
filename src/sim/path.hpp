#pragma once

#include <sim/zone.hpp>

#include <srat/core-array.hpp>
#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <source_location>

// -----------------------------------------------------------------------------
// -- path scratch
// -----------------------------------------------------------------------------

namespace csim
{
	// working memory for path searches, only usable by one thread at a time
	struct PathScratch { u64 id; };

	[[nodiscard]]
	auto path_scratch_create(
		std::source_location loc = std::source_location::current()
	) -> PathScratch;

	auto path_scratch_destroy(PathScratch const scratch) -> void;

	// workers at or above this have no path scratch
	static constexpr u32 skPathScratchWorkerMax = 64u;

	// returns the path scratch of a worker, only usable by that worker
	[[nodiscard]]
	auto path_scratch_worker(u32 const worker) -> PathScratch;
}

// -----------------------------------------------------------------------------
// -- zone path
// -----------------------------------------------------------------------------

namespace csim
{
	// cost of a straight step
	static constexpr u32 skPathCostStraight = 10u;
	// cost of a diagonal step
	static constexpr u32 skPathCostDiagonal = 14u;

	// how much more a step onto the road costs, away from crosswalks
	static constexpr u32 skPathCostRoadScale = 50u;

	// how much more a step onto someone's lawn costs, unless trespassing
	static constexpr u32 skPathCostLawnScale = 8u;

	// how much more a step onto a tile someone stands on costs, in searches
	//   that mind the crowd: about the wait each person ahead in a line adds,
	//   set where people in the city spent the least time queued for the
	//   fewest swapped routes
	static constexpr u32 skPathCostCrowd = 45u;

	// the people a walker can see, which a search minding them goes around
	struct PathCrowd {
		// zone the walker is in, only people in it count, none when zero
		Zone zone { 0u };
		// where the walker stands
		i32v2 viewer {};
		// how far from the walker people still count, in tiles
		i32 radius { 0 };
		// the walker, who is never in their own way
		Occupant self { skOccupantSentinel };
	};

	// which doors may be walked through, every one of them when unset
	struct PathDoorFilter {
		auto (*open)(
			void const * context,
			Zone const zone,
			i32v2 const position
		) -> bool { nullptr };
		void const * context { nullptr };
	};

	struct ZonePathFindInfo {
		Zone zone;
		i32v2 src;
		i32v2 dst;
		PathScratch scratch;
		PathDoorFilter doors {};
		// cuts across lawns as if they were anywhere else
		bool trespass { false };
		PathCrowd crowd {};
		// most tiles the search visits before it gives up as if there were no
		//   way, none when zero
		u32 visitMax { 0u };
	};

	// returns the steps to travel from `src` to `dst` within a single zone
	// returns an empty slice if the destination can not be reached
	// the result is invalidated if the scratch is used again
	[[nodiscard]]
	auto zone_path_find(
		ZonePathFindInfo const & info
	) -> srat::slice<i32v2 const>;
}

// -----------------------------------------------------------------------------
// -- world path
// -----------------------------------------------------------------------------

namespace csim
{
	// cost of crossing a zone link
	static constexpr u32 skPathCostLink = 10u;

	// a tile position within a zone
	struct ZonePosition {
		Zone zone;
		i32v2 position;

		auto operator==(ZonePosition const & o) const -> bool
		{
			return zone.id == o.zone.id && position == o.position;
		}
	};

	// returns about what walking between the positions costs, on any floor,
	//   as if nothing were in the way
	[[nodiscard]]
	auto path_walk_estimate(
		ZonePosition const & from,
		ZonePosition const & to
	) -> u32;

	struct WorldPathFindInfo {
		ZonePosition src;
		ZonePosition dst;
		PathScratch scratch;
		PathDoorFilter doors {};
		// cuts across lawns as if they were anywhere else
		bool trespass { false };
		PathCrowd crowd {};
		// most tiles the search visits before it gives up as if there were no
		//   way, none when zero
		u32 visitMax { 0u };
	};

	// returns the steps to travel from `src` to `dst`, crossing zone links
	// returns an empty slice if the destination can not be reached
	// the result is invalidated if the scratch is used again
	[[nodiscard]]
	auto world_path_find(
		WorldPathFindInfo const & info
	) -> srat::slice<ZonePosition const>;

	struct PathStepsCostInfo {
		ZonePosition src;
		srat::slice<ZonePosition const> steps;
		bool trespass { false };
		PathCrowd crowd {};
	};

	// returns what walking the steps from `src` costs, as a search prices them
	[[nodiscard]]
	auto path_steps_cost(PathStepsCostInfo const & info) -> u32;
}
