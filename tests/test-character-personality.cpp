#include <sim/character-personality.hpp>

#include <doctest/doctest.h>

TEST_CASE("character personality [mostly ordinary, within bounds]") {
	// act
	csim::SampleStream stream { .state = 5u };
	u32 ordinary = 0u;
	for (u32 index = 0u; index < 500u; ++index) {
		csim::CharacterPersonality const personality = (
			csim::character_personality_sample(stream)
		);
		CHECK(personality.patience <= 100u);
		bool const middling = (
			personality.allegiance >= 25u && personality.allegiance <= 75u
		);
		ordinary += middling ? 1u : 0u;
	}

	// check
	CHECK(ordinary > 300u);
	CHECK(ordinary < 480u);
}

TEST_CASE("character personality [the more different the more friction]") {
	csim::CharacterPersonality const a {};
	csim::CharacterPersonality alike {};
	alike.patience = 56u;
	csim::CharacterPersonality opposite {};
	opposite.patience = 100u;
	opposite.bluntness = 0u;
	opposite.tolerance = 0u;
	CHECK(csim::character_personality_friction(a, a) == 0u);
	CHECK(csim::character_personality_friction(a, alike) == 1u);
	CHECK(csim::character_personality_friction(a, opposite) == 25u);
	CHECK(csim::character_personality_friction(opposite, a) == 25u);
}
