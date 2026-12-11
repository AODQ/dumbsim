#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-persona.hpp>
#include <sim/sampler.hpp>
#include <sim/schedule.hpp>

#include <srat/core-array.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- character stalk
// -----------------------------------------------------------------------------
// following people around to learn about them

namespace csim
{
	// a quirk, following random people until it can't stand them anymore
	struct CharacterComponentStalker {
		entt::entity target { entt::null };
		CalendarTimestamp since {};
		// when it next looks for someone, and goes after them
		CalendarTimestamp nextTarget {};
		CalendarTimestamp nextFollow {};
	};

	struct CharacterStalkSeekInfo {
		entt::registry & registry;
		entt::entity character;
		entt::entity target;
		CalendarTimestamp timestamp;
	};

	// goes after the target if in sight, or wherever it is likely to be, when
	//   there is nothing else to do
	// returns true if it did
	auto character_stalk_seek(CharacterStalkSeekInfo const & seekInfo) -> bool;

	// returns anyone the character knows of and doesn't live with, other than
	//   those excluded, or entt::null
	[[nodiscard]]
	auto character_stalk_pick(
		entt::registry const & registry,
		entt::entity const character,
		srat::slice<entt::entity const> const excluded,
		SampleStream & stream
	) -> entt::entity;

	// lets stalkers outside of cults go about it, those inside have their own
	//   reasons
	auto characters_stalk_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
