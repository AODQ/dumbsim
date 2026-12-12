#include <sim/character-memory.hpp>
#include <sim/memory-tie.hpp>

#include <doctest/doctest.h>

using Kind = csim::MemoryTieKind;

static constexpr csim::MemoryPersona skTestSelf = csim::skMemoryPersonaSelf;
static constexpr csim::MemoryPersona skTestA { .index = 0u, .generation = 1u };
static constexpr csim::MemoryPersona skTestB { .index = 1u, .generation = 1u };

static
auto test_reason(
	csim::MemoryAction const action,
	i8 const change,
	u64 const tick = 0u
) -> csim::MemoryTieReason
{
	return csim::MemoryTieReason {
		.action = action,
		.change = change,
		.source = skTestSelf,
		.timestamp = { tick },
	};
}

// -----------------------------------------------------------------------------
// -- ties
// -----------------------------------------------------------------------------

TEST_CASE("memory tie [each way and kind apart, neutral until changed]") {
	// arrange
	csim::MemoryTieTable table {};
	CHECK(table.strength(skTestSelf, skTestA, Kind::Liking) == 0);

	// act
	using Action = csim::MemoryAction;
	table.change(
		skTestSelf,
		skTestA,
		Kind::Liking,
		test_reason(Action::Conversation, 30)
	);
	table.change(
		skTestA,
		skTestB,
		Kind::Liking,
		test_reason(Action::Argument, -90)
	);
	table.change(
		skTestA,
		skTestB,
		Kind::Liking,
		test_reason(Action::Argument, -90)
	);

	// check
	CHECK(table.strength(skTestSelf, skTestA, Kind::Liking) == 30);
	CHECK(table.strength(skTestA, skTestSelf, Kind::Liking) == 0);
	CHECK(table.strength(skTestSelf, skTestA, Kind::Household) == 0);
	CHECK(table.strength(skTestA, skTestB, Kind::Liking) == -100);
	CHECK(table.tiesOf(skTestA).size() == 2u);
	CHECK(table.tiesOf(skTestB).size() == 1u);
	table.forget(skTestB);
	CHECK(table.ties().size() == 1u);
}

TEST_CASE("memory tie [remembers the last reasons, the same ones as one]") {
	// arrange
	csim::MemoryTieTable table {};
	auto const change = [&](csim::MemoryAction const action, i8 const by) {
		table.change(
			skTestSelf,
			skTestA,
			Kind::Liking,
			test_reason(action, by)
		);
	};

	// act
	change(csim::MemoryAction::Cohabitation, 5);
	change(csim::MemoryAction::Conversation, 2);
	change(csim::MemoryAction::Conversation, 2);
	change(csim::MemoryAction::Argument, -3);
	change(csim::MemoryAction::Opinion, 1);

	// check
	std::optional<csim::MemoryTie> const tie = (
		table.find(skTestSelf, skTestA, Kind::Liking)
	);
	REQUIRE(tie.has_value());
	CHECK(tie->strength == 7);
	REQUIRE(tie->reasonCount == 3u);
	CHECK(tie->reasons[0].action == csim::MemoryAction::Conversation);
	CHECK(tie->reasons[0].change == 4);
	CHECK(tie->reasons[1].action == csim::MemoryAction::Argument);
	CHECK(tie->reasons[2].action == csim::MemoryAction::Opinion);
}

TEST_CASE("memory tie [strong feelings last longer, facts for good]") {
	// arrange
	csim::MemoryTieTable table {};
	auto const start = [&](Kind const kind, i8 const strength) {
		table.change(
			skTestSelf,
			kind == Kind::Household ? skTestB : skTestA,
			kind,
			test_reason(csim::MemoryAction::Opinion, strength)
		);
	};
	start(Kind::Liking, -20);
	start(Kind::Household, 100);

	// act
	for (u32 night = 0u; night < 5u; ++night) { table.fade(); }

	// check
	CHECK(table.strength(skTestSelf, skTestA, Kind::Liking) == -10);
	CHECK(table.strength(skTestSelf, skTestB, Kind::Household) == 100);
	for (u32 night = 0u; night < 5u; ++night) { table.fade(); }
	CHECK_FALSE(table.find(skTestSelf, skTestA, Kind::Liking).has_value());
	CHECK(table.ties().size() == 1u);
}

