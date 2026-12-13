#include <sim/character.hpp>

#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>
#include <sim/door.hpp>

#include <sim/character-transit.hpp>
#include <sim/crosswalk.hpp>
#include <sim/character-facing.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- character
// -----------------------------------------------------------------------------

auto csim::character_occupant(entt::entity const character) -> Occupant
{
	return Occupant { .entity = entt::to_integral(character) };
}

auto csim::character_create(
	entt::registry & registry,
	CharacterCreateInfo const & createInfo
) -> entt::entity
{
	entt::entity const character = registry.create();
	bool const occupied = (
		zone_occupy(
			createInfo.position.zone,
			createInfo.position.position,
			character_occupant(character)
		)
	);
	SRAT_ASSERT(occupied);

	registry.emplace<CharacterComponentPosition>(
		character,
		CharacterComponentPosition { .value = createInfo.position }
	);
	registry.emplace<CharacterComponentPath>(
		character,
		CharacterComponentPath { .steps = {}, .cursor = 0u }
	);
	registry.emplace<CharacterComponentMovement>(
		character,
		CharacterComponentMovement {
			.speed = createInfo.speed,
			.progress = 0u,
			.blockedTicks = 0u,
		}
	);
	registry.emplace<CharacterComponentTrail>(
		character,
		CharacterComponentTrail { .positions = { createInfo.position } }
	);
	registry.emplace<CharacterComponentFacing>(
		character,
		CharacterComponentFacing { .direction = { 0, 0 } }
	);
	registry.emplace<CharacterComponentIntent>(
		character,
		CharacterComponentIntent { .next = createInfo.position, .ready = false }
	);
	return character;
}

auto csim::character_destroy(
	entt::registry & registry,
	entt::entity const character
) -> void
{
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	zone_vacate(
		position.zone,
		position.position,
		character_occupant(character)
	);
	registry.destroy(character);
}

auto csim::character_place(
	entt::registry & registry,
	entt::entity const character,
	ZonePosition const & position
) -> void
{
	// -- from one tile to the other
	auto & current = registry.get<CharacterComponentPosition>(character).value;
	Occupant const self = character_occupant(character);
	zone_vacate(current.zone, current.position, self);
	bool const occupied = zone_occupy(position.zone, position.position, self);
	SRAT_ASSERT(occupied);
	current = position;
	auto & trail = registry.get<CharacterComponentTrail>(character);
	trail.positions.emplace_back(position);

	// -- not going anywhere from there yet
	character_path_set(registry, character, {});
	registry.get<CharacterComponentIntent>(character).ready = false;
}

auto csim::character_path_set(
	entt::registry & registry,
	entt::entity const character,
	srat::slice<ZonePosition const> const steps
) -> void
{
	CharacterComponentPath & path = (
		registry.get<CharacterComponentPath>(character)
	);
	path.steps.assign(steps.begin(), steps.end());
	path.cursor = 0u;
	path.reroutes = 0u;
	CharacterComponentMovement & movement = (
		registry.get<CharacterComponentMovement>(character)
	);
	movement.progress = 0u;
	movement.blockedTicks = 0u;
	movement.paceSteps = 0u;
	movement.paceTicks = 0u;
	movement.queuedTicks = 0u;
}

// ticks between a character looking for a route
static constexpr u64 skImplCharacterTravelInterval = 8u;

// ticks a character waits to look again after finding no route, as a shut
//   building stays shut for a while and searching it out is the costliest
static constexpr csim::CalendarDuration skImplCharacterTravelRetry { 32u };

auto csim::character_travel_due(
	entt::registry const & registry,
	entt::entity const character,
	ZoneRegion const region,
	CalendarTimestamp const timestamp
) -> bool
{
	// -- there, or on the way
	ZoneRegion const target = (
		character_transit_target(registry, character, region)
	);
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	if (zone_region_contains(target, position)) { return true; }
	auto const & path = registry.get<CharacterComponentPath>(character);
	bool const travelling = path.cursor < path.steps.size();
	if (travelling && zone_region_contains(target, path.steps.back())) {
		return true;
	}

	// -- look now and then
	if (timestamp < path.retryAt) { return false; }
	u64 const stagger = entt::to_integral(character);
	return (timestamp.tick + stagger) % skImplCharacterTravelInterval == 0u;
}

// how far a walker sees the crowd it would go around, in tiles
static constexpr i32 skImplCharacterCrowdRadius = 20;
// most tiles a search for a way around a crowd visits, past which the line
//   is waited out: a crowd too thick to see round costs a whole city search
static constexpr u32 skImplCharacterRerouteVisits = 16384u;
// a way around a crowd is taken when it costs at most this share of the way
//   ahead, as a fraction over 100
static constexpr u32 skImplCharacterRerouteGain = 75u;

