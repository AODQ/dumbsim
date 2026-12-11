#include <sim/character-appearance.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-glance.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>
#include <sim/sampler.hpp>

#include <doctest/doctest.h>

using Kind = csim::CharacterDemeanourKind;

static
auto test_person(
	entt::registry & registry,
	csim::Zone const zone,
	i32v2 const position
) -> entt::entity
{
	entt::entity const person = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = zone, .position = position },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	registry.emplace<csim::CharacterComponentMemory>(person);
	registry.emplace<csim::CharacterComponentWatch>(person);
	registry.emplace<csim::CharacterComponentFollow>(person);
	registry.emplace<csim::CharacterComponentBurglar>(person);
	registry.emplace<csim::CharacterComponentWitness>(person);
	registry.emplace<csim::CharacterComponentSuspicion>(person);
	registry.emplace<csim::CharacterComponentGlance>(person);
	return person;
}

// has the one know the other's face
static
auto test_meet(
	entt::registry & registry,
	entt::entity const one,
	entt::entity const other
) -> csim::MemoryPersona
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = entt::to_integral(other),
			.tag = csim::hash_tag("test-demeanour"),
		}
	);
	return registry.get<csim::CharacterComponentMemory>(one).observe(
		csim::MemoryPersonaObservation {
			.entity = other,
			.appearance = csim::character_appearance_sample(stream),
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = std::nullopt,
		},
		{ 1u }
	);
}

static
auto test_zone() -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 20u, 5u },
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Concrete,
				.height = csim::TileHeight::Flat,
			},
		}
	);
}

TEST_CASE("demeanour [watching someone long enough tells what they do]") {
	// arrange
	// -- ana follows bob while cat looks on
	entt::registry registry;
	csim::Zone const zone = test_zone();
	entt::entity const ana = test_person(registry, zone, { 0, 0 });
	entt::entity const bob = test_person(registry, zone, { 5, 0 });
	entt::entity const cat = test_person(registry, zone, { 3, 3 });
	csim::MemoryPersona const stalker = test_meet(registry, cat, ana);
	csim::MemoryPersona const stalked = test_meet(registry, cat, bob);
	CHECK(csim::character_demeanour(registry, ana).kind == Kind::Calm);
	csim::character_suspect(registry, cat, ana, 100u, { 5u });
	CHECK(registry.get<csim::CharacterComponentMemory>(cat).episodes().empty());
	registry.get<csim::CharacterComponentFollow>(ana).target = bob;
	CHECK(csim::character_demeanour(registry, ana).kind == Kind::Following);

	// -- not at a glance
	csim::character_suspect(registry, cat, ana, 5u, { 10u });
	auto const & memory = registry.get<csim::CharacterComponentMemory>(cat);
	CHECK(memory.episodes().empty());

	// -- but in time
	csim::character_suspect(registry, cat, ana, 100u, { 20u });
	REQUIRE(memory.episodes().size() == 1u);
	csim::MemoryClaim const & claim = memory.episodes()[0].claim;
	CHECK(claim.action == csim::MemoryAction::Stalk);
	CHECK(claim.actors[0] == stalker);
	CHECK(claim.actors[1] == stalked);
	CHECK(memory.liking(stalker) < 0);

	// -- only once
	csim::character_suspect(registry, cat, ana, 100u, { 30u });
	CHECK(memory.episodes().size() == 1u);

	csim::crime_log_clear();
	csim::memory_events_clear();
	for (entt::entity const person : { ana, bob, cat }) {
		csim::character_destroy(registry, person);
	}
	csim::zone_destroy(zone);
}

TEST_CASE("demeanour [hanging about a house counts against them later]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = test_zone();
	entt::entity const thief = test_person(registry, zone, { 0, 0 });
	entt::entity const witness = test_person(registry, zone, { 5, 0 });
	test_meet(registry, witness, thief);
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(thief);
	burglar.stage = csim::BurglarStage::Casing;
	burglar.crime = 3u;
	burglar.lurking = true;
	CHECK(csim::character_demeanour(registry, thief).kind == Kind::Staring);
	burglar.peeked = true;
	CHECK(csim::character_demeanour(registry, thief).kind == Kind::Sneaking);

	// act
	csim::character_suspect(registry, witness, thief, 100u, { 10u });

	// check
	auto const & notices = (
		registry.get<csim::CharacterComponentWitness>(witness).notices
	);
	REQUIRE(notices.size() == 1u);
	CHECK(notices[0].crime == 3u);
	CHECK((notices[0].entity == thief));
	CHECK_FALSE(notices[0].inside);

	csim::crime_log_clear();
	csim::memory_events_clear();
	csim::character_destroy(registry, thief);
	csim::character_destroy(registry, witness);
	csim::zone_destroy(zone);
}

TEST_CASE("glance [a spark is mutual]") {
	u32 sparks = 0u;
	for (u32 id = 1u; id <= 200u; ++id) {
		entt::entity const a { id };
		entt::entity const b { id + 500u };
		CHECK(csim::character_spark(a, b) == csim::character_spark(b, a));
		sparks += csim::character_spark(a, b) ? 1u : 0u;
	}
	CHECK(sparks > 60u);
	CHECK(sparks < 140u);
}
