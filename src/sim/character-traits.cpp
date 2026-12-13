#include <sim/character-traits.hpp>

#include <srat/core-array.hpp>

#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplTraitValue {
	std::string_view name;
	// how common it is, compared to the others
	u32 weight;
};

using ImplTraitValues = srat::array<ImplTraitValue, 7>;

// every trait's values, the first being 1
static
auto impl_trait_values(csim::CharacterTrait const trait) -> ImplTraitValues const &
{
	static constexpr srat::array<ImplTraitValues, csim::skCharacterTraitCount>
	skValues {{
		// -- body
		{{
			{ "tiny", 4u }, { "short", 22u }, { "of average height", 46u },
			{ "tall", 23u }, { "towering", 5u }, {}, {},
		}},
		{{
			{ "skinny", 6u }, { "thin", 24u }, { "of average build", 44u },
			{ "heavy", 21u }, { "huge", 5u }, {}, {},
		}},
		{{
			{ "upright", 30u }, { "relaxed", 48u }, { "hunched", 14u },
			{ "limping", 4u }, { "bouncy", 4u }, {}, {},
		}},
		{{
			{ "very young", 12u }, { "young", 34u }, { "middle-aged", 34u },
			{ "older", 14u }, { "elderly", 6u }, {}, {},
		}},
		{{
			{ "pale", 14u }, { "fair", 30u }, { "olive", 18u }, { "tan", 16u },
			{ "brown", 13u }, { "dark", 9u }, {},
		}},
		// -- clothes
		{{
			{ "no hat", 72u }, { "cap", 10u }, { "hat", 10u }, { "hood", 5u },
			{ "beanie", 3u }, {}, {},
		}},
		{{
			{ "black", 24u }, { "brown", 32u }, { "blonde", 20u },
			{ "red", 7u }, { "grey", 12u }, { "white", 5u }, {},
		}},
		{{
			{ "black", 20u }, { "white", 18u }, { "grey", 18u },
			{ "brown", 14u }, { "red", 9u }, { "blue", 13u }, { "green", 8u },
		}},
		{{
			{ "black", 26u }, { "white", 6u }, { "grey", 20u },
			{ "brown", 20u }, { "red", 3u }, { "blue", 20u }, { "green", 5u },
		}},
		{{
			{ "bald", 8u }, { "short", 40u }, { "medium", 28u }, { "long", 24u },
			{}, {}, {},
		}},
		{{
			{ "plain", 50u }, { "smart", 22u }, { "scruffy", 16u },
			{ "sporty", 12u }, {}, {}, {},
		}},
		// -- face
		{{
			{ "no scar", 93u }, { "scarred cheek", 3u }, { "scarred brow", 2u },
			{ "scarred lip", 2u }, {}, {}, {},
		}},
		{{
			{ "no glasses", 72u }, { "glasses", 24u }, { "dark glasses", 4u },
			{}, {}, {}, {},
		}},
		{{
			{ "no beard", 66u }, { "stubble", 12u }, { "moustache", 8u },
			{ "beard", 14u }, {}, {}, {},
		}},
		{{
			{ "oval face", 34u }, { "round face", 22u }, { "square face", 18u },
			{ "gaunt face", 12u }, { "narrow face", 14u }, {}, {},
		}},
		{{
			{ "ordinary nose", 48u }, { "small nose", 20u }, { "large nose", 18u },
			{ "crooked nose", 8u }, { "hooked nose", 6u }, {}, {},
		}},
		{{
			{ "brown eyes", 46u }, { "blue eyes", 22u }, { "green eyes", 12u },
			{ "grey eyes", 8u }, { "hazel eyes", 12u }, {}, {},
		}},
		// -- voice
		{{
			{ "deep voice", 26u }, { "ordinary voice", 44u },
			{ "high voice", 22u }, { "raspy voice", 8u }, {}, {}, {},
		}},
		{{
			{ "local accent", 66u }, { "northern accent", 12u },
			{ "foreign accent", 12u }, { "posh accent", 10u }, {}, {}, {},
		}},
	}};
	return skValues[static_cast<u32>(trait)];
}

// chance of taking after the family
static constexpr f32 skImplTraitsFamilyChance = 0.65f;