auto csim::character_reroute(CharacterRerouteInfo const & rerouteInfo) -> bool
{
	// -- only right after a pace window found it queued
	entt::registry & registry = rerouteInfo.registry;
	entt::entity const character = rerouteInfo.character;
	auto & movement = (
		registry.get<csim::CharacterComponentMovement>(character)
	);
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	bool const judged = movement.queuedTicks > 0u && movement.paceTicks == 0u;
	if (!judged) { return false; }

	// -- less and less often the longer it has queued: after 1, 2, 4, 8...
	//   windows, as a line not worth leaving seldom becomes one
	u32 const windows = movement.queuedTicks / csim::skCharacterPaceWindow;
	bool const looks = windows != 0u && (windows & (windows - 1u)) == 0u;
	if (!looks) { return false; }
	if (path.reroutes >= skCharacterRerouteMax) { return false; }
	if (path.cursor >= path.steps.size()) { return false; }

	// -- price the way ahead, minding the crowd in sight
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::PathCrowd const crowd {
		.zone = position.zone,
		.viewer = position.position,
		.radius = skImplCharacterCrowdRadius,
		.self = csim::character_occupant(character),
	};
	srat::slice<csim::ZonePosition const> const ahead {
		path.steps.data() + path.cursor,
		path.steps.size() - path.cursor,
	};
	u32 const before = csim::path_steps_cost(
		csim::PathStepsCostInfo {
			.src = position,
			.steps = ahead,
			.trespass = rerouteInfo.trespass,
			.crowd = crowd,
		}
	);

	// -- no way round can be shorter enough when little of that is crowd
	u32 const plain = csim::path_steps_cost(
		csim::PathStepsCostInfo {
			.src = position,
			.steps = ahead,
			.trespass = rerouteInfo.trespass,
		}
	);
	u32 const crowded = before - plain;
	if (crowded * 100u < before * (100u - skImplCharacterRerouteGain)) {
		return false;
	}

	// -- and the best way around it, to the same tile
	csim::ZonePosition const destination = path.steps.back();
	csim::DoorRouteInfo const doors {
		.registry = &registry,
		.character = character,
		.destination = csim::world_site_at(destination),
		.origin = csim::world_site_at(position),
		.timestamp = rerouteInfo.timestamp,
	};
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = position,
			.dst = destination,
			.scratch = rerouteInfo.scratch,
			.doors = csim::door_route_filter(doors),
			.trespass = rerouteInfo.trespass,
			.crowd = crowd,
			.visitMax = skImplCharacterRerouteVisits,
		}
	);
	if (steps.empty()) { return false; }
	u32 const after = csim::path_steps_cost(
		csim::PathStepsCostInfo {
			.src = position,
			.steps = steps,
			.trespass = rerouteInfo.trespass,
			.crowd = crowd,
		}
	);
	if (after * 100u > before * skImplCharacterRerouteGain) { return false; }

	// -- take it
	u32 const reroutes = path.reroutes + 1u;
	csim::character_path_set(registry, character, steps);
	path.reroutes = reroutes;
	movement.reroutesTotal += 1u;
	return true;
}

auto csim::character_travel_to_region(
	CharacterTravelToRegionInfo const & travelInfo
) -> bool
{
	// -- fetch registry component data
	entt::registry & registry = travelInfo.registry;
	entt::entity const character = travelInfo.character;
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	CharacterComponentPath const & path = (
		registry.get<CharacterComponentPath>(character)
	);

	// -- where to for now, which may be a stop
	std::optional<ZoneRegion> const target = (
		character_transit_direct(
			registry,
			character,
			travelInfo.region,
			travelInfo.timestamp
		)
	);
	if (!target) { return true; }

	// -- prepare travelling data
	bool const travelling = path.cursor < path.steps.size();
	// true when travelling directly into the target region
	bool const travellingInto = (
		travelling
		&& zone_region_contains(*target, path.steps.back())
	);

	// -- check if already inside target region
	if (zone_region_contains(*target, position)) {
		// a leftover path leading out of the region is dropped
		if (travelling && !travellingInto) {
			character_path_set(registry, character, {});
		}
		return true;
	}

	// -- check if already travelling there, and not stuck in a line
	if (travellingInto) {
		character_reroute(
			CharacterRerouteInfo {
				.registry = registry,
				.character = character,
				.scratch = travelInfo.scratch,
				.timestamp = travelInfo.timestamp,
				.trespass = travelInfo.trespass,
			}
		);
		return true;
	}

	// -- need to create a route to destination
	std::optional<ZonePosition> const tile = (
		zone_region_free_tile_pick(*target, travelInfo.stream)
	);
	auto & pathWrite = registry.get<CharacterComponentPath>(character);
	if (!tile) {
		pathWrite.retryAt = travelInfo.timestamp + skImplCharacterTravelRetry;
		return false;
	}

	// -- no plan to go somewhere that posts it is closed
	DoorRouteInfo const doors {
		.registry = &registry,
		.character = character,
		.destination = world_site_at(*tile),
		.origin = world_site_at(position),
		.timestamp = travelInfo.timestamp,
	};
	if (door_route_shut(doors)) {
		pathWrite.retryAt = travelInfo.timestamp + skImplCharacterTravelRetry;
		return false;
	}

	// -- search for path, around doors it knows it can't get through
	srat::slice<ZonePosition const> const steps = world_path_find(
		WorldPathFindInfo {
			.src = position,
			.dst = *tile,
			.scratch = travelInfo.scratch,
			.doors = door_route_filter(doors),
			.trespass = travelInfo.trespass,
		}
	);
	if (steps.empty()) {
		pathWrite.retryAt = travelInfo.timestamp + skImplCharacterTravelRetry;
		return false;
	}

	// -- set and use new path
	character_path_set(registry, character, steps);
	return true;
}

