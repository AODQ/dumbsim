#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>

#include <doctest/doctest.h>

static
auto test_mood_person(
	entt::registry & registry,
	u8 const sociability,
	u32 const company
) -> entt::entity
{
	entt::entity const character = registry.create();
	csim::CharacterPersonality personality {};
	personality.sociability = sociability;
	registry.emplace<csim::CharacterComponentPersonality>(
		character,
		csim::CharacterComponentPersonality { .value = personality }
	);
	csim::CharacterComponentMood mood {};
	mood.company = company * 1000u;
	registry.emplace<csim::CharacterComponentMood>(character, mood);
	return character;
}

TEST_CASE("character mood [some need more company than others]") {
	entt::registry registry;
	entt::entity const shy = test_mood_person(registry, 10u, 50u);
	entt::entity const outgoing = test_mood_person(registry, 90u, 50u);
	csim::CharacterComfort const little = csim::character_comfort(registry, shy);
	csim::CharacterComfort const lots = (
		csim::character_comfort(registry, outgoing)
	);
	CHECK(little.high < lots.low);
	CHECK(little.low > 0u);
	CHECK(lots.high < 100u);

	// -- the same company is too much for one and too little for the other
	CHECK(csim::character_social_desire(registry, shy) == 0.0f);
	CHECK(csim::character_social_desire(registry, outgoing) > 1.0f);
}

TEST_CASE("character mood [the unhappy lose patience]") {
	entt::registry registry;
	entt::entity const character = test_mood_person(registry, 50u, 50u);
	u8 const before = csim::character_personality(registry, character).patience;
	csim::character_mood_shift(registry, character, -40);
	CHECK(csim::character_happiness(registry, character) == 20u);
	CHECK(
		csim::character_personality(registry, character).patience < before
	);
	csim::character_mood_shift(registry, character, -90);
	CHECK(csim::character_happiness(registry, character) == 0u);
}
