#include <shim/character-idle-region.hpp>

#include <sim/character-communication.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-transit.hpp>
#include <sim/character-watch.hpp>
#include <sim/character-activity.hpp>
#include <sim/character.hpp>
#include <sim/character-inventory.hpp>
#include <sim/door.hpp>
#include <sim/sampler.hpp>

auto csim::shim::characters_idle_return(
	CharactersIdleReturnInfo const & returnInfo
) -> void
{
	entt::registry & registry = returnInfo.registry;
	auto & idleRegions = registry.storage<CharacterComponentIdleRegion>();
	auto const & agendas = registry.storage<CharacterComponentAgenda>();
	auto const & conversations = (
		registry.storage<CharacterComponentConversation>()
	);
	entt::entity const * const characters = idleRegions.data();

	executor_parallel_for(
		returnInfo.executor,
		static_cast<u32>(idleRegions.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				entt::entity const character = characters[index];
				// -- check if character is busy
				bool const busy = (
					agendas.contains(character)
					&& agendas.get(character).agendaAtTimestamp(returnInfo.timestamp)
				);
				if (busy) { continue; }
				if (character_following(registry, character)) { continue; }
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const passedOut = (
					activity && activity->kind == CharacterActivityKind::PassedOut
				);
				if (passedOut) { continue; }

				// -- check if character is talking
				bool const talking = (
					conversations.contains(character)
					&& conversations.get(character).conversation.id != 0u
				);
				if (talking) { continue; }
				bool const due = (
					character_travel_due(
						registry,
						character,
						idleRegions.get(character).region,
						returnInfo.timestamp
					)
				);
				if (!due) { continue; }

				// -- prepare sample stream
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = returnInfo.worldSeed,
						.time = returnInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("shim-character-idle-return"),
					}
				);

				// -- travel to specific region
				// unreachable regions will be retried next tick
				character_travel_to_region(
					CharacterTravelToRegionInfo {
						.registry = registry,
						.character = character,
						.region = idleRegions.get(character).region,
						.scratch = path_scratch_worker(worker),
						.stream = stream,
						.timestamp = returnInfo.timestamp,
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
	srat::array<ScheduleSection, 15> const sections {{
		schedule_section_read<Door>(),
		schedule_section_read<CharacterComponentInventory>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_write<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentIdleRegion>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentConversation>(),
		// the hours it has read, to not plan on a closed building
		schedule_section_read<CharacterComponentComms>(),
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
