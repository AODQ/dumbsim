#include <sim/character-personality.hpp>

#include <sim/character-appearance.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-mood.hpp>
#include <sim/memory-report.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>

auto csim::character_personality_sample(
	SampleStream & stream
) -> CharacterPersonality
{
	// -- the middle of two, so that extremes are rare
	auto const trait = [&]() {
		u32 const a = stream.nextU32Range(0u, 101u);
		u32 const b = stream.nextU32Range(0u, 101u);
		return static_cast<u8>((a + b) / 2u);
	};
	CharacterPersonality personality {};
	personality.patience = trait();
	personality.bluntness = trait();
	personality.outspokenness = trait();
	personality.tolerance = trait();
	personality.forgiveness = trait();
	personality.allegiance = trait();
	personality.sociability = trait();
	personality.resistance = trait();
	personality.cautiousness = trait();
	personality.loyalty = trait();
	personality.romanticism = trait();
	return personality;
}

auto csim::character_personality_base(
	entt::registry const & registry,
	entt::entity const character
) -> CharacterPersonality
{
	auto const * const personality = (
		registry.try_get<CharacterComponentPersonality>(character)
	);
	return personality ? personality->value : CharacterPersonality {};
}

// happiness below which people lose patience
static constexpr u32 skImplPersonalityUnhappy = 50u;

auto csim::character_personality(
	entt::registry const & registry,
	entt::entity const character
) -> CharacterPersonality
{
	CharacterPersonality personality = (
		character_personality_base(registry, character)
	);
	auto const less = [](u8 const trait, u32 const by) {
		return static_cast<u8>(trait - std::min<u32>(trait, by));
	};

	// -- tired of everyone
	if (character_hungover(registry, character)) {
		personality.patience = less(personality.patience, 25u);
		personality.sociability = less(personality.sociability, 25u);
	}

	// -- the less happy the sooner fed up
	u32 const happiness = character_happiness(registry, character);
	if (happiness < skImplPersonalityUnhappy) {
		personality.patience = less(
			personality.patience,
			skImplPersonalityUnhappy - happiness
		);
	}

	// -- or loud, soft, quick to anger and quick to make up
	u32 const drunk = character_intoxication(registry, character);
	if (drunk == 0u) { return personality; }
	auto const more = [](u8 const trait, u32 const by) {
		return static_cast<u8>(std::min(trait + by, 200u));
	};
	personality.sociability = more(personality.sociability, drunk);
	personality.outspokenness = more(personality.outspokenness, drunk / 2u);
	personality.forgiveness = more(personality.forgiveness, drunk / 2u);
	personality.bluntness = less(personality.bluntness, drunk / 2u);
	personality.patience = less(personality.patience, drunk / 2u);
	personality.resistance = less(personality.resistance, drunk / 3u);
	personality.cautiousness = less(personality.cautiousness, drunk / 2u);
	return personality;
}

// friction at which people take to each other, or don't
static constexpr u32 skImplPersonalityFits = 21u;
static constexpr u32 skImplPersonalityClashes = 27u;

// how drunk is drunk
static constexpr u32 skImplPersonalityDrunk = 30u;

// outfits there are to have a taste in
static constexpr u32 skImplPersonalityOutfits = 7u;

auto csim::character_personality_impression(
	entt::registry const & registry,
	entt::entity const listener,
	entt::entity const speaker
) -> i32
{
	CharacterPersonality const own = (
		character_personality_base(registry, listener)
	);
	CharacterPersonality const other = character_personality(registry, speaker);
	i32 impression = 0;

	// -- how alike they are
	u32 const friction = character_personality_friction(
		own,
		character_personality_base(registry, speaker)
	);
	if (friction <= skImplPersonalityFits) { impression += 1; }
	if (friction >= skImplPersonalityClashes) { impression -= 1; }

	// -- how it talks
	if (other.bluntness >= 60u && own.patience < 45u) { impression -= 1; }
	bool const speakerDrunk = (
		character_intoxication(registry, speaker) >= skImplPersonalityDrunk
	);
	bool const listenerDrunk = (
		character_intoxication(registry, listener) >= skImplPersonalityDrunk
	);
	bool const friendly = other.sociability >= 60u;
	if (friendly && speakerDrunk == listenerDrunk) { impression += 1; }
	if (speakerDrunk && !listenerDrunk && own.tolerance < 50u) {
		impression -= 1;
	}

	// -- how it looks, everyone having a taste of their own
	auto const * const appearance = (
		registry.try_get<CharacterComponentAppearance>(speaker)
	);
	if (appearance) {
		SampleStream taste = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = 0u,
				.time = 0u,
				.entity = entt::to_integral(listener),
				.tag = hash_tag("personality-taste"),
			}
		);
		u32 const loved = taste.nextU32Range(0u, skImplPersonalityOutfits);
		u32 const hated = taste.nextU32Range(0u, skImplPersonalityOutfits);
		u32 const outfit = (
			appearance->value.traits.get(CharacterTrait::Top) - 1u
		);
		if (outfit == loved) { impression += 1; }
		if (outfit == hated) { impression -= 1; }
	}
	return std::clamp(impression, -3, 3);
}

auto csim::character_personality_disposition(
	entt::entity const listener,
	entt::entity const speaker
) -> i32
{
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = entt::to_integral(speaker),
			.time = 0u,
			.entity = entt::to_integral(listener),
			.tag = hash_tag("personality-disposition"),
		}
	);
	i32 const a = static_cast<i32>(stream.nextU32Range(0u, 31u));
	i32 const b = static_cast<i32>(stream.nextU32Range(0u, 31u));
	return (a + b) / 2 - 15;
}

auto csim::character_personality_friction(
	CharacterPersonality const & a,
	CharacterPersonality const & b
) -> u32
{
	srat::array<i32, 6> const apart {{
		std::abs(a.patience - b.patience),
		std::abs(a.bluntness - b.bluntness),
		std::abs(a.outspokenness - b.outspokenness),
		std::abs(a.tolerance - b.tolerance),
		std::abs(a.forgiveness - b.forgiveness),
		std::abs(a.allegiance - b.allegiance),
	}};
	i32 total = 0;
	for (i32 const difference : apart) { total += difference; }
	return static_cast<u32>(total) / static_cast<u32>(apart.size());
}
