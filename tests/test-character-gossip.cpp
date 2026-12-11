#include <sim/character-gossip.hpp>

#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>

#include <doctest/doctest.h>

#include <array>

static constexpr csim::CharacterName skTestWren { .given = 1u, .family = 1u };
static constexpr csim::CharacterName skTestBram { .given = 2u, .family = 2u };
static constexpr csim::CharacterName skTestAda { .given = 3u, .family = 3u };

static
auto test_report(
	csim::CharacterName const first,
	csim::CharacterName const second,
	u64 const event
) -> csim::MemoryReport
{
	auto const named = [](csim::CharacterName const name) {
		return csim::MemoryReportActor {
			.kind = csim::MemoryReportActorKind::Named,
			.name = name,
			.looks = {},
		};
	};
	return csim::MemoryReport {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { named(first), named(second), {} },
		.site = std::nullopt,
		.timestamp = {},
		.confidence = 100u,
		.event = { event },
	};
}

static
auto test_hear(
	csim::CharacterComponentMemory & memory,
	csim::MemoryReport const & report,
	csim::MemoryPersona const teller
) -> void
{
	memory.hear(
		csim::MemoryHearInfo {
			.report = report,
			.teller = teller,
			.tellerEntity = entt::null,
			.name = std::nullopt,
			.timestamp = {},
		}
	);
}

static
auto test_meet(
	csim::CharacterComponentMemory & memory,
	entt::entity const entity,
	csim::CharacterName const name
) -> csim::MemoryPersona
{
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = entity,
			.appearance = {
				.face = static_cast<u16>(entt::to_integral(entity)),
				.voice = 0u,
				.traits = {},
			},
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = name,
		},
		{}
	);
}

// -----------------------------------------------------------------------------
// -- hearing
// -----------------------------------------------------------------------------

TEST_CASE("character gossip [a new source makes it surer, a repeat doesn't]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const a = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	csim::MemoryPersona const b = (
		test_meet(memory, entt::entity { 2u }, { .given = 4u, .family = 4u })
	);
	csim::MemoryReport const report = test_report(skTestWren, skTestBram, 7u);

	// -- first told
	test_hear(memory, report, a);
	REQUIRE(memory.hearsay().size() == 1u);
	u8 const first = memory.hearsay()[0].confidence;
	CHECK(first < 100u);

	// -- told again by the same person
	test_hear(memory, report, a);
	REQUIRE(memory.hearsay().size() == 1u);
	CHECK(memory.hearsay()[0].confidence == first);
	CHECK(memory.hearsay()[0].sources.size() == 1u);

	// -- told by someone else
	test_hear(memory, report, b);
	REQUIRE(memory.hearsay().size() == 1u);
	CHECK(memory.hearsay()[0].confidence > first);
	CHECK(memory.hearsay()[0].sources.size() == 2u);
}

TEST_CASE("character gossip [accounts merge by what is said, not the truth]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const a = (
		test_meet(memory, entt::entity { 1u }, { .given = 4u, .family = 4u })
	);

	// -- different events that sound the same
	test_hear(memory, test_report(skTestWren, skTestBram, 7u), a);
	test_hear(memory, test_report(skTestWren, skTestBram, 8u), a);
	CHECK(memory.hearsay().size() == 1u);

	// -- the same event sounding different
	test_hear(memory, test_report(skTestWren, skTestAda, 7u), a);
	CHECK(memory.hearsay().size() == 2u);
}

TEST_CASE("character gossip [nothing new to someone who was there]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const a = (
		test_meet(memory, entt::entity { 1u }, { .given = 4u, .family = 4u })
	);
	csim::MemoryPersona const wren = (
		test_meet(memory, entt::entity { 2u }, skTestWren)
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = { 7u },
			.claim = {
				.action = csim::MemoryAction::Argument,
				.actorCount = 2u,
				.actors = {
					wren,
					csim::skMemoryPersonaSentinel,
					csim::skMemoryPersonaSentinel,
				},
				.site = std::nullopt,
				.timestamp = {},
			},
			.perceived = 0u,
			.salience = 0u,
			.confidence = 100u,
			.createdAt = {},
			.lastRecalled = {},
		}
	);

	// act
	test_hear(memory, test_report(skTestWren, skTestBram, 7u), a);

	// check
	CHECK(memory.hearsay().empty());
}

TEST_CASE("character gossip [hearsay is forgotten after a few days]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const a = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	test_hear(memory, test_report(skTestWren, skTestBram, 7u), a);

	// check
	memory.consolidate(csim::calendar_day_start(4u));
	CHECK(memory.hearsay().size() == 1u);
	memory.consolidate(csim::calendar_day_start(5u));
	CHECK(memory.hearsay().empty());
}

// -----------------------------------------------------------------------------
// -- picking
// -----------------------------------------------------------------------------

// returns the first thing told within a while, if any
static
auto test_pick(
	entt::registry const & registry,
	srat::slice<entt::entity const> const participants
) -> std::optional<csim::MemoryReport>
{
	for (u64 tick = 0u; tick < 500u; ++tick) {
		std::optional<csim::MemoryReport> const report = (
			csim::character_rumor_pick(
				csim::CharacterGossipPickInfo {
					.registry = registry,
					.speaker = participants[0],
					.participants = participants,
					.timestamp = { tick },
					.worldSeed = 1u,
				}
			)
		);
		if (report) { return report; }
	}
	return std::nullopt;
}

TEST_CASE("character gossip [behind backs, and not back to who told it]") {
	// arrange
	entt::registry registry;
	entt::entity const speaker = registry.create();
	entt::entity const listener = registry.create();
	entt::entity const wren = registry.create();
	entt::entity const source = registry.create();
	auto & memory = registry.emplace<csim::CharacterComponentMemory>(speaker);
	test_meet(memory, wren, skTestWren);
	csim::MemoryPersona const told = test_meet(memory, source, skTestAda);
	std::array<entt::entity, 2> participants { speaker, listener };

	// -- nothing to tell
	CHECK_FALSE(test_pick(registry, { participants.data(), 2u }).has_value());

	// -- told to someone uninvolved
	test_hear(memory, test_report(skTestWren, skTestBram, 7u), told);
	std::optional<csim::MemoryReport> const report = (
		test_pick(registry, { participants.data(), 2u })
	);
	REQUIRE(report.has_value());
	CHECK(report->actors[0].name == skTestWren);
	CHECK(report->confidence < 100u);

	// -- not in front of whoever it is about
	participants[1] = wren;
	CHECK_FALSE(test_pick(registry, { participants.data(), 2u }).has_value());

	// -- not to whoever told it
	participants[1] = source;
	CHECK_FALSE(test_pick(registry, { participants.data(), 2u }).has_value());
}
