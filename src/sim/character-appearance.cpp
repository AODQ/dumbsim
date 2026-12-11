#include <sim/character-appearance.hpp>

auto csim::character_appearance_sample(
	SampleStream & stream
) -> CharacterAppearance
{
	return CharacterAppearance {
		.face = static_cast<u16>(stream.nextU32Range(0u, 1u << 16u)),
		.voice = static_cast<u16>(stream.nextU32Range(0u, 1u << 16u)),
		.traits = character_traits_sample(stream),
	};
}
