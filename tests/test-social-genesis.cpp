#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-romance.hpp>
#include <sim/household.hpp>
#include <sim/person.hpp>
#include <sim/schedule.hpp>

#include <doctest/doctest.h>

#include <array>

TEST_CASE("social genesis [a town begins with families, friends and lovers]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();

	// act
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// -- of every kind, and only between people of the other sex for romance
	std::array<u32, 5> kinds {};
	std::array<u32, csim::skRomanceStageCount> stages {};
	for (csim::Bond const & bond : csim::bonds()) {
		kinds[static_cast<u32>(bond.kind)] += 1u;
		if (bond.kind != csim::BondKind::Romance) { continue; }
		stages[static_cast<u32>(bond.stage)] += 1u;
		CHECK(csim::person_sex(bond.a) != csim::person_sex(bond.b));
	}
	MESSAGE(
		"parent ", kinds[0], " sibling ", kinds[1], " friend ", kinds[2],
		" rival ", kinds[3], " romance ", kinds[4]
	);
	MESSAGE(
		"flirting ", stages[0], " dating ", stages[1], " hookup ", stages[2],
		" steady ", stages[3], " married ", stages[4], " ex ", stages[5]
	);
	for (u32 const count : kinds) { CHECK(count > 0u); }
	u32 const committed = (
		stages[static_cast<u32>(csim::RomanceStage::Steady)]
		+ stages[static_cast<u32>(csim::RomanceStage::Married)]
	);
	CHECK(committed > 10u);

	// -- both people believe their own bond, and couples feel for each other
	u32 cheats = 0u;
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		csim::PersonId const person = (
			csim::character_person(registry, character)
		);
		REQUIRE(csim::person_valid(person));
		CHECK(csim::person_entity(person) == character);
		cheats += csim::bond_unfaithful(person) ? 1u : 0u;
		auto const & memory = (
			registry.get<csim::CharacterComponentMemory>(character)
		);
		for (csim::Bond const & bond : csim::bonds_of(person)) {
			entt::entity const other = csim::person_entity(bond.other(person));
			std::optional<csim::MemoryPersona> const known = (
				memory.personas().believedPersona(other)
			);
			REQUIRE(known);
			bool const child = (
				bond.b == person && csim::bond_kind_ordered(bond.kind)
			);
			csim::MemoryPersona const self = csim::skMemoryPersonaSelf;
			CHECK(
				memory.bonds().find(
					child ? *known : self,
					child ? self : *known,
					bond.kind
				)
			);
			bool const together = (
				bond.kind == csim::BondKind::Romance
				&& csim::romance_stage_committed(bond.stage)
				&& !csim::bond_unfaithful(person)
			);
			if (!together) { continue; }
			CHECK(memory.liking(*known) > 0);
		}
	}
	MESSAGE("unfaithful ", cheats);

	// -- and an affair stays from whoever is cheated on
	for (csim::Bond const & bond : csim::bonds()) {
		if (bond.kind != csim::BondKind::Romance) { continue; }
		if (!csim::romance_stage_current(bond.stage)) { continue; }
		for (csim::PersonId const cheat : { bond.a, bond.b }) {
			std::optional<csim::PersonId> const partner = (
				csim::bond_partner(cheat)
			);
			if (!partner || *partner == bond.other(cheat)) { continue; }
			auto const & memory = (
				registry.get<csim::CharacterComponentMemory>(
					csim::person_entity(*partner)
				)
			);
			std::optional<csim::MemoryPersona> const a = (
				memory.personas().believedPersona(csim::person_entity(bond.a))
			);
			std::optional<csim::MemoryPersona> const b = (
				memory.personas().believedPersona(csim::person_entity(bond.b))
			);
			bool const known = (
				a && b
				&& memory.bonds().find(*a, *b, csim::BondKind::Romance)
			);
			CHECK(!known);
		}
	}

	csim::scenario_destroy(scenario);
	CHECK(csim::bonds().empty());
	CHECK(csim::persons_count() == 0u);
	csim::schedule_destroy(schedule);
}
