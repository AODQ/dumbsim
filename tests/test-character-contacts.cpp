#include <scenario/scenario.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-memory.hpp>
#include <sim/comms.hpp>
#include <sim/executor.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

TEST_CASE("character contacts [people swap numbers and message each other]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
	);

	// -- family, friends and lovers have each other's contact already
	u32 start = 0u;
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		auto const & contacts = (
			registry.get<csim::CharacterComponentContacts>(character)
		);
		start += static_cast<u32>(contacts.list.size());
	}
	start /= 2u;
	CHECK(start > 0u);

	// act
	// -- two days, counting who asked and how it went
	u32 asked = 0u;
	u32 given = 0u;
	csim::CalendarTimestamp const end = csim::calendar_timestamp_at(2u, 0u, 0u);
	for (u64 tick = 0u; tick < end.tick; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);
		srat::slice<csim::SpeechAction const> const said = (
			csim::speech_log_at({ tick })
		);
		for (csim::SpeechAction const & action : said) {
			bool const contact = (
				action.content.question.topic == csim::MemoryTopic::Contact
			);
			if (!contact) { continue; }
			if (action.content.kind == csim::CommunicationKind::Question) {
				asked += 1u;
			}
			using Answer = csim::CommunicationAnswer;
			bool const yes = (
				action.content.kind == csim::CommunicationKind::Answer
				&& action.content.question.answer == Answer::Told
			);
			given += yes ? 1u : 0u;
		}
	}

	// check
	// -- both have each other, through a channel only the two are in
	u32 contacts = 0u;
	u32 messages = 0u;
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		auto const & own = (
			registry.get<csim::CharacterComponentContacts>(character)
		);
		for (csim::CharacterContact const & contact : own.list) {
			contacts += 1u;
			auto const & theirs = (
				registry.get<csim::CharacterComponentContacts>(contact.who)
			);
			csim::CharacterContact const * const back = theirs.find(character);
			REQUIRE(back);
			CHECK(back->channel.id == contact.channel.id);
			CHECK(csim::comms_channel_members(contact.channel).size() == 2u);
			messages += static_cast<u32>(
				csim::comms_channel_messages(contact.channel).size()
			);
		}
	}
	MESSAGE(
		"start ", start, " asked ", asked, " given ", given,
		" contacts ", contacts / 2u,
		" messages ", messages / 2u
	);
	CHECK(asked > 0u);
	CHECK(given > 0u);
	CHECK(given < asked);
	CHECK(contacts / 2u <= start + given);
	CHECK(contacts / 2u > start);
	CHECK(messages > 0u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
