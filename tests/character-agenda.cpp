#include <sim/character-agenda.hpp>

#include <doctest/doctest.h>

// REVIEW regions are only compared by handle, so no zone is needed
static
auto test_entry(
	u64 const region,
	u64 const start,
	u64 const end
) -> csim::CharacterAgendaEntry
{
	return csim::CharacterAgendaEntry {
		.region = csim::ZoneRegion { region },
		.start = { start },
		.end = { end },
	};
}

TEST_CASE("character agenda [overlap uses half open windows]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	REQUIRE(agenda.add(test_entry(1u, 10u, 20u)));

	// check
	CHECK(agenda.overlaps({ 15u }, { 25u }));
	CHECK(agenda.overlaps({ 5u }, { 11u }));
	CHECK(agenda.overlaps({ 12u }, { 13u }));
	CHECK_FALSE(agenda.overlaps({ 20u }, { 30u }));
	CHECK_FALSE(agenda.overlaps({ 0u }, { 10u }));
}

TEST_CASE("character agenda [entries are kept in start order]") {
	// arrange
	csim::CharacterComponentAgenda agenda;

	// act
	REQUIRE(agenda.add(test_entry(1u, 50u, 60u)));
	REQUIRE(agenda.add(test_entry(2u, 10u, 20u)));
	REQUIRE(agenda.add(test_entry(3u, 30u, 40u)));

	// check
	srat::slice<csim::CharacterAgendaEntry const> const entries = (
		agenda.entries()
	);
	REQUIRE(entries.size() == 3u);
	CHECK(entries[0].region.id == 2u);
	CHECK(entries[1].region.id == 3u);
	CHECK(entries[2].region.id == 1u);
}

TEST_CASE("character agenda [overlapping entries are refused]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	REQUIRE(agenda.add(test_entry(1u, 10u, 20u)));

	// act
	bool const added = agenda.add(test_entry(2u, 19u, 25u));

	// check
	CHECK_FALSE(added);
	CHECK(agenda.entries().size() == 1u);
}

TEST_CASE("character agenda [current entry by timestamp]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	REQUIRE(agenda.add(test_entry(1u, 10u, 20u)));
	REQUIRE(agenda.add(test_entry(2u, 20u, 30u)));

	// check
	CHECK_FALSE(agenda.current({ 9u }).has_value());
	CHECK(agenda.current({ 10u })->region.id == 1u);
	CHECK(agenda.current({ 19u })->region.id == 1u);
	CHECK(agenda.current({ 20u })->region.id == 2u);
	CHECK_FALSE(agenda.current({ 30u }).has_value());
}

TEST_CASE("character agenda [prune removes ended entries]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	REQUIRE(agenda.add(test_entry(1u, 10u, 20u)));
	REQUIRE(agenda.add(test_entry(2u, 20u, 30u)));

	// act
	agenda.prune({ 20u });

	// check
	REQUIRE(agenda.entries().size() == 1u);
	CHECK(agenda.entries()[0].region.id == 2u);
}
