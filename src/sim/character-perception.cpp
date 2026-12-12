#include <sim/character-perception.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-facing.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- character perception
// -----------------------------------------------------------------------------

auto csim::CharacterComponentPerception::sees(
	entt::entity const character
) const -> bool
{
	return std::ranges::binary_search(
		implVisible,
		entt::to_integral(character),
		{},
		[](entt::entity const entity) { return entt::to_integral(entity); }
	);
}

auto csim::CharacterComponentPerception::visibleCharacters(
) const -> srat::slice<entt::entity const>
{
	if (implVisible.empty()) { return {}; }
	return { implVisible.data(), implVisible.size() };
}

auto csim::CharacterComponentPerception::assignVisibleCharacters(
	std::vector<entt::entity> && characters
) -> void
{
	implVisible = std::move(characters);
	std::ranges::sort(
		implVisible,
		{},
		[](entt::entity const entity) { return entt::to_integral(entity); }
	);
}

auto csim::character_perception_ahead(
	i32v2 const facing,
	i32v2 const offset
) -> bool
{
	return facing.x * offset.x + facing.y * offset.y >= 0;
}

// -----------------------------------------------------------------------------
// -- character perceive
// -----------------------------------------------------------------------------

struct ImplCharacterSighting {
	entt::entity character;
	csim::ZonePosition position;
};

// returns the cell the position is in, where everyone in sight of it is in
//   that cell or one next to it
static
auto impl_perception_cell(i32v2 const position) -> i32v2
{
	return {
		position.x / csim::skCharacterSightRadius,
		position.y / csim::skCharacterSightRadius,
	};
}

static
auto impl_perception_cell_key(
	csim::Zone const zone,
	i32v2 const cell
) -> u64
{
	u64 const x = static_cast<u32>(cell.x);
	u64 const y = static_cast<u32>(cell.y);
	return csim::hash_u64_combine(zone.id, x | y << 32u);
}

auto csim::characters_perceive(
	CharactersPerceiveInfo const & perceiveInfo
) -> void
{
	entt::registry & registry = perceiveInfo.registry;

	// -- every character that can be seen
	std::vector<ImplCharacterSighting> candidates;
	auto const & positions = registry.storage<CharacterComponentPosition>();
	for (
		auto const [character, position]
		: registry.view<CharacterComponentPosition>().each()
	) {
		candidates.emplace_back(
			ImplCharacterSighting {
				.character = character,
				.position = position.value,
			}
		);
	}

	// -- sorted into cells as wide as anyone can see
	std::unordered_map<u64, std::vector<ImplCharacterSighting>> cells {};
	for (ImplCharacterSighting const & candidate : candidates) {
		i32v2 const cell = impl_perception_cell(candidate.position.position);
		cells[impl_perception_cell_key(candidate.position.zone, cell)]
			.emplace_back(candidate);
	}

	// -- each perceiver only writes its own perception
	auto & perceptions = registry.storage<CharacterComponentPerception>();
	entt::entity const * const perceivers = perceptions.data();
	executor_parallel_for(
		perceiveInfo.executor,
		static_cast<u32>(perceptions.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- perceiver
				entt::entity const perceiver = perceivers[index];

				// -- nobody, while unconscious
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(perceiver)
				);
				bool const unconscious = (
					activity
					&& character_activity_unconscious(activity->kind)
				);
				if (unconscious) {
					perceptions.get(perceiver).assignVisibleCharacters({});
					continue;
				}

				// -- where it looks from
				ZonePosition const eye = positions.get(perceiver).value;
				auto const * const facing = (
					registry.try_get<CharacterComponentFacing>(perceiver)
				);
				i32v2 const ahead = facing ? facing->direction : i32v2 { 0, 0 };
				i32 const radius = (
					character_perception_sight_radius(registry, perceiver)
				);
				i32 const radiusSq = radius * radius;

				// -- candidates in the same zone, ahead, in range and in sight
				std::vector<entt::entity> visible;
				auto const look = [&](ImplCharacterSighting const & candidate) {
					if (candidate.character == perceiver) { return; }
					if (candidate.position.zone.id != eye.zone.id) { return; }
					i32v2 const offset = candidate.position.position - eye.position;
					if (offset.x * offset.x + offset.y * offset.y > radiusSq) {
						return;
					}
					if (!character_perception_ahead(ahead, offset)) { return; }
					bool const inSight = (
						zone_line_of_sight(
							eye.zone,
							eye.position,
							candidate.position.position
						)
					);
					if (inSight) { visible.emplace_back(candidate.character); }
				};
				i32v2 const middle = impl_perception_cell(eye.position);
				for (u32 around = 0u; around < 9u; ++around) {
					i32v2 const cell = middle + i32v2 {
						static_cast<i32>(around % 3u) - 1,
						static_cast<i32>(around / 3u) - 1,
					};
					auto const found = (
						cells.find(
							impl_perception_cell_key(eye.zone, cell)
						)
					);
					if (found == cells.end()) { continue; }
					for (ImplCharacterSighting const & candidate : found->second) {
						look(candidate);
					}
				}

				// -- store
				perceptions.get(perceiver).assignVisibleCharacters(
					std::move(visible)
				);
			}
		}
	);
}

auto csim::character_perception_sight_radius(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	return (
		skCharacterSightRadius
		* character_phone_sight_percent(registry, character)
		/ 100
	);
}

auto csim::characters_perception_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	// those on the phone see less far
	srat::array<ScheduleSection, 6> const sections {{
		schedule_section_read<CharacterComponentComms>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentFacing>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_write<CharacterComponentPerception>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-perceive",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_perceive(
					CharactersPerceiveInfo {
						.registry = context.registry,
						.executor = context.executor,
					}
				);
			},
		}
	);
}
