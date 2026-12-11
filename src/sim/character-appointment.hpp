#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterAppointment, CharacterComponentMemory, CharacterComponentAgenda,
//   MemoryEvent, CommsMessage
// reads
//   CharacterComponentPosition, CharacterComponentJob, Household

// -----------------------------------------------------------------------------
// -- character appointment
// -----------------------------------------------------------------------------
// people expecting each other somewhere, who mind when someone isn't there

namespace csim
{
	struct CharacterAppointment {
		ZoneRegion region;
		CalendarTimestamp start;
		CalendarDuration length;
		// everyone who said they would come, the host first
		std::vector<entt::entity> people;
	};

	// those who made it are asked about the others a while after it starts
	auto character_appointment_add(
		CharacterAppointment const & appointment
	) -> void;

	auto character_appointments_clear() -> void;

	// returns how late one may be for something that long before it counts,
	//   a sixteenth of it rounded up to five minutes
	// lets whoever works beside the character mind that it isn't there
	auto character_work_absence_notice(
		entt::registry & registry,
		entt::entity const character,
		CalendarTimestamp const timestamp
	) -> void;

	[[nodiscard]]
	auto character_appointment_grace(
		CalendarDuration const length
	) -> CalendarDuration;

	struct CharactersAppointmentInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// index of the calling worker, from executor_worker_index
		u32 worker;
	};

	// has every household's leader plan dinner for whoever has time, each
	//   morning
	auto characters_dinner_plan(
		CharactersAppointmentInfo const & appointmentInfo
	) -> void;

	// lets people notice who didn't show up, and who is late for work
	auto characters_absence_notice(
		CharactersAppointmentInfo const & appointmentInfo
	) -> void;

	// adds the appointment systems to the schedule
	auto characters_appointment_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
