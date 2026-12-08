#include <sim/character.hpp>

#include <sim/sampler.hpp>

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
	bool const occupied = zone_occupy(
		createInfo.position.zone,
		createInfo.position.position,
		character_occupant(character)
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
	CharacterComponentMovement & movement = (
		registry.get<CharacterComponentMovement>(character)
	);
	movement.progress = 0u;
	movement.blockedTicks = 0u;
}

auto csim::character_travel_to_region(
	CharacterTravelToRegionInfo const & travelInfo
) -> bool
{
	entt::registry & registry = travelInfo.registry;
	entt::entity const character = travelInfo.character;
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	CharacterComponentPath const & path = (
		registry.get<CharacterComponentPath>(character)
	);
	bool const travelling = path.cursor < path.steps.size();
	bool const travellingInto = (
		travelling
		&& zone_region_contains(travelInfo.region, path.steps.back())
	);

	// -- REVIEW already inside
	// REVIEW a leftover path leading out of the region is dropped
	if (zone_region_contains(travelInfo.region, position)) {
		if (travelling && !travellingInto) {
			character_path_set(registry, character, {});
		}
		return true;
	}

	// -- REVIEW already travelling there
	if (travellingInto) { return true; }

	// -- REVIEW route to a free tile
	std::optional<ZonePosition> const tile = (
		zone_region_free_tile_pick(travelInfo.region, travelInfo.stream)
	);
	if (!tile) { return false; }
	srat::slice<ZonePosition const> const steps = world_path_find(
		WorldPathFindInfo {
			.src = position,
			.dst = *tile,
			.scratch = travelInfo.scratch,
		}
	);
	if (steps.empty()) { return false; }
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
	entt::entity const * const characters = intents.data();

	// -- each character only writes its own components
	executor_parallel_for(
		executor,
		static_cast<u32>(intents.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				entt::entity const character = characters[index];
				CharacterComponentPath const & path = paths.get(character);
				CharacterComponentMovement & movement = (
					movements.get(character)
				);
				CharacterComponentIntent & intent = intents.get(character);
				if (path.cursor >= path.steps.size()) {
					movement.progress = 0u;
					intent.ready = false;
					continue;
				}
				ZonePosition const next = path.steps[path.cursor];
				u32 const cost = impl_character_step_cost(
					positions.get(character).value,
					next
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
	bool const occupied = csim::zone_occupy(
		intent.next.zone,
		intent.next.position,
		csim::character_occupant(character)
	);
	SRAT_ASSERT(occupied);
	position.value = intent.next;
	path.cursor += 1u;
	movement.progress -= cost;
	intent.ready = false;
}

// moves a ready character into a free tile, or swaps it with a ready
// character heading the opposite way, returns true if it moved
static
auto impl_character_try_move(
	entt::registry & registry,
	entt::entity const character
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

	csim::Occupant const self = csim::character_occupant(character);
	csim::Occupant const occupant = (
		csim::zone_occupant(next.zone, next.position)
	);

	// -- free tile
	if (occupant == csim::skOccupantSentinel) {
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
	if (!(otherIntent->next == position)) { return false; }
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

auto csim::characters_move_resolve(entt::registry & registry) -> void
{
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
				moved = impl_character_try_move(registry, character) || moved;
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
	}
}

auto csim::characters_schedule_add(Schedule const schedule) -> void
{
	// -- intent
	srat::array<ScheduleSection, 5> const intentSections {{
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<Tile>(),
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
	srat::array<ScheduleSection, 6> const resolveSections {{
		schedule_section_read<Tile>(),
		schedule_section_write<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
		schedule_section_write<Occupant>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-move-resolve",
			.sections = { resolveSections.ptr(), resolveSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_move_resolve(context.registry);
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
	}
	return hash;
}
