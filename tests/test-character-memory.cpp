#include <sim/character-memory.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

// a zone with an office site to be seen at
struct TestMemory {
	csim::Zone zone;
	csim::ZoneRegion officeArea;
	csim::WorldSite office;
	csim::CharacterComponentMemory memory;
};

static
auto test_memory_create(TestMemory & test) -> void
{
	test.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 10u, 10u },
			.fill = skTestFloor,
		}
	);
	test.officeArea = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "office",
			.zone = test.zone,
			.bounds = { { 1, 1 }, { 5, 5 } },
		}
	);
	test.office = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "office",
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	csim::world_site_area_add(
		test.office,
		{ .region = test.officeArea, .role = csim::WorldSiteAreaRole::Desks }
	);
}

static
auto test_memory_destroy(TestMemory & test) -> void
{
	csim::world_site_destroy(test.office);
	csim::zone_region_destroy(test.officeArea);
	csim::zone_destroy(test.zone);
}

static
auto test_memory_observe(
	TestMemory & test,
	u32 const entity,
	u64 const tick,
	bool const named
) -> csim::MemoryPersona
{
	std::optional<csim::CharacterName> const name = (
		named
		? std::optional { csim::CharacterName { .given = 1u, .family = 1u } }
		: std::nullopt
	);
	return test.memory.observe(
		csim::MemoryPersonaObservation {
			.entity = entt::entity { entity },
			.appearance = {
				.face = static_cast<u16>(entity),
				.voice = 0u,
				.traits = {},
			},
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = name,
		},
		{ tick }
	);
}

static
auto test_day(u64 const day) -> csim::CalendarTimestamp
{
	return csim::calendar_day_start(day);
}

TEST_CASE("character memory [seen at work on enough days becomes a fact]") {
	// arrange
	TestMemory test;
	test_memory_create(test);
	csim::MemoryPersona const coworker = (
		test_memory_observe(test, 1u, 0u, false)
	);

	// act
	// -- seen at the office on three days, counted once a day
	for (u64 day = 0u; day < 3u; ++day) {
		test.memory.recordSighting(coworker, test.office, test_day(day));
		test.memory.recordSighting(
			coworker,
			test.office,
			test_day(day) + csim::calendar_hours(2u)
		);
		test.memory.consolidate(test_day(day) + csim::calendar_hours(23u));
	}

	// check
	std::vector<csim::MemoryFact> const facts = (
		test.memory.factsAbout(coworker)
	);
	REQUIRE(facts.size() == 1u);
	CHECK(facts[0].kind == csim::MemoryFactKind::WorksAt);
	CHECK(facts[0].site.id == test.office.id);
	CHECK(facts[0].days == 3u);

	test_memory_destroy(test);
}

TEST_CASE("character memory [unnamed strangers are forgotten, names kept]") {
	// arrange
	TestMemory test;
	test_memory_create(test);
	csim::MemoryPersona const stranger = (
		test_memory_observe(test, 1u, 0u, false)
	);
	csim::MemoryPersona const introduced = (
		test_memory_observe(test, 2u, 0u, true)
	);

	// act
	for (u64 day = 1u; day <= 4u; ++day) {
		test.memory.consolidate(test_day(day));
	}

	// check
	CHECK_FALSE(test.memory.personas().valid(stranger));
	CHECK(test.memory.personas().valid(introduced));

	test_memory_destroy(test);
}

TEST_CASE("character memory [talking builds familiarity, which fades]") {
	// arrange
	TestMemory test;
	test_memory_create(test);
	csim::MemoryPersona const friendly = (
		test_memory_observe(test, 1u, 0u, true)
	);

	// act
	test.memory.recordExchange(friendly, { 10u });
	test.memory.recordExchange(friendly, { 20u });
	u16 const talked = test.memory.personas().data(friendly).familiarity;
	test.memory.consolidate(test_day(1u));
	u16 const faded = test.memory.personas().data(friendly).familiarity;

	// check
	CHECK(talked > 0u);
	CHECK(faded < talked);
	REQUIRE(test.memory.exchangeWith(friendly).has_value());
	CHECK(test.memory.exchangeWith(friendly)->count == 2u);
	CHECK(test.memory.exchangeWith(friendly)->last.tick == 20u);

	test_memory_destroy(test);
}