// -----------------------------------------------------------------------------
// -- effects
// -----------------------------------------------------------------------------

static
auto test_argument(
	csim::MemoryPersona const first,
	csim::MemoryPersona const second
) -> csim::MemoryClaim
{
	return csim::MemoryClaim {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { first, second, csim::skMemoryPersonaSentinel },
		.site = std::nullopt,
		.timestamp = {},
	};
}

TEST_CASE("memory tie [attraction settles fast, respect stays, fear wanes]") {
	// arrange
	using Action = csim::MemoryAction;
	csim::MemoryTieTable table {};
	table.restAssign(skTestSelf, skTestA, Kind::Attraction, 20);
	table.change(
		skTestSelf,
		skTestA,
		Kind::Attraction,
		test_reason(Action::Banter, 80)
	);
	table.change(
		skTestSelf,
		skTestA,
		Kind::Respect,
		test_reason(Action::Banter, 50)
	);
	table.change(
		skTestSelf,
		skTestA,
		Kind::Fear,
		test_reason(Action::Punch, 30)
	);

	// act
	for (u32 night = 0u; night < 5u; ++night) { table.fade(); }

	// check
	CHECK(table.strength(skTestSelf, skTestA, Kind::Attraction) == 40);
	CHECK(table.strength(skTestSelf, skTestA, Kind::Respect) == 50);
	CHECK(table.strength(skTestSelf, skTestA, Kind::Fear) == 25);
	// -- back where it rests, which a strong feeling nudged along
	for (u32 night = 0u; night < 5u; ++night) { table.fade(); }
	CHECK(table.strength(skTestSelf, skTestA, Kind::Attraction) == 25);
	CHECK(table.find(skTestSelf, skTestA, Kind::Attraction)->rest == 25);
}

TEST_CASE("memory tie [fear is never less than none]") {
	// arrange
	csim::MemoryTieTable table {};

	// act
	table.change(
		skTestSelf,
		skTestA,
		Kind::Fear,
		test_reason(csim::MemoryAction::Reconciliation, -40)
	);
	table.restAssign(skTestSelf, skTestA, Kind::Fear, -20);

	// check
	REQUIRE(table.find(skTestSelf, skTestA, Kind::Fear));
	CHECK(table.find(skTestSelf, skTestA, Kind::Fear)->strength == 0);
	CHECK(table.find(skTestSelf, skTestA, Kind::Fear)->rest == 0);
	table.fade();
	CHECK(!table.find(skTestSelf, skTestA, Kind::Fear));
}

TEST_CASE("memory tie [what happens changes ties, less so by hearsay]") {
	// arrange
	csim::MemoryTieTable table {};
	auto const apply = [&](
		csim::MemoryClaim const & claim,
		csim::MemoryPersona const source,
		u32 const confidence
	) {
		csim::memory_claim_apply(
			csim::MemoryClaimApplyInfo {
				.ties = table,
				.claim = claim,
				.news = 0xFFu,
				.source = source,
				.confidence = confidence,
				.timestamp = {},
			}
		);
	};

	// -- one's own argument, both ways
	apply(test_argument(skTestSelf, skTestA), skTestSelf, 100u);
	i32 const own = table.strength(skTestSelf, skTestA, Kind::Liking);
	CHECK(own < 0);
	CHECK(table.strength(skTestA, skTestSelf, Kind::Liking) == own);

	// -- someone else's, heard of
	apply(test_argument(skTestA, skTestB), skTestA, 50u);
	i32 const heard = table.strength(skTestA, skTestB, Kind::Liking);
	CHECK(heard < 0);
	CHECK(heard > own);

	// -- nothing about someone unknown
	usize const before = table.ties().size();
	apply(
		test_argument(skTestB, csim::skMemoryPersonaSentinel),
		skTestSelf,
		100u
	);
	CHECK(table.ties().size() == before);
}

