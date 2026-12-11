#include <sim/memory-report.hpp>

#include <doctest/doctest.h>

static constexpr u8 skTestCuesNear = (
	static_cast<u8>(csim::MemoryPersonaCue::Face)
);

static constexpr csim::CharacterName skTestWren { .given = 1u, .family = 1u };
static constexpr csim::CharacterName skTestBram { .given = 2u, .family = 2u };

// someone tall, differing from others only by face
static
auto test_meet(
	csim::MemoryPersonaTable & table,
	u32 const entity,
	std::optional<csim::CharacterName> const name
) -> csim::MemoryPersona
{
	return table.recognise(
		csim::MemoryPersonaObservation {
			.entity = entt::entity { entity },
			.appearance = {
				.face = static_cast<u16>(entity),
				.voice = 0u,
				.traits = { 0b010011100u },
			},
			.cues = skTestCuesNear,
			.name = name,
		},
		{}
	);
}

static
auto test_claim(
	csim::MemoryPersona const first,
	csim::MemoryPersona const second,
	u64 const tick = 0u
) -> csim::MemoryClaim
{
	return csim::MemoryClaim {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { first, second, csim::skMemoryPersonaSentinel },
		.site = std::nullopt,
		.timestamp = { tick },
	};
}

// tells the claim to a listener who knows the teller
static
auto test_tell(
	csim::MemoryClaim const & claim,
	csim::MemoryPersonaTable const & teller,
	csim::MemoryPersonaTable & listener,
	csim::MemoryPersona const tellerPersona,
	std::optional<csim::CharacterName> const listenerName
) -> csim::MemoryClaim
{
	csim::MemoryReport const report = csim::memory_report_create(
		csim::MemoryReportCreateInfo {
			.claim = claim,
			.personas = teller,
			.confidence = 100u,
			.event = {},
		}
	);
	return csim::memory_report_understand(
		csim::MemoryReportUnderstandInfo {
			.report = report,
			.personas = listener,
			.teller = tellerPersona,
			.name = listenerName,
			.timestamp = {},
		}
	);
}

// -----------------------------------------------------------------------------
// -- telling
// -----------------------------------------------------------------------------

TEST_CASE("memory report [the teller and people named are understood]") {
	// arrange
	csim::MemoryPersonaTable teller {};
	csim::MemoryPersonaTable listener {};
	csim::MemoryPersona const wren = test_meet(teller, 1u, skTestWren);
	csim::MemoryPersona const knownTeller = (
		test_meet(listener, 9u, std::nullopt)
	);
	csim::MemoryPersona const knownWren = test_meet(listener, 1u, skTestWren);

	// act
	csim::MemoryClaim const claim = (
		test_tell(
			test_claim(csim::skMemoryPersonaSelf, wren),
			teller,
			listener,
			knownTeller,
			skTestBram
		)
	);

	// check
	CHECK(claim.actors[0] == knownTeller);
	CHECK(claim.actors[1] == knownWren);
}

TEST_CASE("memory report [names never met are learned, its own is itself]") {
	// arrange
	csim::MemoryPersonaTable teller {};
	csim::MemoryPersonaTable listener {};
	csim::MemoryPersona const wren = test_meet(teller, 1u, skTestWren);
	csim::MemoryPersona const bram = test_meet(teller, 2u, skTestBram);
	csim::MemoryPersona const knownTeller = (
		test_meet(listener, 9u, std::nullopt)
	);

	// act
	csim::MemoryClaim const claim = (
		test_tell(
			test_claim(wren, bram),
			teller,
			listener,
			knownTeller,
			skTestBram
		)
	);

	// check
	REQUIRE(listener.valid(claim.actors[0]));
	CHECK(listener.data(claim.actors[0]).name == skTestWren);
	CHECK(claim.actors[1] == csim::skMemoryPersonaSelf);

	// -- and known by face once introduced
	CHECK(test_meet(listener, 1u, skTestWren) == claim.actors[0]);
}

TEST_CASE("memory report [a stranger is taken for someone who looks alike]") {
	// arrange
	csim::MemoryPersonaTable teller {};
	csim::MemoryPersonaTable listener {};
	csim::MemoryPersona const stranger = test_meet(teller, 1u, std::nullopt);
	csim::MemoryPersona const knownTeller = test_meet(listener, 9u, skTestBram);

	// -- nobody but the teller fits
	csim::MemoryClaim const unknown = (
		test_tell(
			test_claim(csim::skMemoryPersonaSelf, stranger),
			teller,
			listener,
			knownTeller,
			std::nullopt
		)
	);
	CHECK(unknown.actors[1] == csim::skMemoryPersonaSentinel);

	// -- another person who looks alike
	csim::MemoryPersona const alike = test_meet(listener, 5u, skTestWren);
	csim::MemoryClaim const mixedUp = (
		test_tell(
			test_claim(csim::skMemoryPersonaSelf, stranger),
			teller,
			listener,
			knownTeller,
			std::nullopt
		)
	);
	CHECK(mixedUp.actors[1] == alike);

	// -- no telling which when more than one does
	test_meet(listener, 6u, std::nullopt);
	csim::MemoryClaim const unsure = (
		test_tell(
			test_claim(csim::skMemoryPersonaSelf, stranger),
			teller,
			listener,
			knownTeller,
			std::nullopt
		)
	);
	CHECK(unsure.actors[1] == csim::skMemoryPersonaSentinel);
}

// -----------------------------------------------------------------------------
// -- agreement
// -----------------------------------------------------------------------------

TEST_CASE("memory claim [fits another account of the same thing]") {
	// arrange
	csim::MemoryPersona const a { .index = 0u, .generation = 1u };
	csim::MemoryPersona const b { .index = 1u, .generation = 1u };
	csim::MemoryPersona const c { .index = 2u, .generation = 1u };
	u64 const day = csim::skCalendarTicksPerDay;

	// check
	// -- the same people, or someone unknown
	csim::MemoryClaim const claim = test_claim(a, b, day);
	CHECK(csim::memory_claim_fits(claim, test_claim(a, b, day + 10u)));
	CHECK(
		csim::memory_claim_fits(
			claim,
			test_claim(a, csim::skMemoryPersonaSentinel, day - 10u)
		)
	);

	// -- other people, another time, another kind of thing
	CHECK_FALSE(csim::memory_claim_fits(claim, test_claim(a, c, day)));
	CHECK_FALSE(csim::memory_claim_fits(claim, test_claim(a, b, day * 2u)));
	csim::MemoryClaim punch = claim;
	punch.action = csim::MemoryAction::Punch;
	CHECK_FALSE(csim::memory_claim_fits(claim, punch));
}