// -----------------------------------------------------------------------------
// -- character movement
// -----------------------------------------------------------------------------

// returns the movement progress needed to step between two positions
static
auto impl_character_step_cost(
	csim::ZonePosition const & src,
	csim::ZonePosition const & dst
) -> u32
{
	if (src.zone.id != dst.zone.id) { return csim::skPathCostLink; }
	bool const isDiagonal = (
		src.position.x != dst.position.x && src.position.y != dst.position.y
	);
	return isDiagonal ? csim::skPathCostDiagonal : csim::skPathCostStraight;
}

// counts the steps of the last tick into the pace window, and at the end of
//   each window marks whether the walker crawls along as if in a line
static
auto impl_character_pace(
	csim::CharacterComponentMovement & movement,
	csim::CharacterComponentPath const & path,
	u32 const stepped
) -> void
{
	// -- only walkers have a pace
	usize const left = path.steps.size() - std::min(
		path.steps.size(), static_cast<usize>(path.cursor)
	);
	if (left == 0u) {
		movement.paceSteps = 0u;
		movement.paceTicks = 0u;
		movement.queuedTicks = 0u;
		return;
	}
	movement.paceSteps += stepped;
	movement.paceTicks += 1u;
	if (movement.paceTicks < csim::skCharacterPaceWindow) { return; }

	// -- a window is over: crawling, with a way still to go, is queueing
	u32 const free = (
		movement.speed * csim::skCharacterPaceWindow / csim::skPathCostStraight
	);
	bool const crawling = (
		movement.paceSteps * 100u < free * csim::skCharacterQueuedPace
	);
	bool const far = left >= csim::skCharacterQueuedStepsLeft;
	movement.queuedTicks = (
		crawling && far ? movement.queuedTicks + movement.paceTicks : 0u
	);
	movement.paceSteps = 0u;
	movement.paceTicks = 0u;
}

auto csim::characters_move_intent(
	entt::registry & registry,
	Executor const executor
) -> void
{
	// -- fetch storages up front
	// workers then only index into them, never look them up concurrently
	auto const & positions = registry.storage<CharacterComponentPosition>();
	auto const & paths = registry.storage<CharacterComponentPath>();
	auto & movements = registry.storage<CharacterComponentMovement>();
	auto & intents = registry.storage<CharacterComponentIntent>();
	auto & trails = registry.storage<CharacterComponentTrail>();
	entt::entity const * const characters = intents.data();

	executor_parallel_for(
		executor,
		static_cast<u32>(intents.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch movement components
				// a character only writes its own components
				entt::entity const character = characters[index];
				CharacterComponentPath const & path = paths.get(character);
				CharacterComponentMovement & movement = (
					movements.get(character)
				);
				CharacterComponentIntent & intent = intents.get(character);

				// -- judge the pace of the last tick, then start a new trail
				auto & trail = trails.get(character).positions;
				u32 const stepped = (
					trail.empty() ? 0u : static_cast<u32>(trail.size() - 1u)
				);
				impl_character_pace(movement, path, stepped);
				trail.assign(1u, positions.get(character).value);

				// -- build up progress towards the next step
				if (path.cursor >= path.steps.size()) {
					movement.progress = 0u;
					intent.ready = false;
					continue;
				}
				ZonePosition const next = path.steps[path.cursor];
				u32 const cost = (
					impl_character_step_cost(
						positions.get(character).value,
						next
					)
				);
				movement.progress += movement.speed;
				intent.next = next;
				intent.ready = movement.progress >= cost;
			}
		}
	);
}

// moves the character onto its intended next position, which must already
// be vacated, and occupies it
static
auto impl_character_take_step(
	entt::registry & registry,
	entt::entity const character
) -> void
{
	auto & position = registry.get<csim::CharacterComponentPosition>(character);
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	auto & movement = registry.get<csim::CharacterComponentMovement>(character);
	auto & intent = registry.get<csim::CharacterComponentIntent>(character);

	u32 const cost = impl_character_step_cost(position.value, intent.next);
	bool const occupied = (
		csim::zone_occupy(
			intent.next.zone,
			intent.next.position,
			csim::character_occupant(character)
		)
	);
	SRAT_ASSERT(occupied);
	position.value = intent.next;
	auto & trail = registry.get<csim::CharacterComponentTrail>(character);
	trail.positions.emplace_back(intent.next);
	path.cursor += 1u;
	movement.progress -= cost;
	movement.tradeWith = entt::null;
	intent.ready = false;
}

