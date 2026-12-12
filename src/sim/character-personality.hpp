#pragma once

#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- character personality
// -----------------------------------------------------------------------------
// what someone is like

namespace csim
{
	// each from 0 to 100, with 50 being ordinary, though drinking can take it
	//   further
	struct CharacterPersonality {
		// how much irritation it takes to make them argue
		u8 patience = 50u;
		// how readily they disagree out loud, even with strangers
		u8 bluntness = 50u;
		// how readily they bring up what they think
		u8 outspokenness = 50u;
		// how little being irritated with someone makes them like them less
		u8 tolerance = 50u;
		// how quickly irritation wears off, and how readily they make up
		u8 forgiveness = 50u;
		// how much people they like or dislike sway them
		u8 allegiance = 50u;
		// how readily they talk to strangers and join in
		u8 sociability = 50u;
		// how well they hold their drink
		u8 resistance = 50u;
		// how carefully they look out for themselves and their things
		u8 cautiousness = 50u;
		// how much they put up with from whoever they are with, before they
		//   look elsewhere or leave
		u8 loyalty = 50u;
		// how much they want something lasting rather than a fling
		u8 romanticism = 50u;
	};

	struct CharacterComponentPersonality {
		CharacterPersonality value;
	};

	// returns a random personality, mostly ordinary
	[[nodiscard]]
	auto character_personality_sample(
		SampleStream & stream
	) -> CharacterPersonality;

	// returns the character's personality, an ordinary one if it has none
	[[nodiscard]]
	auto character_personality_base(
		entt::registry const & registry,
		entt::entity const character
	) -> CharacterPersonality;

	// returns what the character is like right now, drink included
	[[nodiscard]]
	auto character_personality(
		entt::registry const & registry,
		entt::entity const character
	) -> CharacterPersonality;

	// returns how the speaker comes across to a listener who hardly knows it,
	//   from -3 to 3
	[[nodiscard]]
	auto character_personality_impression(
		entt::registry const & registry,
		entt::entity const listener,
		entt::entity const speaker
	) -> i32;

	// returns how the listener feels about the speaker for no good reason, from
	//   -15 to 15 and mostly not much
	// always the same, for things like looks and swagger
	[[nodiscard]]
	auto character_personality_disposition(
		entt::entity const listener,
		entt::entity const speaker
	) -> i32;

	// returns how badly the two get along for being different, from 0 to 100
	[[nodiscard]]
	auto character_personality_friction(
		CharacterPersonality const & a,
		CharacterPersonality const & b
	) -> u32;
}
