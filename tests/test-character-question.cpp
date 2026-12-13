#include <sim/character-appearance.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-question.hpp>
#include <sim/character.hpp>
#include <sim/memory-whereabouts.hpp>
#include <sim/sampler.hpp>
#include <sim/world-site.hpp>

#include <doctest/doctest.h>

// -----------------------------------------------------------------------------
// -- whereabouts
// -----------------------------------------------------------------------------

static constexpr csim::WorldSite skTestTavern { 1u };
static constexpr csim::WorldSite skTestPark { 2u };
static constexpr csim::MemoryPersona skTestAna { 0u, 1u };

TEST_CASE("memory whereabouts [knows where it and others were]") {
	csim::MemoryWhereabouts whereabouts {};
	for (u64 tick = 0u; tick <= 100u; tick += 20u) {
		whereabouts.recordOwn(skTestTavern, { tick });
		whereabouts.recordSpotted(skTestAna, skTestTavern, { tick });
	}
	whereabouts.recordOwn(std::nullopt, { 120u });

	// -- for as long as they stayed
	CHECK(whereabouts.own().size() == 2u);
	CHECK(whereabouts.ownAt({ 50u })->site == skTestTavern);
	CHECK_FALSE(whereabouts.ownAt({ 140u }).has_value());
	CHECK(whereabouts.spottedAt(skTestAna, { 70u }) == skTestTavern);
	CHECK(whereabouts.spottedAt(skTestAna, { 105u }) == skTestTavern);
	CHECK_FALSE(whereabouts.spottedAt(skTestAna, { 150u }).has_value());
}

TEST_CASE("memory whereabouts [faces in the crowd, kept once forgotten]") {
	csim::MemoryWhereabouts whereabouts {};
	csim::CharacterTraits tall {};
	tall.set(csim::CharacterTrait {}, 3u);
	csim::CharacterTraits more = tall;
	more.set(static_cast<csim::CharacterTrait>(1u), 2u);

	// -- one stay, learning more of them over it
	whereabouts.recordGlimpse(skTestAna, tall, skTestPark, { 0u });
	whereabouts.recordGlimpse(skTestAna, more, skTestPark, { 60u });
	REQUIRE(whereabouts.glimpses().size() == 1u);
	CHECK(whereabouts.glimpses()[0].to.tick == 60u);
	CHECK(whereabouts.glimpses()[0].looks.count() == 2u);

	// -- somewhere else is another glimpse
	whereabouts.recordGlimpse(skTestAna, tall, skTestTavern, { 80u });
	CHECK(whereabouts.glimpses().size() == 2u);

	// -- forgetting who it was keeps the face
	whereabouts.forget(skTestAna);
	REQUIRE(whereabouts.glimpses().size() == 2u);
	CHECK(whereabouts.glimpses()[0].persona == csim::skMemoryPersonaSentinel);
	CHECK(whereabouts.glimpses()[0].looks.count() == 2u);
}

TEST_CASE("memory whereabouts [learns the routines of those close]") {
	csim::MemoryWhereabouts whereabouts {};
	u64 const day = csim::skCalendarTicksPerDay;
	u64 const evening = csim::calendar_hours(19u).ticks;
	for (u64 index = 0u; index < 4u; ++index) {
		whereabouts.recordSpotted(
			skTestAna,
			skTestTavern,
			{ index * day + evening }
		);
		whereabouts.consolidate({ (index + 1u) * day }, { skTestAna });
	}

	// -- in the evening, not in the morning
	csim::CalendarTimestamp const next { 4u * day + evening };
	csim::CalendarTimestamp const morning {
		4u * day + csim::calendar_hours(9u).ticks
	};
	CHECK(whereabouts.expectedAt(skTestAna, next) == skTestTavern);
	CHECK_FALSE(whereabouts.expectedAt(skTestAna, morning).has_value());

	// -- until they grow apart
	whereabouts.consolidate({ 5u * day }, {});
	CHECK_FALSE(whereabouts.expectedAt(skTestAna, next).has_value());
}

TEST_CASE("memory whereabouts [secrets are kept, and lies stuck to]") {
	csim::MemoryWhereabouts whereabouts {};
	whereabouts.recordSecret(
		csim::MemorySecret {
			.kind = csim::MemorySecretKind::Company,
			.from = { 100u },
			.to = { 200u },
			.hiddenFrom = skTestAna,
		}
	);
	CHECK(whereabouts.secretAt({ 150u }, skTestAna).has_value());
	CHECK_FALSE(whereabouts.secretAt({ 250u }, skTestAna).has_value());
	CHECK_FALSE(
		whereabouts.secretAt({ 150u }, csim::MemoryPersona { 1u, 1u })
		.has_value()
	);
	whereabouts.recordLie({ .site = skTestPark, .at = { 150u } });
	whereabouts.recordLie({ .site = skTestTavern, .at = { 160u } });
	CHECK(whereabouts.lieAt({ 160u })->site == skTestPark);
}

// -----------------------------------------------------------------------------
// -- answers
// -----------------------------------------------------------------------------

struct TestQuestion {
	entt::registry registry;
	entt::entity ana;
	entt::entity ben;
	csim::WorldSite tavern;
	csim::WorldSite park;
};

static
auto test_question_person(entt::registry & registry) -> entt::entity
{
	entt::entity const character = registry.create();
	registry.emplace<csim::CharacterComponentMemory>(character);
	return character;
}

