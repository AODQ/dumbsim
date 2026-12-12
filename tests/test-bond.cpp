#include <sim/bond.hpp>
#include <sim/memory-bond.hpp>
#include <sim/person.hpp>

#include <doctest/doctest.h>

using Stage = csim::RomanceStage;

static constexpr csim::PersonId skTestA { .value = 0u };
static constexpr csim::PersonId skTestB { .value = 1u };
static constexpr csim::PersonId skTestC { .value = 2u };

static
auto test_romance(
	csim::PersonId const a,
	csim::PersonId const b,
	csim::RomanceStage const stage,
	u64 const tick = 0u
) -> void
{
	csim::bond_set(
		csim::BondSetInfo {
			.a = a,
			.b = b,
			.kind = csim::BondKind::Romance,
			.stage = stage,
			.timestamp = { tick },
		}
	);
}

// -----------------------------------------------------------------------------
// -- person
// -----------------------------------------------------------------------------

TEST_CASE("person [ids are never reused, released people are remembered]") {
	// arrange
	csim::persons_clear();
	auto const entity = static_cast<entt::entity>(7u);

	// act
	csim::PersonId const first = csim::person_create(
		csim::PersonCreateInfo {
			.entity = entity,
			.sex = csim::PersonSex::Female,
		}
	);
	csim::PersonId const second = csim::person_create(
		csim::PersonCreateInfo {
			.entity = static_cast<entt::entity>(8u),
			.sex = csim::PersonSex::Male,
		}
	);
	csim::person_release(first);

	// check
	CHECK(first != second);
	CHECK(csim::persons_count() == 2u);
	CHECK(csim::person_valid(first));
	CHECK(csim::person_entity(first) == entt::entity { entt::null });
	CHECK(csim::person_sex(first) == csim::PersonSex::Female);
	CHECK(csim::person_entity(second) == static_cast<entt::entity>(8u));
	CHECK(!csim::person_valid(csim::skPersonIdSentinel));
	csim::persons_clear();
}

// -----------------------------------------------------------------------------
// -- bond
// -----------------------------------------------------------------------------

TEST_CASE("bond [unordered kinds are found either way, parents only one]") {
	// arrange
	csim::bonds_clear();

	// act
	csim::bond_set(
		csim::BondSetInfo {
			.a = skTestB,
			.b = skTestA,
			.kind = csim::BondKind::Friend,
			.timestamp = {},
		}
	);
	csim::bond_set(
		csim::BondSetInfo {
			.a = skTestB,
			.b = skTestC,
			.kind = csim::BondKind::Parent,
			.timestamp = {},
		}
	);

	// check
	CHECK(csim::bond_find(skTestA, skTestB, csim::BondKind::Friend));
	CHECK(csim::bond_find(skTestB, skTestA, csim::BondKind::Friend));
	CHECK(!csim::bond_find(skTestA, skTestB, csim::BondKind::Rival));
	CHECK(csim::bond_find(skTestB, skTestC, csim::BondKind::Parent));
	CHECK(!csim::bond_find(skTestC, skTestB, csim::BondKind::Parent));
	CHECK(csim::bonds_of(skTestB).size() == 2u);

	csim::bond_end(skTestB, skTestA, csim::BondKind::Friend);
	CHECK(!csim::bond_find(skTestA, skTestB, csim::BondKind::Friend));
	csim::bonds_clear();
}

TEST_CASE("bond [romance moves along keeping its start and peak]") {
	// arrange
	csim::bonds_clear();
	test_romance(skTestA, skTestB, Stage::Flirting, 10u);

	// act
	test_romance(skTestA, skTestB, Stage::Married, 20u);
	test_romance(skTestB, skTestA, Stage::Ex, 30u);

	// check
	std::optional<csim::Bond> const bond = (
		csim::bond_find(skTestA, skTestB, csim::BondKind::Romance)
	);
	REQUIRE(bond);
	CHECK(bond->stage == Stage::Ex);
	CHECK(bond->peak == Stage::Married);
	CHECK(bond->since.tick == 10u);
	CHECK(bond->stageSince.tick == 30u);
	CHECK(csim::bond_romances_of(skTestA).empty());
	CHECK(!csim::bond_partner(skTestA));
	csim::bonds_clear();
}

TEST_CASE("bond [anyone committed carrying on with another is unfaithful]") {
	// arrange
	csim::bonds_clear();
	test_romance(skTestA, skTestB, Stage::Steady);
	CHECK(!csim::bond_unfaithful(skTestA));
	CHECK(csim::bond_partner(skTestA) == skTestB);

	// act
	test_romance(skTestA, skTestC, Stage::Flirting);

	// check
	CHECK(csim::bond_unfaithful(skTestA));
	CHECK(csim::bond_partner(skTestA) == skTestB);
	CHECK(!csim::bond_unfaithful(skTestB));
	CHECK(!csim::bond_unfaithful(skTestC));
	CHECK(!csim::bond_partner(skTestC));
	std::vector<csim::Bond> const romances = csim::bond_romances_of(skTestA);
	REQUIRE(romances.size() == 2u);
	CHECK(romances[0].stage == Stage::Steady);
	csim::bonds_clear();
}

// -----------------------------------------------------------------------------
// -- memory bond
// -----------------------------------------------------------------------------

static constexpr csim::MemoryPersona skTestSelf = csim::skMemoryPersonaSelf;
static constexpr csim::MemoryPersona skTestX { .index = 0u, .generation = 1u };
static constexpr csim::MemoryPersona skTestY { .index = 1u, .generation = 1u };

static
auto test_belief(
	csim::MemoryPersona const a,
	csim::MemoryPersona const b,
	csim::RomanceStage const stage,
	u8 const confidence
) -> csim::MemoryBondBelief
{
	return csim::MemoryBondBelief {
		.a = a,
		.b = b,
		.kind = csim::BondKind::Romance,
		.stage = stage,
		.source = skTestSelf,
		.confidence = confidence,
		.timestamp = {},
	};
}

TEST_CASE("memory bond [a newer belief replaces the old one either way]") {
	// arrange
	csim::MemoryBondTable table {};
	table.believe(test_belief(skTestX, skTestY, Stage::Dating, 60u));

	// act
	table.believe(test_belief(skTestY, skTestX, Stage::Married, 90u));

	// check
	REQUIRE(table.beliefs().size() == 1u);
	std::optional<csim::MemoryBondBelief> const belief = (
		table.find(skTestX, skTestY, csim::BondKind::Romance)
	);
	REQUIRE(belief);
	CHECK(belief->stage == Stage::Married);
	CHECK(table.beliefsOf(skTestY).size() == 1u);
	CHECK(table.beliefsOf(skTestSelf).empty());

	table.disbelieve(skTestY, skTestX, csim::BondKind::Romance);
	CHECK(table.beliefs().empty());
}

TEST_CASE("memory bond [merging people keeps the surer belief]") {
	// arrange
	csim::MemoryBondTable table {};
	table.believe(test_belief(skTestSelf, skTestX, Stage::Dating, 40u));
	table.believe(test_belief(skTestSelf, skTestY, Stage::Steady, 80u));
	table.believe(test_belief(skTestX, skTestY, Stage::Flirting, 50u));

	// act
	table.replace(skTestX, skTestY);

	// check
	REQUIRE(table.beliefs().size() == 1u);
	std::optional<csim::MemoryBondBelief> const belief = (
		table.find(skTestSelf, skTestY, csim::BondKind::Romance)
	);
	REQUIRE(belief);
	CHECK(belief->stage == Stage::Steady);

	table.forget(skTestY);
	CHECK(table.beliefs().empty());
}
