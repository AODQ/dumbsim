#include <shim/character-idle-region.hpp>

#include <sim/character-agenda.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>

auto csim::shim::characters_idle_return(
	CharactersIdleReturnInfo const & returnInfo
) -> void
{
	entt::registry & registry = returnInfo.registry;
	auto & idleRegions = registry.storage<CharacterComponentIdleRegion>();
	auto const & agendas = registry.storage<CharacterComponentAgenda>();
	entt::entity const * const characters = idleRegions.data();

	// -- REVIEW each character only writes its own path and movement
	executor_parallel_for(
		returnInfo.executor,
		static_cast<u32>(idleRegions.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				entt::entity const character = characters[index];
				bool const busy = (
					agendas.contains(character)
					&& agendas.get(character).current(returnInfo.timestamp)
				);
				if (busy) { continue; }

				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = returnInfo.worldSeed,
						.time = returnInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("shim-character-idle-return"),
					}
				);
				// REVIEW unreachable regions are retried next tick
				character_travel_to_region(
					CharacterTravelToRegionInfo {
						.registry = registry,
						.character = character,
						.region = idleRegions.get(character).region,
						.scratch = path_scratch_worker(worker),
						.stream = stream,
					}
				);
			}
		}
	);
}

auto csim::shim::characters_idle_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	srat::array<ScheduleSection, 7> const sections {{
		schedule_section_read<CharacterComponentIdleRegion>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "shim-character-idle-return",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_idle_return(
					CharactersIdleReturnInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
