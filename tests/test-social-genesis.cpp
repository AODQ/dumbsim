#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-romance.hpp>
#include <sim/lore.hpp>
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

TEST_CASE("social genesis [years of history played out, long past by now]") {
	// arrange
	auto const create = [](entt::registry & registry) {
		csim::Schedule const schedule = csim::schedule_create();
		csim::Scenario const scenario = csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
				.historyYears = 5u,
			}
		);
		return std::pair { schedule, scenario };
	};
	entt::registry registry;
	auto const [schedule, scenario] = create(registry);

	// check
	// -- told as it happened, before the world began
	std::array<u32, csim::skLoreKindCount> kinds {};
	u32 told = 0u;
	for (csim::LoreEntry const & entry : csim::lore_entries()) {
		kinds[static_cast<u32>(entry.kind)] += 1u;
		if (entry.seeded) { continue; }
		told += 1u;
		CHECK(entry.day.value < 0);
		CHECK(entry.day.value >= -10 * csim::skLoreDaysPerYear);
	}
	MESSAGE(
		"told ", told, " flirted ", kinds[5], " courted ", kinds[6],
		" refused ", kinds[7], " broke up ", kinds[8], " affairs ", kinds[10],
		" suspected ", kinds[11], " accused ", kinds[12], " befriended ",
		kinds[2]
	);
	CHECK(told > 0u);
	CHECK(kinds[static_cast<u32>(csim::LoreKind::Flirted)] > 0u);
	CHECK(kinds[static_cast<u32>(csim::LoreKind::Befriended)] > 0u);

	// -- and nothing of it in the future, nor holding anyone back
	for (csim::Bond const & bond : csim::bonds()) {
		CHECK(bond.since.tick == 0u);
		CHECK(bond.stageSince.tick == 0u);
	}
	for (entt::entity const character : csim::scenario_characters(scenario)) {
		auto const & romance = (
			registry.get<csim::CharacterComponentRomance>(character)
		);
		CHECK(romance.flirts.empty());
		CHECK(romance.proposals.empty());
		auto const & memory = (
			registry.get<csim::CharacterComponentMemory>(character)
		);
		for (csim::MemoryBondBelief const & belief : memory.bonds().beliefs()) {
			CHECK(belief.timestamp.tick == 0u);
		}
	}

	// -- the same every time
	u64 const entries = csim::lore_entries().size();
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	entt::registry again;
	auto const [scheduleAgain, scenarioAgain] = create(again);
	CHECK(csim::lore_entries().size() == entries);
	csim::scenario_destroy(scenarioAgain);
	csim::schedule_destroy(scheduleAgain);
}

TEST_CASE("social genesis [everyone's themes at once match one at a time]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
			.historyYears = 2u,
		}
	);
	csim::LoreDay const now { 10 };

	// act
	std::vector<csim::LoreThemes> const all = csim::lore_themes_all(now);

	// check
	REQUIRE(all.size() == csim::persons_count());
	f32 turmoil = 0.0f;
	for (u32 id = 0u; id < all.size(); ++id) {
		csim::LoreThemes const one = (
			csim::lore_themes(csim::PersonId { id }, now)
		);
		turmoil += one.turmoil + one.turmoilHidden;
		CHECK(one.turmoil == doctest::Approx(all[id].turmoil));
		CHECK(one.turmoilHidden == doctest::Approx(all[id].turmoilHidden));
		for (u32 theme = 0u; theme < csim::skLoreThemeCount; ++theme) {
			CHECK(
				one.scores[theme].felt
				== doctest::Approx(all[id].scores[theme].felt)
			);
		}
	}
	CHECK(turmoil > 0.0f);

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
