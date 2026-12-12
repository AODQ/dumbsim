#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/person.hpp>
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
	u32 friendsBefore = 0u;
	for (csim::Bond const & bond : csim::bonds()) {
		friendsBefore += bond.kind == csim::BondKind::Friend ? 1u : 0u;
	}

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
	// -- and some of them made plans, and became friends
	u32 invited = 0u;
	u32 accepted = 0u;
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		auto const & own = (
			registry.get<csim::CharacterComponentContacts>(character)
		);
		for (csim::CharacterContact const & contact : own.list) {
			if (contact.who < character) { continue; }
			for (
				csim::CommsMessage const & message
				: csim::comms_channel_messages(contact.channel)
			) {
				using Kind = csim::CommunicationKind;
				invited += message.content.kind == Kind::Invitation ? 1u : 0u;
				accepted += message.content.kind == Kind::Accept ? 1u : 0u;
			}
		}
	}
	u32 friends = 0u;
	for (csim::Bond const & bond : csim::bonds()) {
		friends += bond.kind == csim::BondKind::Friend ? 1u : 0u;
	}
	MESSAGE(
		"invited ", invited, " accepted ", accepted, " friends ", friends,
		" from ", friendsBefore
	);
	CHECK(invited > 0u);
	CHECK(accepted > 0u);
	CHECK(accepted < invited);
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

TEST_CASE("character contacts [close contacts become friends, and drift]") {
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

	// -- two people from different homes with no bond between them
	srat::slice<entt::entity const> const people = (
		csim::scenario_characters(scenario)
	);
	entt::entity a = entt::null;
	entt::entity b = entt::null;
	for (entt::entity const x : people) {
		for (entt::entity const y : people) {
			csim::PersonId const px = csim::character_person(registry, x);
			csim::PersonId const py = csim::character_person(registry, y);
			using Home = csim::CharacterComponentHousehold;
			bool const apart = (
				x < y
				&& registry.get<Home>(x).household.id
				!= registry.get<Home>(y).household.id
				&& csim::bonds_of(px).empty()
				&& csim::bonds_of(py).empty()
			);
			if (!apart) { continue; }
			a = x;
			b = y;
			break;
		}
		if (a != entt::null) { break; }
	}
	REQUIRE(a != entt::entity { entt::null });
	csim::character_contacts_add(registry, a, b, {});

	// -- who like each other and know each other well
	auto const warm = [&](
		entt::entity const from,
		entt::entity const to,
		i32 const liking
	) {
		auto & memory = registry.get<csim::CharacterComponentMemory>(from);
		csim::MemoryPersona const persona = memory.observe(
			csim::MemoryPersonaObservation {
				.entity = to,
				.appearance = (
					registry.get<csim::CharacterComponentAppearance>(to).value
				),
				.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
				.name = registry.get<csim::CharacterComponentName>(to).value,
			},
			{}
		);
		memory.personaFamiliarize(
			persona,
			csim::skMemoryPersonaFamiliarityFull
		);
		memory.tiesMut().change(
			csim::skMemoryPersonaSelf,
			persona,
			csim::MemoryTieKind::Liking,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Conversation,
				.change = static_cast<i8>(liking),
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
		return persona;
	};
	csim::MemoryPersona const toB = warm(a, b, 50);
	csim::MemoryPersona const toA = warm(b, a, 50);
	csim::PersonId const pa = csim::character_person(registry, a);
	csim::PersonId const pb = csim::character_person(registry, b);
	csim::CalendarTimestamp const night = (
		csim::calendar_timestamp_at(1u, 4u, 0u)
	);

	// act
	csim::characters_contacts_friendships(
		csim::CharactersContactsInfo {
			.registry = registry,
			.timestamp = night - csim::CalendarDuration { 1u },
		}
	);
	CHECK(!csim::bond_find(pa, pb, csim::BondKind::Friend));
	csim::characters_contacts_friendships(
		csim::CharactersContactsInfo {
			.registry = registry,
			.timestamp = night,
		}
	);

	// check
	CHECK(csim::bond_find(pa, pb, csim::BondKind::Friend));
	auto const & memoryA = registry.get<csim::CharacterComponentMemory>(a);
	auto const & memoryB = registry.get<csim::CharacterComponentMemory>(b);
	using Kind = csim::BondKind;
	CHECK(memoryA.bonds().find(csim::skMemoryPersonaSelf, toB, Kind::Friend));
	CHECK(memoryB.bonds().find(csim::skMemoryPersonaSelf, toA, Kind::Friend));

	// -- until one of them goes off the other
	warm(b, a, -60);
	csim::characters_contacts_friendships(
		csim::CharactersContactsInfo {
			.registry = registry,
			.timestamp = night + csim::calendar_days(1u),
		}
	);
	CHECK(!csim::bond_find(pa, pb, csim::BondKind::Friend));
	CHECK(!memoryA.bonds().find(csim::skMemoryPersonaSelf, toB, Kind::Friend));

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