TEST_CASE("memory tie [a limit holds changes back, never pulls back]") {
	CHECK(csim::memory_tie_change_limit(0, 50, 30) == 30);
	CHECK(csim::memory_tie_change_limit(20, 50, 30) == 10);
	CHECK(csim::memory_tie_change_limit(60, 50, 30) == 0);
	CHECK(csim::memory_tie_change_limit(60, -5, 30) == -5);
	CHECK(csim::memory_tie_change_limit(-25, -50, 30) == -5);
	CHECK(csim::memory_tie_change_limit(-80, -5, 30) == 0);
}

// -----------------------------------------------------------------------------
// -- opinions
// -----------------------------------------------------------------------------

static constexpr csim::CharacterName skTestAda { .given = 1u, .family = 1u };
static constexpr csim::CharacterName skTestBram { .given = 2u, .family = 2u };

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

// tells the character what the teller thinks of the one named
static
auto test_opinion(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const teller,
	csim::CharacterName const about,
	i32 const strength
) -> void
{
	csim::MemoryReport const report {
		.action = csim::MemoryAction::Opinion,
		.actorCount = 2u,
		.actors = {{
			{
				.kind = csim::MemoryReportActorKind::Teller,
				.name = {},
				.looks = {},
			},
			{
				.kind = csim::MemoryReportActorKind::Named,
				.name = about,
				.looks = {},
			},
			{},
		}},
		.site = std::nullopt,
		.timestamp = {},
		.confidence = 100u,
		.event = {},
	};
	memory.hearOpinion(
		csim::MemoryHearInfo {
			.report = report,
			.teller = teller,
			.tellerEntity = entt::null,
			.name = std::nullopt,
			.timestamp = {},
		},
		csim::MemoryOpinionInfo {
			.kind = Kind::Liking,
			.strength = strength,
			.about = {},
			.personality = {},
		}
	);
}

TEST_CASE("memory tie [an opinion is believed, and sways friends once]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const ada = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	csim::MemoryPersona const bram = (
		test_meet(memory, entt::entity { 2u }, skTestBram)
	);

	// -- from a stranger, it says what they think and no more
	test_opinion(memory, ada, skTestBram, -90);
	CHECK(memory.ties().strength(ada, bram, Kind::Liking) < -20);
	CHECK(memory.liking(bram) == 0);

	// -- from a friend, it rubs off
	memory.tiesMut().change(
		skTestSelf,
		ada,
		Kind::Liking,
		test_reason(csim::MemoryAction::Conversation, 60)
	);
	test_opinion(memory, ada, skTestBram, -90);
	i32 const swayed = memory.liking(bram);
	CHECK(swayed < 0);

	// -- saying it again doesn't
	test_opinion(memory, ada, skTestBram, -90);
	CHECK(memory.liking(bram) == swayed);
	CHECK(memory.ties().strength(ada, bram, Kind::Liking) < -50);
}

TEST_CASE("memory tie [company is liked better, every so often]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const ada = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);

	// act and check
	memory.recordExchange(ada, { 0u });
	i32 const once = memory.liking(ada);
	CHECK(once > 0);
	memory.recordExchange(ada, { 5u });
	CHECK(memory.liking(ada) == once);
	memory.recordExchange(ada, csim::calendar_timestamp_at(0u, 2u, 0u));
	CHECK(memory.liking(ada) > once);

	// -- others getting along is only kept if it adds to something
	csim::MemoryPersona const bram = (
		test_meet(memory, entt::entity { 2u }, skTestBram)
	);
	memory.recordCompany(ada, bram, {});
	CHECK(memory.ties().strength(ada, bram, Kind::Liking) == 0);
	memory.tiesMut().change(
		ada,
		bram,
		Kind::Liking,
		test_reason(csim::MemoryAction::Opinion, 20)
	);
	memory.recordCompany(ada, bram, {});
	CHECK(memory.ties().strength(ada, bram, Kind::Liking) > 20);
}

