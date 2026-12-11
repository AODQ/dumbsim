#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentMood
// reads
//   CharacterComponentActivity, CharacterComponentConversation, Conversation,
//   CharacterComponentIntoxication, CharacterComponentPersonality
// parallel per character

// -----------------------------------------------------------------------------
// -- character mood
// -----------------------------------------------------------------------------
// how much company someone had lately, and how happy it is

namespace csim
{
	static constexpr u32 skCharacterMoodMax = 100'000u;

	struct CharacterComponentMood {
		// both in thousandths of a percent
		// grows while talking, and falls while alone
		u32 company { skCharacterMoodMax / 2u };
		u32 happiness { skCharacterMoodMax * 6u / 10u };
	};

	// how much company someone is comfortable with, in percent
	struct CharacterComfort {
		u32 low;
		u32 high;
	};

	[[nodiscard]]
	auto character_comfort(
		entt::registry const & registry,
		entt::entity const character
	) -> CharacterComfort;

	// return percentages, those without a mood being comfortable and content
	[[nodiscard]]
	auto character_company(
		entt::registry const & registry,
		entt::entity const character
	) -> u32;

	[[nodiscard]]
	auto character_happiness(
		entt::registry const & registry,
		entt::entity const character
	) -> u32;

	// returns how much the character would like to talk to someone, from 0 when
	//   it had enough to 2 when it is lonely
	[[nodiscard]]
	auto character_social_desire(
		entt::registry const & registry,
		entt::entity const character
	) -> f32;

	// returns how much talking goes on wherever the character is, from 0 to 1
	[[nodiscard]]
	auto character_social_place(
		entt::registry const & registry,
		entt::entity const character
	) -> f32;

	// makes the character happier or less so, in percent
	auto character_mood_shift(
		entt::registry & registry,
		entt::entity const character,
		i32 const change
	) -> void;

	auto characters_mood_schedule_add(Schedule const schedule) -> void;
}