// returns true if the tile can be stepped onto from a neighbour without
//   cutting a corner past an impassable tile
static
auto impl_character_step_open(
	csim::Zone const zone,
	i32v2 const from,
	i32v2 const to
) -> bool
{
	if (!csim::zone_contains(zone, to)) { return false; }
	if (!csim::tile_passable(csim::zone_tile(zone, to))) { return false; }
	if (from.x == to.x || from.y == to.y) { return true; }
	i32v2 const sideX { to.x, from.y };
	i32v2 const sideY { from.x, to.y };
	return (
		csim::tile_passable(csim::zone_tile(zone, sideX))
		&& csim::tile_passable(csim::zone_tile(zone, sideY))
	);
}

// returns true if the step goes up or down stairs
static
auto impl_character_step_stairs(
	csim::ZonePosition const & from,
	csim::ZonePosition const & to
) -> bool
{
	if (from.zone.id == to.zone.id) { return false; }
	for (csim::ZoneLink const & link : csim::zone_links(from.zone)) {
		bool const taken = (
			link.kind == csim::ZoneLinkKind::Stairs
			&& link.position == from.position
			&& link.target.id == to.zone.id
			&& link.targetPosition == to.position
		);
		if (taken) { return true; }
	}
	return false;
}

// furthest from the stairs someone may step off onto, in tiles
static constexpr i32 skImplCharacterLandingRadius = 3;

// returns the free tile nearest the stairs to step off onto, clockwise from
//   straight up, if there is one
static
auto impl_character_landing_pick(
	csim::ZonePosition const & stairs
) -> std::optional<csim::ZonePosition>
{
	static constexpr srat::array<i32v2, 8> skDirections {{
		{ 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
		{ 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 },
	}};

	// -- spread out from the stairs, over tiles that can be walked to
	csim::Zone const zone = stairs.zone;
	std::vector<i32v2> reached { stairs.position };
	for (usize index = 0u; index < reached.size(); ++index) {
		i32v2 const from = reached[index];
		for (i32v2 const direction : skDirections) {
			i32v2 const tile = from + direction;
			i32v2 const offset = tile - stairs.position;
			i32 const distance = (
				std::max(std::abs(offset.x), std::abs(offset.y))
			);
			if (distance > skImplCharacterLandingRadius) { continue; }
			if (std::ranges::contains(reached, tile)) { continue; }
			if (!impl_character_step_open(zone, from, tile)) { continue; }

			// -- take the first free tile that isn't stairs
			bool const free = (
				csim::zone_occupant(zone, tile) == csim::skOccupantSentinel
				&& !csim::zone_stairs_at(zone, tile)
				&& csim::tile_standable(csim::zone_tile(zone, tile))
			);
			if (free) {
				return csim::ZonePosition { .zone = zone, .position = tile };
			}
			reached.emplace_back(tile);
		}
	}
	return std::nullopt;
}

// steps along the route to pick it up again after stepping off stairs
static constexpr u32 skImplCharacterRejoinSteps = 6u;

// finds the way back to the character's route from a little off it
static
auto impl_character_rejoin(
	entt::registry & registry,
	entt::entity const character,
	csim::PathScratch const scratch
) -> void
{
	// -- a few steps on
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (path.cursor >= path.steps.size()) { return; }
	usize join = path.cursor;
	for (u32 ahead = 1u; ahead <= skImplCharacterRejoinSteps; ++ahead) {
		usize const step = path.cursor + ahead;
		if (step >= path.steps.size()) { break; }
		if (path.steps[step].zone.id != position.zone.id) { break; }
		join = step;
	}
	csim::ZonePosition const joinPosition = path.steps[join];
	if (joinPosition == position) {
		path.cursor = static_cast<u32>(join + 1u);
		return;
	}
	srat::slice<csim::ZonePosition const> const onward = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = position,
			.dst = joinPosition,
			.scratch = scratch,
		}
	);
	std::vector<csim::ZonePosition> const rest(
		path.steps.begin() + static_cast<std::ptrdiff_t>(join) + 1,
		path.steps.end()
	);
	path.steps.resize(path.cursor);
	path.steps.insert(path.steps.end(), onward.begin(), onward.end());
	path.steps.insert(path.steps.end(), rest.begin(), rest.end());
}

// takes the character up or down stairs, stepping off beside them
// returns true if it moved
static
auto impl_character_try_stairs(
	entt::registry & registry,
	entt::entity const character,
	csim::PathScratch const scratch
) -> bool
{
	// -- find where to step off
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	auto & intent = registry.get<csim::CharacterComponentIntent>(character);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	std::optional<csim::ZonePosition> const landing = (
		impl_character_landing_pick(intent.next)
	);
	if (!landing) { return false; }

	// -- step off
	csim::zone_vacate(
		position.zone,
		position.position,
		csim::character_occupant(character)
	);
	intent.next = *landing;
	path.steps[path.cursor] = *landing;
	impl_character_take_step(registry, character);

	impl_character_rejoin(registry, character, scratch);
	return true;
}

// steps ahead along a route that may still be on the same crosswalk
static constexpr u32 skImplCharacterCrosswalkSteps = 8u;

