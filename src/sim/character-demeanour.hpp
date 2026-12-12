#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-event.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentSuspicion, CharacterComponentMemory, MemoryEvent,
//   CharacterComponentWitness
// reads
//   CharacterComponentWatch, CharacterComponentFollow,
//   CharacterComponentBurglar, CharacterComponentPerception,
//   CharacterComponentPosition

// -----------------------------------------------------------------------------
// -- character demeanour
// -----------------------------------------------------------------------------
// how people come across, and others working out what they are up to

namespace csim
{
	enum struct CharacterDemeanourKind : u8 {
		Calm,
		// going after someone
		Following,
		// staring at a house
		Staring,
		// about to break in somewhere, or looking in
		Sneaking,
		Fleeing,
		// standing in someone else's yard
		Trespassing,
	};

	struct CharacterDemeanour {
		CharacterDemeanourKind kind { CharacterDemeanourKind::Calm };
		// who it is about, or entt::null
		entt::entity subject { entt::null };
		// the house it is about, if any
		std::optional<WorldSite> site {};
	};

	// returns how the character comes across to anyone watching closely
	[[nodiscard]]
	auto character_demeanour(
		entt::registry const & registry,
		entt::entity const character
	) -> CharacterDemeanour;

	struct CharacterSuspicion {
		entt::entity who;
		CharacterDemeanourKind kind;
		entt::entity subject;
		// watched for so far, longer when far away
		u32 ticks;
		// figured out what they are up to
		bool known;
		CalendarTimestamp last;
	};

	struct CharacterComponentSuspicion {
		std::vector<CharacterSuspicion> suspicions;
		// what others remember it being up to last
		MemoryEvent event {};
		CharacterDemeanour eventOf {};
	};

	// lets the character get closer to what someone is up to, if anything
	auto character_suspect(
		entt::registry & registry,
		entt::entity const character,
		entt::entity const other,
		u32 const ticks,
		CalendarTimestamp const now
	) -> void;

	// adds the demeanour system to the schedule
	auto characters_demeanour_schedule_add(Schedule const schedule) -> void;
}
