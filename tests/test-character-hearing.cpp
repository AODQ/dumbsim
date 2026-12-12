#include <scenario/scenario.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <map>

using Clarity = csim::CharacterHearingClarity;

static
auto test_clarity(
	i32 const distance,
	u32 const range,
	u32 const conversations
) -> std::map<Clarity, u32>
{
	std::map<Clarity, u32> counts {};
	csim::SampleStream stream { .state = 3u };
	for (u32 index = 0u; index < 200u; ++index) {
		Clarity const clarity = (
			csim::character_hearing_clarity(
				csim::CharacterHearingInfo {
					.distance = distance,
					.range = range,
					.conversations = conversations,
				},
				stream
			)
		);
		counts[clarity] += 1u;
	}
	return counts;
}

TEST_CASE("character hearing [clear close by, lost in a crowd]") {
	// -- a single conversation
	CHECK(test_clarity(1, 4u, 1u)[Clarity::Clear] == 200u);
	CHECK(test_clarity(4, 4u, 1u)[Clarity::Partial] == 200u);
	CHECK(test_clarity(4, 20u, 1u)[Clarity::Clear] == 200u);

	// -- two of them, mostly noise unless right beside one
	CHECK(test_clarity(1, 4u, 2u)[Clarity::Clear] == 200u);
	std::map<Clarity, u32> two = test_clarity(4, 4u, 2u);
	CHECK(two[Clarity::Clear] == 0u);
	CHECK(two[Clarity::Muffled] > 100u);
	CHECK(two[Clarity::Partial] > 20u);

	// -- more, nothing but noise
	CHECK(test_clarity(4, 4u, 3u)[Clarity::Muffled] == 200u);
	CHECK(test_clarity(1, 4u, 3u)[Clarity::Partial] == 200u);
}

TEST_CASE("character hearing [louder in numbers and in drink]") {
	u32 const pair = csim::character_speech_volume(2u, 0u);
	CHECK(csim::character_speech_volume(6u, 0u) > pair * 2u);
	CHECK(csim::character_speech_volume(2u, 60u) > pair);
	CHECK(csim::character_speech_volume(90u, 0u) <= 30u);
}

TEST_CASE("character hearing [details go missing or come out wrong]") {
	// arrange
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Gossip,
		.plan = {},
	};
	csim::CharacterName const name { .given = 5u, .family = 7u };
	content.report.actorCount = 2u;
	content.report.confidence = 100u;
	content.report.actors[0].kind = csim::MemoryReportActorKind::Teller;
	content.report.actors[1] = {
		.kind = csim::MemoryReportActorKind::Named,
		.name = name,
		.looks = {},
	};

	// act
	u32 lost = 0u;
	u32 wrong = 0u;
	u32 right = 0u;
	for (u32 speech = 0u; speech < 200u; ++speech) {
		entt::entity const listener { 3u };
		csim::CommunicationContent const heard = (
			csim::character_hearing_distort(content, listener, speech)
		);
		CHECK(
			heard
			== csim::character_hearing_distort(content, listener, speech)
		);
		CHECK(heard.report.confidence < 100u);
		csim::MemoryReportActor const & actor = heard.report.actors[1];
		CHECK(
			heard.report.actors[0].kind
			== csim::MemoryReportActorKind::Teller
		);
		if (actor.kind == csim::MemoryReportActorKind::Unknown) {
			lost += 1u;
			continue;
		}
		CHECK(actor.name.family == name.family);
		(actor.name == name ? right : wrong) += 1u;
	}

	// check
	CHECK(lost > 40u);
	CHECK(wrong > 20u);
	CHECK(right > 40u);
}

TEST_CASE("character personality [drink makes people bolder]") {
	entt::registry registry;
	entt::entity const character = registry.create();
	registry.emplace<csim::CharacterComponentPersonality>(character);
	registry.emplace<csim::CharacterComponentIntoxication>(
		character,
		csim::CharacterComponentIntoxication { .level = 600u }
	);
	csim::CharacterPersonality const sober = (
		csim::character_personality_base(registry, character)
	);
	csim::CharacterPersonality const drunk = (
		csim::character_personality(registry, character)
	);
	CHECK(drunk.sociability > sober.sociability);
	CHECK(drunk.bluntness < sober.bluntness);
	CHECK(drunk.forgiveness > sober.forgiveness);
	CHECK(drunk.resistance < sober.resistance);
	CHECK(drunk.patience < sober.patience);
	CHECK(drunk.allegiance == sober.allegiance);
}

// -----------------------------------------------------------------------------
// -- rooms
// -----------------------------------------------------------------------------

TEST_CASE("character hearing [listeners make out what they should]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::Eavesdrop,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		)
	);
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);

	// act
	for (u64 tick = 0u; tick < 600u; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);
	}

	// check
	// -- what those only listening last heard, in the order they were placed
	std::vector<std::map<Clarity, u32>> heard {};
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		bool const talks = (
			registry.all_of<csim::CharacterComponentConversation>(character)
		);
		if (talks) { continue; }
		std::map<Clarity, u32> counts {};
		auto const & hearing = (
			registry.get<csim::CharacterComponentHearing>(character)
		);
		for (csim::CharacterHearingEntry const & entry : hearing.entries) {
			counts[entry.clarity] += 1u;
		}
		heard.emplace_back(counts);
	}
	REQUIRE(heard.size() == 12u);

	// -- a quiet talk, less of it further away, then nothing
	CHECK(heard[0][Clarity::Clear] > 0u);
	CHECK(heard[1][Clarity::Clear] + heard[1][Clarity::Partial] > 0u);
	CHECK(heard[3].empty());

	// -- between two talks, mostly noise
	CHECK(heard[4][Clarity::Muffled] > heard[4][Clarity::Clear]);

	// -- hardly anything but noise in the middle of four
	CHECK(heard[7][Clarity::Clear] * 4u < heard[7][Clarity::Muffled]);
	CHECK(heard[7][Clarity::Muffled] > 0u);

	// -- a crowd carries
	CHECK(heard[9][Clarity::Clear] > 0u);
	CHECK(heard[10][Clarity::Clear] + heard[10][Clarity::Partial] > 0u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