// squeezes the character through the crowd off a crosswalk that traffic waits
//   for, onto the nearest free tile past it
// returns true if it moved
static
auto impl_character_crosswalk_leave(
	entt::registry & registry,
	entt::entity const character,
	csim::PathScratch const scratch
) -> bool
{
	// -- check if standing in the way
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	std::optional<csim::Crosswalk> const crosswalk = (
		csim::crosswalk_at(position)
	);
	if (!crosswalk || !csim::crosswalk_locked(*crosswalk)) { return false; }

	// -- first step past it
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	usize past = path.cursor;
	usize const last = std::min<usize>(
		path.steps.size(),
		path.cursor + skImplCharacterCrosswalkSteps
	);
	while (past < last && csim::crosswalk_at(path.steps[past])) { past += 1u; }
	bool const ends = (
		past < last && path.steps[past].zone.id == position.zone.id
	);
	std::optional<csim::ZonePosition> const landing = (
		impl_character_landing_pick(ends ? path.steps[past] : position)
	);
	if (!landing) { return false; }

	// -- hop there, or anywhere off it when the route only leads onto others
	if (ends) {
		path.steps.erase(
			path.steps.begin() + path.cursor,
			path.steps.begin() + static_cast<std::ptrdiff_t>(past)
		);
		path.steps[path.cursor] = *landing;
	} else {
		path.steps.insert(path.steps.begin() + path.cursor, *landing);
	}
	csim::zone_vacate(
		position.zone,
		position.position,
		csim::character_occupant(character)
	);
	auto & movement = registry.get<csim::CharacterComponentMovement>(character);
	movement.progress = std::max(
		movement.progress,
		impl_character_step_cost(position, *landing)
	);
	registry.get<csim::CharacterComponentIntent>(character).next = *landing;
	impl_character_take_step(registry, character);
	impl_character_rejoin(registry, character, scratch);
	return true;
}

// most characters that step into each other's tiles at once
static constexpr usize skImplCharacterRotateMax = 32u;

// steps a ring of ready characters, each waiting on the tile of the next,
//   all at once
// returns true if the character was part of one
static
auto impl_character_try_rotate(
	entt::registry & registry,
	entt::entity const character
) -> bool
{
	// -- follow who waits on whom until back at the character
	std::vector<entt::entity> ring {};
	entt::entity current = character;
	do {
		auto const * const intent = (
			registry.try_get<csim::CharacterComponentIntent>(current)
		);
		if (!intent || !intent->ready) { return false; }
		if (ring.size() == skImplCharacterRotateMax) { return false; }
		ring.emplace_back(current);

		// -- whoever stands where it is headed, on the same floor
		csim::ZonePosition const position = (
			registry.get<csim::CharacterComponentPosition>(current).value
		);
		if (intent->next.zone.id != position.zone.id) { return false; }
		csim::Occupant const occupant = (
			csim::zone_occupant(intent->next.zone, intent->next.position)
		);
		if (occupant == csim::skOccupantSentinel) { return false; }
		current = entt::entity { occupant.entity };
		if (!registry.valid(current)) { return false; }
	} while (current != character);

	// -- step all of them
	for (entt::entity const member : ring) {
		csim::ZonePosition const position = (
			registry.get<csim::CharacterComponentPosition>(member).value
		);
		csim::zone_vacate(
			position.zone,
			position.position,
			csim::character_occupant(member)
		);
	}
	for (entt::entity const member : ring) {
		impl_character_take_step(registry, member);
	}
	return true;
}

// moves a ready character into a free tile, or swaps it with a ready
// character heading the opposite way, returns true if it moved
static
auto impl_character_try_move(
	entt::registry & registry,
	entt::entity const character,
	csim::PathScratch const scratch,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::ZonePosition const next = (
		registry.get<csim::CharacterComponentIntent>(character).next
	);
	csim::Tile const tile = csim::zone_tile(next.zone, next.position);
	if (!csim::tile_passable(tile)) { return false; }

	// -- doors it can't open
	bool const opens = csim::door_pass(
		csim::DoorPassInfo {
			.registry = registry,
			.character = character,
			.from = position,
			.to = next,
			.timestamp = timestamp,
		}
	);
	if (!opens) { return false; }

	// -- stairs
	if (impl_character_step_stairs(position, next)) {
		return impl_character_try_stairs(registry, character, scratch);
	}

	csim::Occupant const self = csim::character_occupant(character);
	csim::Occupant const occupant = (
		csim::zone_occupant(next.zone, next.position)
	);

	// -- free tile, unless it is a crosswalk let to traffic
	if (occupant == csim::skOccupantSentinel) {
		if (csim::crosswalk_step_waits(position, next)) { return false; }
		csim::zone_vacate(position.zone, position.position, self);
		impl_character_take_step(registry, character);
		return true;
	}

	// -- swap with a character heading into this one's tile
	entt::entity const other { occupant.entity };
	if (!registry.valid(other)) { return false; }
	auto const * const otherIntent = (
		registry.try_get<csim::CharacterComponentIntent>(other)
	);
	if (otherIntent == nullptr || !otherIntent->ready) { return false; }
	if (!(otherIntent->next == position)) {
		return impl_character_try_rotate(registry, character);
	}
	csim::zone_vacate(position.zone, position.position, self);
	csim::zone_vacate(
		next.zone,
		next.position,
		csim::character_occupant(other)
	);
	impl_character_take_step(registry, character);
	impl_character_take_step(registry, other);
	return true;
}

