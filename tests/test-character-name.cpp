#include <sim/character-name.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

TEST_CASE("character name [unique, within the family until it runs out]") {
	// arrange
	csim::CharacterName const wanted { .given = 5u, .family = 2u };
	std::vector<csim::CharacterName> taken {};

	// act
	for (u32 count = 0u; count < 65u; ++count) {
		taken.emplace_back(
			csim::character_name_unique(wanted, { taken.data(), taken.size() })
		);
	}

	// check
	CHECK(taken[0] == wanted);
	for (usize index = 0u; index < taken.size(); ++index) {
		CHECK(std::ranges::count(taken, taken[index]) == 1);
		CHECK((taken[index].family == wanted.family) == (index < 64u));
	}
}
