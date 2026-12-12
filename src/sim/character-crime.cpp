#include <sim/character-crime.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

// -----------------------------------------------------------------------------
// -- crime system
// -----------------------------------------------------------------------------

auto csim::characters_crime_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 26> const sections {{
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_write<CharacterComponentInclination>(),
		schedule_section_read<Tile>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<Venue>(),
		schedule_section_read<Household>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_append<SpeechAction>(),
		schedule_section_write<MemoryEvent>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<Crime>(),
		schedule_section_write<CharacterComponentBurglar>(),
		schedule_section_write<CharacterComponentWitness>(),
		schedule_section_write<CharacterComponentInvestigation>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-crime",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_inclination_drift(context.registry, context.timestamp);
				characters_burglary_update(context, worldSeed);
				characters_investigation_update(
					context.registry,
					context.timestamp
				);
			},
		}
	);
}
