#include <scenario/scenario.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-cult.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/executor.hpp>
#include <sim/faith.hpp>
#include <sim/sampler.hpp>

#include <doctest/doctest.h>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- helpers
// -----------------------------------------------------------------------------

struct TestCult {
	entt::registry registry;
	csim::Zone zone;
	entt::entity leader;
	entt::entity other;
};

static
auto test_cult_person(TestCult & test, i32v2 const at) -> entt::entity
{
	entt::entity const character = csim::character_create(
		test.registry,
		csim::CharacterCreateInfo {
			.position = { .zone = test.zone, .position = at },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	test.registry.emplace<csim::CharacterComponentMemory>(character);
	test.registry.emplace<csim::CharacterComponentCult>(character);
	test.registry.emplace<csim::CharacterComponentFaith>(
		character,
		csim::CharacterComponentFaith { .faith = csim::Faith::Tide, .church = {} }
	);

	// -- someone who may well join
	csim::CharacterPersonality personality {};
	personality.allegiance = 70u;
	personality.bluntness = 30u;
	test.registry.emplace<csim::CharacterComponentPersonality>(
		character,
		csim::CharacterComponentPersonality { .value = personality }
	);
	return character;
}

// lets one know the other well, and like them as much
static
auto test_cult_meet(
	TestCult & test,
	entt::entity const character,
	entt::entity const other,
	i8 const liking
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = entt::to_integral(other),
			.tag = csim::hash_tag("test-cult"),
		}
	);
	auto & memory = test.registry.get<csim::CharacterComponentMemory>(character);
	csim::MemoryPersona const persona = memory.observe(
		csim::MemoryPersonaObservation {
			.entity = other,
			.appearance = csim::character_appearance_sample(stream),
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = std::nullopt,
		},
		{}
	);
	memory.personaFamiliarize(persona, 1500u);
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		persona,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Conversation,
			.change = liking,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
}

static
auto test_cult_create(TestCult & test, i8 const liking) -> void
{
	test.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "cult",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 10u, 10u },
			.fill = {},
		}
	);
	test.leader = test_cult_person(test, { 2, 2 });
	test.other = test_cult_person(test, { 4, 2 });
	(void)csim::cult_create(
		csim::CultCreateInfo {
			.registry = test.registry,
			.name = "the Test Circle",
			.leader = test.leader,
			.worldSeed = 1u,
		}
	);
	test_cult_meet(test, test.leader, test.other, 30);
	test_cult_meet(test, test.other, test.leader, liking);
}

static
auto test_cult_destroy(TestCult & test) -> void
{
	csim::cults_clear();
	csim::memory_events_clear();
	csim::zone_destroy(test.zone);
}

static
auto test_cult_invite(
	TestCult & test,
	entt::entity const recruiter,
	entt::entity const target
) -> void
{
	csim::character_cult_invite(
		csim::CharacterCultInviteInfo {
			.registry = test.registry,
			.recruiter = recruiter,
			.target = target,
			.timestamp = { 100u },
		}
	);
}

static
auto test_cult_liking(
	TestCult const & test,
	entt::entity const character,
	entt::entity const other
) -> i32
{
	auto const & memory = (
		test.registry.get<csim::CharacterComponentMemory>(character)
	);
	return memory.liking(*memory.personas().believedPersona(other));
}

// -----------------------------------------------------------------------------
// -- tests
// -----------------------------------------------------------------------------

TEST_CASE("character cult [a friend joins, and they grow close]") {
	TestCult test;
	test_cult_create(test, 30);

	// -- once it knows they share a faith
	auto const ready = [&]() {
		return csim::character_cult_ready(test.registry, test.leader, test.other);
	};
	CHECK_FALSE(ready());
	auto & memory = (
		test.registry.get<csim::CharacterComponentMemory>(test.leader)
	);
	memory.believe(
		*memory.personas().believedPersona(test.other),
		csim::Faith::Tide,
		70,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Worship,
			.change = 0,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
	CHECK(ready());
	test_cult_invite(test, test.leader, test.other);
	csim::CultData const & data = csim::cult_data(csim::cults()[0]);
	CHECK(data.members.size() == 2u);
	CHECK(test_cult_liking(test, test.other, test.leader) > 60);
	CHECK(test_cult_liking(test, test.leader, test.other) > 60);
	CHECK(
		test.registry.get<csim::CharacterComponentCult>(test.other).meeting
		.has_value()
	);
	test_cult_destroy(test);
}

TEST_CASE("character cult [someone who can't stand them turns hostile]") {
	TestCult test;
	test_cult_create(test, -30);
	test_cult_invite(test, test.leader, test.other);
	CHECK(csim::cult_data(csim::cults()[0]).members.size() == 1u);
	CHECK(test_cult_liking(test, test.other, test.leader) < -50);
	CHECK(test_cult_liking(test, test.leader, test.other) < 0);

	// -- and has something to tell
	auto const & memory = (
		test.registry.get<csim::CharacterComponentMemory>(test.other)
	);
	REQUIRE(memory.episodes().size() == 1u);
	CHECK(memory.episodes()[0].claim.action == csim::MemoryAction::Cult);
	test_cult_destroy(test);
}

TEST_CASE("character cult [a rival finds out without letting on]") {
	TestCult test;
	test_cult_create(test, 30);
	(void)csim::cult_create(
		csim::CultCreateInfo {
			.registry = test.registry,
			.name = "the Other Circle",
			.leader = test.other,
			.worldSeed = 1u,
		}
	);
	test_cult_invite(test, test.leader, test.other);

	// -- only one of them knows
	auto const & asked = (
		test.registry.get<csim::CharacterComponentCult>(test.other)
	);
	auto const & asker = (
		test.registry.get<csim::CharacterComponentCult>(test.leader)
	);
	CHECK(std::ranges::contains(asked.rivals, test.leader));
	CHECK(asker.rivals.empty());
	CHECK(test_cult_liking(test, test.other, test.leader) < 0);
	CHECK(test_cult_liking(test, test.leader, test.other) == 30);
	test_cult_destroy(test);
}

TEST_CASE("character agenda [cleared from the middle of something]") {
	csim::CharacterComponentAgenda agenda {};
	CHECK(
		agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Work,
				.region = {},
				.start = { 100u },
				.end = { 200u },
			}
		)
	);
	agenda.clear({ 120u }, { 150u });
	CHECK(agenda.entries().size() == 2u);
	CHECK_FALSE(agenda.overlaps({ 120u }, { 150u }));
	CHECK(agenda.overlaps({ 119u }, { 120u }));
	CHECK(agenda.overlaps({ 150u }, { 151u }));
}
