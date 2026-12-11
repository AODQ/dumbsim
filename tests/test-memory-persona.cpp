#include <sim/memory-persona.hpp>

#include <doctest/doctest.h>

static constexpr u8 skTestCuesNear = (
	static_cast<u8>(csim::MemoryPersonaCue::Face)
);

static
auto test_observation(
	u32 const entity,
	u16 const face,
	u8 const cues = skTestCuesNear
) -> csim::MemoryPersonaObservation
{
	return csim::MemoryPersonaObservation {
		.entity = entt::entity { entity },
		.appearance = {
			.face = face,
			.voice = 7u,
			.traits = {},
		},
		.cues = cues,
		.name = std::nullopt,
	};
}

TEST_CASE("memory persona [the same person is recognised again]") {
	// arrange
	csim::MemoryPersonaTable table;

	// act
	csim::MemoryPersona const first = (
		table.recognise(test_observation(1u, 10u), { 0u })
	);
	csim::MemoryPersona const again = (
		table.recognise(test_observation(1u, 10u), { 5u })
	);
	csim::MemoryPersona const other = (
		table.recognise(test_observation(2u, 20u), { 5u })
	);

	// check
	CHECK(again == first);
	CHECK(other != first);
	CHECK(table.personas().size() == 2u);
	CHECK(table.data(first).lastSeen.tick == 5u);
	CHECK(table.believedPersona(entt::entity { 2u }) == other);
}

TEST_CASE("memory persona [a name heard is remembered]") {
	// arrange
	csim::MemoryPersonaTable table;
	csim::MemoryPersona const stranger = (
		table.recognise(test_observation(1u, 10u), { 0u })
	);
	CHECK_FALSE(table.data(stranger).name.has_value());

	// act
	csim::MemoryPersonaObservation introduced = test_observation(1u, 10u);
	introduced.name = csim::CharacterName { .given = 3u, .family = 4u };
	csim::MemoryPersona const named = table.recognise(introduced, { 1u });

	// check
	CHECK(named == stranger);
	REQUIRE(table.data(named).name.has_value());
	CHECK(table.data(named).name->given == 3u);
}

TEST_CASE("memory persona [a different face is someone else]") {
	// arrange
	// -- believed to be entity 1, but now a different face shows up as them
	csim::MemoryPersonaTable table;
	csim::MemoryPersona const first = (
		table.recognise(test_observation(1u, 10u), { 0u })
	);

	// act
	csim::MemoryPersona const impostor = (
		table.recognise(test_observation(1u, 99u), { 1u })
	);

	// check
	CHECK(impostor != first);
	CHECK(table.personas().size() == 2u);
}

TEST_CASE("memory persona [forgotten handles stop being valid]") {
	// arrange
	csim::MemoryPersonaTable table;
	csim::MemoryPersona const forgotten = (
		table.recognise(test_observation(1u, 10u), { 0u })
	);

	// act
	table.forget(forgotten);
	csim::MemoryPersona const reused = (
		table.recognise(test_observation(2u, 20u), { 1u })
	);

	// check
	CHECK_FALSE(table.valid(forgotten));
	CHECK(table.valid(reused));
	CHECK(reused.index == forgotten.index);
	CHECK(table.personas().size() == 1u);
}

TEST_CASE("memory persona [guesses from afar change nothing]") {
	// arrange
	// -- someone known well, by a few traits
	using Trait = csim::CharacterTrait;
	csim::MemoryPersonaTable table;
	csim::MemoryPersonaObservation met = test_observation(1u, 10u);
	met.appearance.traits.set(Trait::Height, 4u);
	met.appearance.traits.set(Trait::Weight, 2u);
	met.appearance.traits.set(Trait::Skin, 1u);
	met.appearance.traits.set(Trait::Eyes, 2u);
	csim::MemoryPersona const known = table.recognise(met, { 0u });
	table.dataMut(known).familiarity = 2000u;

	// act
	// -- someone else who looks alike from here, and someone who doesn't
	csim::MemoryPersonaObservation alike = test_observation(2u, 20u, 0u);
	alike.appearance.traits.set(Trait::Height, 4u);
	alike.appearance.traits.set(Trait::Weight, 2u);
	alike.appearance.traits.set(Trait::Skin, 1u);
	csim::MemoryPersonaObservation different = alike;
	different.appearance.traits.set(Trait::Weight, 4u);

	// check
	CHECK(table.guess(alike) == known);
	CHECK_FALSE(table.guess(different).has_value());
	CHECK(table.data(known).believed == entt::entity { 1u });
	CHECK(table.data(known).appearance.traits.count() == 4u);

	// -- a stranger isn't taken for anyone by that little
	table.dataMut(known).familiarity = 0u;
	CHECK_FALSE(table.guess(alike).has_value());
}

TEST_CASE("memory persona [someone heard of is merged once introduced]") {
	// arrange
	// -- a face without a name, and a name without a face
	csim::MemoryPersonaTable table;
	csim::CharacterName const name { .given = 3u, .family = 4u };
	csim::MemoryPersona const heardOf = table.introduce(name, { 0u });
	csim::MemoryPersona const face = (
		table.recognise(test_observation(1u, 10u), { 1u })
	);
	CHECK(heardOf != face);
	CHECK(table.mergesTake().empty());

	// act
	csim::MemoryPersonaObservation introduced = test_observation(1u, 10u);
	introduced.name = name;
	csim::MemoryPersona const whole = table.recognise(introduced, { 2u });

	// check
	CHECK(whole == face);
	CHECK_FALSE(table.valid(heardOf));
	std::vector<csim::MemoryPersonaMerge> const merges = table.mergesTake();
	REQUIRE(merges.size() == 1u);
	CHECK(merges[0].into == face);
	CHECK(merges[0].from == heardOf);
	CHECK(table.named(name) == face);
}

TEST_CASE("memory persona [a voice alone doesn't give away a face]") {
	// arrange
	csim::MemoryPersonaTable table;
	u8 const voice = static_cast<u8>(csim::MemoryPersonaCue::Voice);
	csim::MemoryPersona const face = (
		table.recognise(test_observation(1u, 10u), { 0u })
	);

	// act
	// -- heard from behind, twice
	csim::MemoryPersona const heard = (
		table.recognise(test_observation(1u, 10u, voice), { 1u })
	);
	CHECK(heard != face);
	CHECK(table.recognise(test_observation(1u, 10u, voice), { 2u }) == heard);

	// -- until seen talking
	u8 const both = voice | skTestCuesNear;
	csim::MemoryPersona const whole = (
		table.recognise(test_observation(1u, 10u, both), { 3u })
	);
	CHECK(whole == face);
	CHECK_FALSE(table.valid(heard));
	CHECK(table.recognise(test_observation(1u, 10u, voice), { 4u }) == face);
}
