#include <sim/character-traits.hpp>
#include <sim/sampler.hpp>

#include <doctest/doctest.h>

#include <array>

using Trait = csim::CharacterTrait;

static
auto test_stream(u64 const entity) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = entity,
			.tag = csim::hash_tag("test-traits"),
		}
	);
}

TEST_CASE("character traits [only what is known of both is compared]") {
	csim::CharacterTraits a {};
	csim::CharacterTraits b {};
	a.set(Trait::Height, 4u);
	a.set(Trait::Eyes, 2u);
	b.set(Trait::Height, 4u);
	b.set(Trait::Beard, 3u);
	CHECK(a.agrees(b));
	CHECK(a.shared(b) == 1u);
	CHECK(a.count() == 2u);

	// -- until something differs
	b.set(Trait::Eyes, 1u);
	CHECK_FALSE(a.agrees(b));

	// -- learning adds and replaces
	a.learn(b);
	CHECK(a.get(Trait::Eyes) == 1u);
	CHECK(a.get(Trait::Beard) == 3u);
	CHECK(a.count() == 3u);
	CHECK(a.agrees(b));
}

TEST_CASE("character traits [everyone has all of them, most of them young]") {
	std::array<u32, 8> ages {};
	for (u64 index = 0u; index < 2000u; ++index) {
		csim::SampleStream stream = test_stream(index);
		csim::CharacterTraits const traits = (
			csim::character_traits_sample(stream)
		);
		REQUIRE(traits.count() == csim::skCharacterTraitCount);
		for (u32 trait = 0u; trait < csim::skCharacterTraitCount; ++trait) {
			auto const kind = static_cast<Trait>(trait);
			REQUIRE(traits.get(kind) <= csim::character_trait_value_count(kind));
		}
		ages[traits.get(Trait::Age)] += 1u;
	}
	CHECK(ages[0] == 0u);
	CHECK(ages[2] + ages[3] > 1200u);
	CHECK(ages[5] > 0u);
	CHECK(ages[5] < 250u);
}

TEST_CASE("character traits [families look alike]") {
	u32 alike = 0u;
	u32 strangers = 0u;
	for (u64 index = 0u; index < 200u; ++index) {
		csim::SampleStream stream = test_stream(index);
		csim::CharacterTraits const family = (
			csim::character_traits_sample(stream)
		);
		csim::CharacterTraits const a = csim::character_traits_sample(stream);
		csim::CharacterTraits const b = csim::character_traits_sample(stream);
		auto const relate = [&](csim::CharacterTraits const & traits) {
			return csim::character_traits_relate(traits, family, stream);
		};
		auto const same = [](
			csim::CharacterTraits const & one,
			csim::CharacterTraits const & other
		) {
			return (
				one.get(Trait::HairColor) == other.get(Trait::HairColor)
				&& one.get(Trait::Eyes) == other.get(Trait::Eyes)
			);
		};
		alike += same(relate(a), relate(b)) ? 1u : 0u;
		strangers += same(a, b) ? 1u : 0u;
	}
	CHECK(alike > strangers * 2u);
}