// ticks blocked before going around the blocker, before squeezing past one
//   standing still, and before stopping short of a last step someone stands on
static constexpr u32 skImplCharacterDetourTicks = 2u;
static constexpr u32 skImplCharacterSqueezeTicks = 6u;
static constexpr u32 skImplCharacterGiveUpTicks = 10u;
static constexpr u32 skImplCharacterCrosswalkTicks = 2u;

// squeezes past whoever stands still on the character's next step, by trading
//   places with them
// returns true if it moved
static
auto impl_character_squeeze(
	entt::registry & registry,
	entt::entity const character
) -> bool
{
	// -- fetch the blocked step
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor >= path.steps.size()) { return false; }
	csim::ZonePosition const next = path.steps[path.cursor];
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (next.zone.id != position.zone.id) { return false; }
	u32 const progress = (
		registry.get<csim::CharacterComponentMovement>(character).progress
	);
	if (progress < impl_character_step_cost(position, next)) { return false; }

	// -- find someone standing still on it
	entt::entity const blocker {
		csim::zone_occupant(next.zone, next.position).entity
	};
	if (!registry.valid(blocker)) { return false; }
	auto * const blockerPath = (
		registry.try_get<csim::CharacterComponentPath>(blocker)
	);
	if (!blockerPath) { return false; }
	bool const blockerMoving = (
		blockerPath->cursor < blockerPath->steps.size()
	);
	bool const blockerWaits = (
		blockerMoving
		&& csim::crosswalk_step_waits(
			next,
			blockerPath->steps[blockerPath->cursor]
		)
	);
	if (blockerMoving && !blockerWaits) { return false; }

	// -- which has agreed to it, or only stands in the way of going further
	auto & blockerMovement = (
		registry.get<csim::CharacterComponentMovement>(blocker)
	);
	u32 const blockedTicks = (
		registry.get<csim::CharacterComponentMovement>(character).blockedTicks
	);
	bool const agreed = blockerMovement.tradeWith == character;
	bool const passing = (
		path.cursor + 1u < path.steps.size()
		&& blockedTicks >= skImplCharacterSqueezeTicks
	);
	if (!agreed && !passing) { return false; }
	blockerMovement.tradeWith = entt::null;

	// -- trade places
	csim::zone_vacate(
		position.zone,
		position.position,
		csim::character_occupant(character)
	);
	csim::zone_vacate(
		next.zone,
		next.position,
		csim::character_occupant(blocker)
	);
	registry.get<csim::CharacterComponentIntent>(character).next = next;
	impl_character_take_step(registry, character);
	bool const occupied = (
		csim::zone_occupy(
			position.zone,
			position.position,
			csim::character_occupant(blocker)
		)
	);
	SRAT_ASSERT(occupied);
	registry.get<csim::CharacterComponentPosition>(blocker).value = position;
	auto & trail = registry.get<csim::CharacterComponentTrail>(blocker);
	trail.positions.emplace_back(position);

	// -- whoever waits to cross comes back for it
	if (blockerWaits) {
		blockerPath->steps.insert(
			blockerPath->steps.begin() + blockerPath->cursor,
			next
		);
	}
	return true;
}

// steps around whatever blocks the character's next step, by swapping it for
//   a free neighbouring tile next to the step after it
// returns true if the path was changed
static
auto impl_character_detour(
	entt::registry & registry,
	entt::entity const character
) -> bool
{
	// -- fetch the blocked step and the one after it, within this zone
	auto & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor + 1u >= path.steps.size()) { return false; }
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::ZonePosition const blocked = path.steps[path.cursor];
	csim::ZonePosition const after = path.steps[path.cursor + 1u];
	bool const sameZone = (
		blocked.zone.id == position.zone.id
		&& after.zone.id == position.zone.id
	);
	if (!sameZone) { return false; }

	// -- first free neighbour, straight before diagonal, that leads on
	static constexpr srat::array<i32v2, 8> skDirections {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
		{ 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 },
	}};
	csim::Zone const zone = position.zone;
	for (i32v2 const direction : skDirections) {
		i32v2 const tile = position.position + direction;
		if (tile == blocked.position) { continue; }
		i32v2 const onward = after.position - tile;
		bool const adjacent = (
			onward.x >= -1 && onward.x <= 1 && onward.y >= -1 && onward.y <= 1
		);
		if (!adjacent) { continue; }
		if (!impl_character_step_open(zone, position.position, tile)) {
			continue;
		}
		if (!impl_character_step_open(zone, tile, after.position)) { continue; }
		if (csim::zone_occupant(zone, tile) != csim::skOccupantSentinel) {
			continue;
		}
		bool const ontoStairs = (
			tile != after.position && csim::zone_stairs_at(zone, tile)
		);
		if (ontoStairs) { continue; }
		bool const ontoRoad = csim::tile_road(csim::zone_tile(zone, tile));
		if (ontoRoad) { continue; }

		// -- skip the blocked step, or go around it
		if (tile == after.position) {
			path.steps.erase(path.steps.begin() + path.cursor);
		} else {
			path.steps[path.cursor] = { .zone = zone, .position = tile };
		}
		return true;
	}
	return false;
}

