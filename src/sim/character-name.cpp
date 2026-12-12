#include <sim/character-name.hpp>

#include <srat/core-array.hpp>

#include <string_view>
#include <vector>

// -----------------------------------------------------------------------------
// -- character name
// -----------------------------------------------------------------------------

auto csim::character_name_sample(SampleStream & stream) -> CharacterName
{
	return CharacterName {
		.given = static_cast<u16>(
			stream.nextU32Range(0u, character_name_given_count())
		),
		.family = static_cast<u16>(
			stream.nextU32Range(0u, character_name_family_count())
		),
	};
}

auto csim::character_name_unique(
	CharacterName const name,
	srat::slice<CharacterName const> const taken
) -> CharacterName
{
	u32 const givenCount = character_name_given_count();
	u32 const familyCount = character_name_family_count();
	std::vector<bool> used(givenCount * familyCount, false);
	for (CharacterName const other : taken) {
		used[other.family * givenCount + other.given] = true;
	}
	for (u32 step = 0u; step < givenCount * familyCount; ++step) {
		// -- another given name, then another family once those run out
		u32 const given = (name.given + step) % givenCount;
		u32 const family = (name.family + step / givenCount) % familyCount;
		CharacterName const candidate {
			.given = static_cast<u16>(given),
			.family = static_cast<u16>(family),
		};
		if (!used[family * givenCount + given]) { return candidate; }
	}
	SRAT_ASSERT(false && "every name is taken");
	return name;
}
