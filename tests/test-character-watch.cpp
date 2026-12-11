#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-stalk.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/executor.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

// -----------------------------------------------------------------------------
// -- first impressions
// -----------------------------------------------------------------------------

static
auto test_stranger(
	csim::CharacterComponentMemory & memory,
	u32 const id
) -> csim::MemoryPersona
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = id,
			.tag = csim::hash_tag("test-stranger"),
		}
	);
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = static_cast<entt::entity>(id),
			.appearance = csim::character_appearance_sample(stream),
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = std::nullopt,
		},
		{ 1u }
	);
}

TEST_CASE("character stalk [family isn't picked, even taken for strangers]") {
	// arrange
	// -- someone living with one of two people it doesn't recognise
	entt::registry registry;
	entt::entity const stalker = registry.create();
	entt::entity const sister = registry.create();
	entt::entity const stranger = registry.create();
	csim::Household const home { 1u };
	csim::Household const other { 2u };
	registry.emplace<csim::CharacterComponentHousehold>(stalker, home);
	registry.emplace<csim::CharacterComponentHousehold>(sister, home);
	registry.emplace<csim::CharacterComponentHousehold>(stranger, other);
	auto & memory = registry.emplace<csim::CharacterComponentMemory>(stalker);
	test_stranger(memory, entt::to_integral(sister));
	auto const pick = [&] {
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = 1u,
				.time = 0u,
				.entity = 0u,
				.tag = csim::hash_tag("test-stalk"),
			}
		);
		return csim::character_stalk_pick(registry, stalker, {}, stream);
	};

	// check
	CHECK((pick() == entt::null));
	test_stranger(memory, entt::to_integral(stranger));
	CHECK((pick() == stranger));
}

TEST_CASE("character memory [first impressions are large and last]") {
	// arrange
	csim::CharacterComponentMemory memory {};
	csim::MemoryPersona const stranger = test_stranger(memory, 1u);
	auto const impression = csim::MemoryAction::Impression;

	// -- large for a stranger
	memory.impress(stranger, -2, impression, { 1u });
	CHECK(memory.liking(stranger) == -20);

	// -- but never hated over it
	memory.impress(stranger, -3, impression, { 2u });
	CHECK(memory.liking(stranger) == -csim::skMemoryTieRestMax);

	// -- it can be overcome for a while
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		stranger,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Reconciliation,
			.change = 80,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = { 3u },
		}
	);
	CHECK(memory.liking(stranger) > 0);

	// -- yet is what is left in the end
	for (u32 night = 0u; night < 60u; ++night) { memory.tiesMut().fade(); }
	CHECK(memory.liking(stranger) < -10);
}

TEST_CASE("character memory [nobody makes a first impression twice]") {
	csim::CharacterComponentMemory memory {};
	csim::MemoryPersona const person = test_stranger(memory, 1u);
	memory.sizeUp(person, 1, { 1u });
	CHECK(memory.liking(person) == 10);
	memory.sizeUp(person, 1, { 2u });
	CHECK(memory.liking(person) == 10);

	// -- on top of a gut feeling
	csim::MemoryPersona const other = test_stranger(memory, 3u);
	memory.sizeUp(other, 1, { 2u }, -8);
	CHECK(memory.liking(other) == 2);

	// -- nor someone well known
	csim::MemoryPersona const known = test_stranger(memory, 2u);
	memory.personaFamiliarize(known, 500u);
	memory.sizeUp(known, -3, { 3u });
	CHECK(memory.liking(known) == 0);
}

TEST_CASE("character memory [listening to someone closely counts double]") {
	csim::CharacterComponentMemory memory {};
	csim::MemoryPersona const a = test_stranger(memory, 1u);
	csim::MemoryPersona const b = test_stranger(memory, 2u);
	memory.recordOverheard(a, false);
	memory.recordOverheard(b, true);
	CHECK(
		memory.personas().data(b).familiarity
		== memory.personas().data(a).familiarity * 2u
	);
}

// -----------------------------------------------------------------------------
// -- watching
// -----------------------------------------------------------------------------

TEST_CASE("speech [someone watched is heard from further away]") {
	// arrange
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "watch",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 20u, 20u },
			.fill = {},
		}
	);
	entt::entity const speaker = static_cast<entt::entity>(1u);
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = {
					.kind = csim::CommunicationKind::SmallTalk,
					.plan = {},
				},
				.speaker = speaker,
				.addressee = entt::null,
				.conversation = {},
				.position = { .zone = zone, .position = { 5, 5 } },
				.range = 4u,
				.timestamp = { 10u },
				.duration = { 3u },
			},
			.worker = 0u,
		}
	);
	csim::speech_commit();

	// act
	auto const heard = [&](i32 const x, entt::entity const watched) {
		return !csim::speech_heard_indices(
			{ .zone = zone, .position = { x, 5 } },
			{ 11u },
			watched
		).empty();
	};

	// check
	CHECK(heard(9, entt::null));
	CHECK_FALSE(heard(11, entt::null));
	CHECK(heard(11, speaker));
	CHECK_FALSE(heard(12, speaker));
	CHECK_FALSE(heard(11, static_cast<entt::entity>(2u)));

	csim::speech_clear();
	csim::zone_destroy(zone);
}