// returns true if it runs in families
static
auto impl_trait_inherited(csim::CharacterTrait const trait) -> bool
{
	switch (trait) {
		case csim::CharacterTrait::Height:
		case csim::CharacterTrait::Skin:
		case csim::CharacterTrait::HairColor:
		case csim::CharacterTrait::FaceShape:
		case csim::CharacterTrait::Nose:
		case csim::CharacterTrait::Eyes:
		case csim::CharacterTrait::Accent:
			return true;
		case csim::CharacterTrait::Weight:
		case csim::CharacterTrait::Posture:
		case csim::CharacterTrait::Age:
		case csim::CharacterTrait::Hat:
		case csim::CharacterTrait::Top:
		case csim::CharacterTrait::Bottom:
		case csim::CharacterTrait::HairLength:
		case csim::CharacterTrait::Style:
		case csim::CharacterTrait::Scar:
		case csim::CharacterTrait::Glasses:
		case csim::CharacterTrait::Beard:
		case csim::CharacterTrait::Pitch:
			return false;
	}
	return false;
}

// -----------------------------------------------------------------------------
// -- character traits
// -----------------------------------------------------------------------------

auto csim::character_traits_sample(SampleStream & stream) -> CharacterTraits
{
	CharacterTraits traits {};
	for (u32 index = 0u; index < skCharacterTraitCount; ++index) {
		auto const trait = static_cast<CharacterTrait>(index);
		ImplTraitValues const & values = impl_trait_values(trait);
		u32 total = 0u;
		for (ImplTraitValue const & value : values) { total += value.weight; }
		u32 pick = stream.nextU32Range(0u, total);
		for (u32 value = 0u; value < values.size(); ++value) {
			if (pick < values[value].weight) {
				traits.set(trait, value + 1u);
				break;
			}
			pick -= values[value].weight;
		}
	}
	return traits;
}

auto csim::character_traits_relate(
	CharacterTraits const & traits,
	CharacterTraits const & family,
	SampleStream & stream
) -> CharacterTraits
{
	CharacterTraits related = traits;
	for (u32 index = 0u; index < skCharacterTraitCount; ++index) {
		auto const trait = static_cast<CharacterTrait>(index);
		if (!impl_trait_inherited(trait)) { continue; }
		if (!stream.nextChance(skImplTraitsFamilyChance)) { continue; }
		related.set(trait, family.get(trait));
	}
	return related;
}

auto csim::character_trait_value_name(
	CharacterTrait const trait,
	u32 const value
) -> std::string_view
{
	if (value == 0u) { return "unknown"; }
	return impl_trait_values(trait)[value - 1u].name;
}

auto csim::character_trait_phrase(
	CharacterTrait const trait,
	u32 const value
) -> std::string
{
	std::string_view const name = character_trait_value_name(trait, value);
	switch (trait) {
		case CharacterTrait::Skin: return std::format("{} skin", name);
		case CharacterTrait::HairColor: return std::format("{} hair", name);
		case CharacterTrait::Top: return std::format("a {} top", name);
		case CharacterTrait::Bottom: return std::format("{} trousers", name);
		case CharacterTrait::HairLength:
			return value == 1u ? std::string { name }
				: std::format("{} hair", name);
		case CharacterTrait::Style: return std::format("{} clothes", name);
		case CharacterTrait::FaceShape: return std::format("a {} face", name);
		case CharacterTrait::Nose: return std::format("a {} nose", name);
		case CharacterTrait::Eyes: return std::format("{} eyes", name);
		case CharacterTrait::Pitch: return std::format("a {} voice", name);
		case CharacterTrait::Accent: return std::format("a {} accent", name);
		case CharacterTrait::Height:
		case CharacterTrait::Weight:
		case CharacterTrait::Posture:
		case CharacterTrait::Age:
		case CharacterTrait::Hat:
		case CharacterTrait::Scar:
		case CharacterTrait::Glasses:
		case CharacterTrait::Beard:
			break;
	}
	return std::string { name };
}

auto csim::character_trait_value_count(CharacterTrait const trait) -> u32
{
	u32 count = 0u;
	for (ImplTraitValue const & value : impl_trait_values(trait)) {
		count += value.weight > 0u ? 1u : 0u;
	}
	return count;
}