// asks whoever stands on the character's next step to make way, if they are
//   a character standing still
static
auto impl_character_make_way_request(
	csim::CharactersMoveResolveInfo const & resolveInfo,
	entt::entity const character
) -> void
{
	entt::registry const & registry = resolveInfo.registry;

	// -- find the blocker on the next step
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor >= path.steps.size()) { return; }
	csim::ZonePosition const next = path.steps[path.cursor];
	csim::Occupant const occupant = (
		csim::zone_occupant(next.zone, next.position)
	);
	if (occupant == csim::skOccupantSentinel) { return; }
	entt::entity const blocker { occupant.entity };

	// -- only characters standing still are asked
	if (!registry.valid(blocker)) { return; }
	auto const * const blockerPath = (
		registry.try_get<csim::CharacterComponentPath>(blocker)
	);
	if (!blockerPath) { return; }
	if (blockerPath->cursor < blockerPath->steps.size()) { return; }

	// -- ask
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = csim::CommunicationKind::MakeWay, .plan = {} },
				.speaker = character,
				.addressee = blocker,
				.conversation = {},
				.position = (
					registry.get<csim::CharacterComponentPosition>(character).value
				),
				.range = 4u,
				.timestamp = resolveInfo.timestamp,
				.duration = { 2u },
			},
			.worker = csim::executor_worker_index(resolveInfo.executor),
		}
	);
}

auto csim::characters_move_resolve(
	CharactersMoveResolveInfo const & resolveInfo
) -> void
{
	entt::registry & registry = resolveInfo.registry;
	PathScratch const scratch = (
		path_scratch_worker(executor_worker_index(resolveInfo.executor))
	);

	// -- ready characters in id order, so results don't depend on storage
	std::vector<entt::entity> order;
	for (
		entt::entity const character
		: registry.view<CharacterComponentIntent>()
	) {
		if (registry.get<CharacterComponentIntent>(character).ready) {
			order.emplace_back(character);
		}
	}
	std::ranges::sort(
		order,
		{},
		[](entt::entity const character) {
			return entt::to_integral(character);
		}
	);

	std::vector<u32> startCursors;
	for (entt::entity const character : order) {
		CharacterComponentPath const & path = (
			registry.get<CharacterComponentPath>(character)
		);
		startCursors.emplace_back(path.cursor);
	}
	std::vector<u32> roundCursors = startCursors;

	// -- each round lets every ready character take at most one step
	bool anyReady = !order.empty();
	while (anyReady) {
		// -- repeat until stable, so followers take tiles vacated this round
		bool moved = true;
		while (moved) {
			moved = false;
			for (entt::entity const character : order) {
				if (!registry.get<CharacterComponentIntent>(character).ready) {
					continue;
				}
				moved = (
					impl_character_try_move(
						registry,
						character,
						scratch,
						resolveInfo.timestamp
					)
					|| moved
				);
			}
		}

		// -- block the stuck, ready the next step of those that moved
		anyReady = false;
		for (usize index = 0u; index < order.size(); ++index) {
			entt::entity const character = order[index];
			auto & path = registry.get<CharacterComponentPath>(character);
			auto & movement = (
				registry.get<CharacterComponentMovement>(character)
			);
			auto & intent = registry.get<CharacterComponentIntent>(character);
			ZonePosition const position = (
				registry.get<CharacterComponentPosition>(character).value
			);
			bool const stepped = path.cursor != roundCursors[index];
			roundCursors[index] = path.cursor;

			if (intent.ready) {
				// -- progress isn't stored up while waiting
				u32 const cost = (
					impl_character_step_cost(position, intent.next)
				);
				movement.progress = u32_min(movement.progress, cost);
				intent.ready = false;
				continue;
			}
			if (!stepped || path.cursor >= path.steps.size()) { continue; }
			ZonePosition const next = path.steps[path.cursor];
			u32 const cost = impl_character_step_cost(position, next);
			if (movement.progress < cost) { continue; }
			intent.next = next;
			intent.ready = true;
			anyReady = true;
		}
	}

	// -- lock up behind, or not, after going through doors
	for (entt::entity const character : order) {
		auto const & trail = (
			registry.get<CharacterComponentTrail>(character).positions
		);
		for (usize step = 1u; step < trail.size(); ++step) {
			bool const through = (
				door_at(trail[step - 1u]).has_value()
				&& !door_at(trail[step]).has_value()
			);
			if (!through) { continue; }
			door_passed(
				DoorPassInfo {
					.registry = registry,
					.character = character,
					.from = trail[step - 1u],
					.to = trail[step],
					.timestamp = resolveInfo.timestamp,
				}
			);
		}
	}

	// -- count ticks spent unable to take a ready step
	for (usize index = 0u; index < order.size(); ++index) {
		auto & movement = (
			registry.get<CharacterComponentMovement>(order[index])
		);
		bool const stepped = (
			registry.get<CharacterComponentPath>(order[index]).cursor
			!= startCursors[index]
		);
		movement.blockedTicks = stepped ? 0u : movement.blockedTicks + 1u;

		// -- waiting for traffic is no reason to push
		CharacterComponentPath const & waitingPath = (
			registry.get<CharacterComponentPath>(order[index])
		);
		bool const waits = (
			waitingPath.cursor < waitingPath.steps.size()
			&& !crosswalk_at(
				registry.get<CharacterComponentPosition>(order[index]).value
			)
			&& crosswalk_step_waits(
				registry.get<CharacterComponentPosition>(order[index]).value,
				waitingPath.steps[waitingPath.cursor]
			)
		);
		if (waits) { movement.blockedTicks = 0u; }

		// -- but being in its way is
		bool const leaves = (
			movement.blockedTicks >= skImplCharacterCrosswalkTicks
			&& impl_character_crosswalk_leave(registry, order[index], scratch)
		);
		if (leaves) { movement.blockedTicks = 0u; }

		// -- go around the blocker, or stop short of a taken last step
		if (movement.blockedTicks >= skImplCharacterDetourTicks) {
			entt::entity const character = order[index];
			bool const detoured = impl_character_detour(registry, character);
			auto const & path = registry.get<CharacterComponentPath>(character);
			bool const lastStep = path.cursor + 1u == path.steps.size();
			bool const givingUp = (
				!detoured
				&& lastStep
				&& movement.blockedTicks >= skImplCharacterGiveUpTicks
			);
			if (givingUp) { character_path_set(registry, character, {}); }
			bool const squeezed = (
				!detoured
				&& !givingUp
				&& impl_character_squeeze(registry, character)
			);
			if (detoured || givingUp || squeezed) {
				movement.blockedTicks = 0u;
			}
		}

		// -- ask the blocker to make way, then again every interval
		bool const asking = (
			movement.blockedTicks > 0u
			&& (movement.blockedTicks - 1u) % skCharacterMakeWayInterval == 0u
		);
		if (asking) {
			impl_character_make_way_request(resolveInfo, order[index]);
		}
	}
}

