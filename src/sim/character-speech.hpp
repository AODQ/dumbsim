#pragma once

#include <sim/calendar.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character speech
// -----------------------------------------------------------------------------
// how characters react to speech they hear

namespace csim
{
	struct CharactersSpeechRespondInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// lets every character react to what it heard on the previous tick
	auto characters_speech_respond(
		CharactersSpeechRespondInfo const & respondInfo
	) -> void;

	// adds the character speech systems to the schedule
	auto characters_speech_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
