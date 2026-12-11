#include <sim/character-agenda.hpp>

#include <doctest/doctest.h>

// regions are only compared by handle
static
auto test_entry(
	u64 const region,
	u64 const start,
	u64 const end
) -> csim::CharacterAgendaEntry
{
	return csim::CharacterAgendaEntry {
		.purpose = csim::CharacterAgendaPurpose::Meet,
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
	CHECK_FALSE(agenda.agendaAtTimestamp({ 9u }).has_value());
	CHECK(agenda.agendaAtTimestamp({ 10u })->region.id == 1u);
	CHECK(agenda.agendaAtTimestamp({ 19u })->region.id == 1u);
	CHECK(agenda.agendaAtTimestamp({ 20u })->region.id == 2u);
	CHECK_FALSE(agenda.agendaAtTimestamp({ 30u }).has_value());
}

TEST_CASE("character agenda [prune removes ended entries]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	REQUIRE(agenda.add(test_entry(1u, 10u, 20u)));
	REQUIRE(agenda.add(test_entry(2u, 20u, 30u)));

	// act
	agenda.pruneEntriesPriorTo({ 20u });

	// check
	REQUIRE(agenda.entries().size() == 1u);
	CHECK(agenda.entries()[0].region.id == 2u);
}

// -----------------------------------------------------------------------------
// -- travel estimate
// -----------------------------------------------------------------------------

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

TEST_CASE("character agenda [travel takes longer further away and up]") {
	// arrange
	// -- three floors over the same ground, a spot on each above the other
	srat::array<csim::Zone, 3> floors {};
	srat::array<csim::ZoneRegion, 3> spots {};
	for (usize level = 0u; level < floors.size(); ++level) {
		floors[level] = csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "test",
				.worldOrigin = { 0, 0 },
				.level = static_cast<i32>(level),
				.dim = { 40u, 40u },
				.fill = skTestFloor,
			}
		);
		spots[level] = csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = "spot",
				.zone = floors[level],
				.bounds = { { 10, 10 }, { 12, 12 } },
			}
		);
	}
	csim::ZoneRegion const far = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "far",
			.zone = floors[0],
			.bounds = { { 34, 34 }, { 36, 36 } },
		}
	);
	csim::ZonePosition const start {
		.zone = floors[0],
		.position = { 2, 2 },
	};
	auto const estimate = [&](csim::ZoneRegion const region) {
		return csim::character_agenda_travel_estimate(start, region, 19u);
	};

	// check
	CHECK(estimate(far) > estimate(spots[0]));
	CHECK(estimate(spots[1]) > estimate(spots[0]));
	CHECK(estimate(spots[2]) > estimate(spots[1]));

	csim::zone_region_destroy(far);
	for (usize level = 0u; level < floors.size(); ++level) {
		csim::zone_region_destroy(spots[level]);
		csim::zone_destroy(floors[level]);
	}
}