TEST_CASE("memory tie [avoided the day of an argument, or when despised]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const ada = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	auto const change = [&](i8 const by) {
		memory.tiesMut().change(
			skTestSelf,
			ada,
			Kind::Liking,
			test_reason(csim::MemoryAction::Argument, by)
		);
	};
	csim::CalendarTimestamp const later = csim::calendar_day_start(1u);

	// check
	change(-25);
	CHECK(memory.avoiding(ada, { 10u }));
	CHECK_FALSE(memory.avoiding(ada, later));
	change(-25);
	CHECK(memory.avoiding(ada, later));
}

// -----------------------------------------------------------------------------
// -- irritation
// -----------------------------------------------------------------------------

TEST_CASE("memory tie [the opposite opinion irritates, and is remembered]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const ada = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	csim::MemoryPersona const bram = (
		test_meet(memory, entt::entity { 2u }, skTestBram)
	);
	memory.tiesMut().change(
		skTestSelf,
		bram,
		Kind::Liking,
		test_reason(csim::MemoryAction::Conversation, 50)
	);

	// -- agreeing doesn't
	test_opinion(memory, ada, skTestBram, 60);
	CHECK(memory.irritation(ada) == 0);
	CHECK_FALSE(memory.disagreement().has_value());

	// -- disagreeing does
	test_opinion(memory, ada, skTestBram, -60);
	CHECK(memory.irritation(ada) > 0);
	REQUIRE(memory.disagreement().has_value());
	CHECK(memory.disagreement()->with == ada);
	CHECK(memory.disagreement()->about == csim::MemorySubject { bram });
}

TEST_CASE("memory tie [irritation wears off, but costs some liking]") {
	// arrange
	auto const after = [](u8 const tolerance) {
		csim::CharacterComponentMemory memory;
		csim::MemoryPersona const ada = (
			test_meet(memory, entt::entity { 1u }, skTestAda)
		);
		memory.tiesMut().change(
			skTestSelf,
			ada,
			Kind::Liking,
			test_reason(csim::MemoryAction::Conversation, 50)
		);
		memory.irritate(ada, 60, csim::MemoryAction::Friction, {});
		csim::CharacterPersonality personality {};
		personality.tolerance = tolerance;
		memory.consolidate(csim::calendar_day_start(1u), personality);
		CHECK(memory.irritation(ada) < 60);
		CHECK(memory.irritation(ada) > 0);
		i32 const liking = memory.liking(ada);
		memory.consolidate(csim::calendar_day_start(2u), personality);
		memory.consolidate(csim::calendar_day_start(3u), personality);
		CHECK(memory.irritation(ada) == 0);
		return liking;
	};

	// check
	CHECK(after(0u) < after(100u));
	CHECK(after(100u) < 50);
}

TEST_CASE("memory tie [an argument stays unresolved until made up]") {
	// arrange
	csim::CharacterComponentMemory memory;
	csim::MemoryPersona const ada = (
		test_meet(memory, entt::entity { 1u }, skTestAda)
	);
	auto const change = [&](csim::MemoryAction const action, u64 const tick) {
		memory.tiesMut().change(
			skTestSelf,
			ada,
			Kind::Liking,
			test_reason(action, 1, tick)
		);
	};
	csim::CalendarTimestamp const tomorrow = csim::calendar_day_start(1u);

	// check
	CHECK_FALSE(memory.unresolved(ada, tomorrow));
	change(csim::MemoryAction::Argument, 100u);
	CHECK_FALSE(memory.unresolved(ada, { 200u }));
	CHECK(memory.unresolved(ada, tomorrow));
	change(csim::MemoryAction::Reconciliation, tomorrow.tick);
	CHECK_FALSE(memory.unresolved(ada, tomorrow));
}