// lets one know the other
static
auto test_question_meet(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const other
) -> csim::MemoryPersona
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 1u,
			.time = 0u,
			.entity = entt::to_integral(other),
			.tag = csim::hash_tag("test-question"),
		}
	);
	return registry.get<csim::CharacterComponentMemory>(character).observe(
		csim::MemoryPersonaObservation {
			.entity = other,
			.appearance = csim::character_appearance_sample(stream),
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = std::nullopt,
		},
		{}
	);
}

static
auto test_question_site(char const * const name) -> csim::WorldSite
{
	return csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name,
			.kind = csim::WorldSiteKind::Meeting,
		}
	);
}

static
auto test_question_create(TestQuestion & test) -> void
{
	test.ana = test_question_person(test.registry);
	test.ben = test_question_person(test.registry);
	test.tavern = test_question_site("tavern");
	test.park = test_question_site("park");
}

static
auto test_question_destroy(TestQuestion & test) -> void
{
	csim::world_site_destroy(test.tavern);
	csim::world_site_destroy(test.park);
}

// asks ana something on ben's behalf
static
auto test_question_ask(
	TestQuestion const & test,
	csim::MemoryTopic const topic
) -> csim::CommunicationContent
{
	return csim::character_question_answer(
		test.registry,
		csim::ConversationQuestion {
			.asker = test.ben,
			.asked = test.ana,
			.content = {
				.kind = csim::CommunicationKind::Question,
				.plan = {},
				.report = {
					.action = csim::MemoryAction::Presence,
					.actorCount = 1u,
					.actors = {},
					.site = std::nullopt,
					.timestamp = { 100u },
					.confidence = 100u,
					.event = {},
				},
				.question = { .topic = topic },
			},
		}
	);
}

TEST_CASE("character question [told the more the closer they are]") {
	TestQuestion test;
	test_question_create(test);
	csim::MemoryPersona const ben = (
		test_question_meet(test.registry, test.ana, test.ben)
	);
	using Answer = csim::CommunicationAnswer;

	// -- a stranger hears about teams, but not about faith
	CHECK(
		test_question_ask(test, csim::MemoryTopic::FavoriteTeam).question.answer
		!= Answer::Refused
	);
	CHECK(
		test_question_ask(test, csim::MemoryTopic::Faith).question.answer
		== Answer::Refused
	);

	// -- a friend does
	test.registry.get<csim::CharacterComponentMemory>(test.ana)
		.personaFamiliarize(ben, 1500u);
	CHECK(
		test_question_ask(test, csim::MemoryTopic::Faith).question.answer
		== Answer::Told
	);
	test_question_destroy(test);
}

TEST_CASE("character question [lies are told, and seen through]") {
	// arrange
	// -- ana was at the tavern, which is best kept quiet
	TestQuestion test;
	test_question_create(test);
	csim::MemoryPersona const ben = (
		test_question_meet(test.registry, test.ana, test.ben)
	);
	csim::MemoryPersona const ana = (
		test_question_meet(test.registry, test.ben, test.ana)
	);
	auto & anas = test.registry.get<csim::CharacterComponentMemory>(test.ana);
	auto & bens = test.registry.get<csim::CharacterComponentMemory>(test.ben);
	anas.personaFamiliarize(ben, 1500u);
	for (u64 tick = 60u; tick <= 140u; tick += 20u) {
		anas.whereaboutsMut().recordOwn(test.tavern, { tick });
	}

	// -- the truth, without anything to hide
	csim::CommunicationContent const truth = (
		test_question_ask(test, csim::MemoryTopic::Whereabouts)
	);
	CHECK(truth.report.site == test.tavern);
	CHECK_FALSE(truth.question.lie);

	// -- a lie
	anas.whereaboutsMut().recordSecret(
		csim::MemorySecret {
			.kind = csim::MemorySecretKind::Dinner,
			.from = { 50u },
			.to = { 150u },
			.hiddenFrom = csim::skMemoryPersonaSentinel,
		}
	);
	anas.whereaboutsMut().recordLie({ .site = test.park, .at = { 100u } });
	csim::CommunicationContent const lie = (
		test_question_ask(test, csim::MemoryTopic::Whereabouts)
	);
	CHECK(lie.report.site == test.park);
	CHECK(lie.question.lie);

	// act
	auto const hear = [&]() {
		csim::SpeechAction const action {
			.content = lie,
			.speaker = test.ana,
			.addressee = test.ben,
			.conversation = {},
			.position = {},
			.range = 4u,
			.timestamp = { 510u },
			.duration = { 3u },
		};
		csim::character_question_hear(
			csim::CharacterQuestionHearInfo {
				.registry = test.registry,
				.listener = test.ben,
				.speaker = ana,
				.action = action,
				.heardQuestion = true,
			}
		);
	};

	// check
	// -- believed without knowing any better
	hear();
	CHECK(bens.distrust(ana) == 0);
	CHECK(bens.whereaboutsMut().caughtTake().empty());

	// -- but not by someone who saw her
	bens.whereaboutsMut().recordSpotted(ana, test.tavern, { 100u });
	hear();
	CHECK(bens.distrust(ana) == 100);
	CHECK(bens.whereaboutsMut().caughtTake().size() == 1u);
	test_question_destroy(test);
}
