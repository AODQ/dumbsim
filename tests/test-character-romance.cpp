#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-romance.hpp>
#include <sim/conversation.hpp>
#include <sim/executor.hpp>
#include <sim/person.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <vector>

TEST_CASE("character romance [people flirt, some flirt back, word gets out]") {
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
	std::vector<csim::Bond> const before (
		csim::bonds().begin(),
		csim::bonds().end()
	);

	// act
	// -- two days, counting the flirting
	u32 flirts = 0u;
	u32 returned = 0u;
	u32 spurned = 0u;
	u32 partnerWatching = 0u;
	csim::CalendarTimestamp const end = (
		csim::calendar_timestamp_at(2u, 0u, 0u)
	);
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
			using Kind = csim::CommunicationKind;
			flirts += action.content.kind == Kind::Flirt ? 1u : 0u;
			returned += action.content.kind == Kind::FlirtBack ? 1u : 0u;
			spurned += action.content.kind == Kind::Spurn ? 1u : 0u;
			if (action.content.kind != Kind::Flirt) { continue; }

			// -- never with a partner in the conversation
			csim::PersonId const self = (
				csim::character_person(registry, action.speaker)
			);
			std::optional<csim::PersonId> const partner = (
				csim::bond_partner(self)
			);
			if (!partner) { continue; }
			entt::entity const there = csim::person_entity(*partner);
			bool const watching = (
				there != action.addressee
				&& csim::conversation_valid(action.conversation)
				&& std::ranges::contains(
					csim::conversation_participants(action.conversation),
					there
				)
			);
			partnerWatching += watching ? 1u : 0u;
		}
	}

	// check
	MESSAGE(
		"flirts ", flirts, " returned ", returned, " spurned ", spurned
	);
	CHECK(flirts > 0u);
	CHECK(returned > 0u);
	CHECK(spurned > 0u);
	CHECK(returned + spurned <= flirts);
	CHECK(partnerWatching == 0u);

	// -- new flirting between the sexes, which both of them believe
	u32 fresh = 0u;
	u32 overheard = 0u;
	for (csim::Bond const & bond : csim::bonds()) {
		if (bond.kind != csim::BondKind::Romance) { continue; }
		bool const old = std::ranges::any_of(
			before,
			[&](csim::Bond const & was) {
				return (
					was.a == bond.a
					&& was.b == bond.b
					&& was.kind == bond.kind
				);
			}
		);
		if (old) { continue; }
		fresh += 1u;
		CHECK(bond.stage == csim::RomanceStage::Flirting);
		CHECK(csim::person_sex(bond.a) != csim::person_sex(bond.b));
		entt::entity const a = csim::person_entity(bond.a);
		entt::entity const b = csim::person_entity(bond.b);
		for (entt::entity const self : { a, b }) {
			entt::entity const other = self == a ? b : a;
			auto const & memory = (
				registry.get<csim::CharacterComponentMemory>(self)
			);
			std::optional<csim::MemoryPersona> const persona = (
				memory.personas().believedPersona(other)
			);
			REQUIRE(persona);
			CHECK(
				memory.bonds().find(
					csim::skMemoryPersonaSelf,
					*persona,
					csim::BondKind::Romance
				)
			);
		}

		// -- and others who heard
		for (entt::entity const other : csim::scenario_characters(scenario)) {
			if (other == a || other == b) { continue; }
			auto const & memory = (
				registry.get<csim::CharacterComponentMemory>(other)
			);
			std::optional<csim::MemoryPersona> const x = (
				memory.personas().believedPersona(a)
			);
			std::optional<csim::MemoryPersona> const y = (
				memory.personas().believedPersona(b)
			);
			bool const knows = (
				x && y
				&& memory.bonds().find(*x, *y, csim::BondKind::Romance)
			);
			overheard += knows ? 1u : 0u;
		}
	}
	MESSAGE("new romances ", fresh, " others who know ", overheard);
	CHECK(fresh > 0u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