auto csim::characters_schedule_add(Schedule const schedule) -> void
{
	// -- intent
	srat::array<ScheduleSection, 6> const intentSections {{
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<Tile>(),
		schedule_section_write<CharacterComponentTrail>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-move-intent",
			.sections = { intentSections.ptr(), intentSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_move_intent(context.registry, context.executor);
			},
		}
	);

	// -- resolve
	// occupancy is identified by the Occupant type
	srat::array<ScheduleSection, 14> const resolveSections {{
		schedule_section_read<Tile>(),
		schedule_section_write<Door>(),
		schedule_section_read<CharacterComponentInventory>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_write<CharacterComponentTrail>(),
		schedule_section_write<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
		schedule_section_write<Occupant>(),
		schedule_section_append<SpeechAction>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-move-resolve",
			.sections = { resolveSections.ptr(), resolveSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_move_resolve(
					CharactersMoveResolveInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}

// -----------------------------------------------------------------------------
// -- character state
// -----------------------------------------------------------------------------

auto csim::characters_state_hash(entt::registry const & registry) -> u64
{
	// -- characters in id order, so the hash doesn't depend on storage
	std::vector<entt::entity> characters;
	for (
		entt::entity const character
		: registry.view<CharacterComponentPosition>()
	) {
		characters.emplace_back(character);
	}
	std::ranges::sort(
		characters,
		{},
		[](entt::entity const character) {
			return entt::to_integral(character);
		}
	);

	// -- combine every field that affects future ticks
	u64 hash = 0u;
	auto const combine = [&hash](u64 const value) {
		hash = hash_u64_combine(hash, value);
	};
	// world position and level, as handle ids depend on allocation history
	auto const combinePosition = [&combine](ZonePosition const & position) {
		i32v2 const world = (
			zone_local_to_world(position.zone, position.position)
		);
		combine(static_cast<u32>(world.x));
		combine(static_cast<u32>(world.y));
		combine(static_cast<u32>(zone_level(position.zone)));
	};
	for (entt::entity const character : characters) {
		auto const & path = registry.get<CharacterComponentPath>(character);
		auto const & movement = (
			registry.get<CharacterComponentMovement>(character)
		);
		combine(entt::to_integral(character));
		combinePosition(
			registry.get<CharacterComponentPosition>(character).value
		);
		combine(path.cursor);
		combine(path.steps.size());
		combine(movement.speed);
		combine(movement.progress);
		combine(movement.blockedTicks);
		combine(movement.paceSteps);
		combine(movement.paceTicks);
		combine(movement.queuedTicks);
		combine(movement.reroutesTotal);
		combine(path.reroutes);
		i32v2 const facing = (
			registry.get<CharacterComponentFacing>(character).direction
		);
		combine(static_cast<u32>(facing.x));
		combine(static_cast<u32>(facing.y));
	}
	return hash;
}
