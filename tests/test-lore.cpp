#include <sim/bond.hpp>
#include <sim/lore.hpp>

#include <doctest/doctest.h>

static constexpr csim::PersonId skTestWren { .value = 0u };
static constexpr csim::PersonId skTestBram { .value = 1u };
static constexpr csim::PersonId skTestIsolde { .value = 2u };
static constexpr csim::PersonId skTestNone = csim::skPersonIdSentinel;

static
auto test_lore(
	csim::LoreKind const kind,
	std::array<csim::PersonId, csim::skLoreActorsMax> const & actors,
	u64 const day,
	bool const secret = false
) -> void
{
	csim::lore_record(
		csim::LoreRecordInfo {
			.kind = kind,
			.actors = actors,
			.stage = csim::RomanceStage::Married,
			.timestamp = csim::CalendarTimestamp {} + csim::calendar_days(day),
			.secret = secret,
		}
	);
}

TEST_CASE("lore [kept in the order it happened, history before the world]") {
	// arrange
	csim::lore_clear();
	std::array<csim::PersonId, 3> const couple {
		skTestWren,
		skTestBram,
		skTestNone,
	};
	test_lore(csim::LoreKind::Courted, couple, 5u);

	// act
	// -- told after the fact, from before the world began
	csim::lore_clock_offset_set(-100);
	test_lore(csim::LoreKind::Flirted, couple, 0u);
	csim::lore_clock_offset_set(0);

	// check
	srat::slice<csim::LoreEntry const> const entries = csim::lore_entries();
	REQUIRE(entries.size() == 2u);
	CHECK(entries[0].kind == csim::LoreKind::Flirted);
	CHECK(entries[0].day.value == -100);
	CHECK(entries[1].day.value == 5);
	CHECK(entries[1].actorCount == 2u);
	CHECK(csim::lore_entries_of(skTestIsolde).empty());
	CHECK(csim::lore_entries_of(skTestWren).size() == 2u);
	csim::lore_clear();
}

TEST_CASE("lore [a secret affair hurts unknown until it is confessed]") {
	// arrange
	csim::lore_clear();
	test_lore(
		csim::LoreKind::Affair,
		{ skTestBram, skTestIsolde, skTestWren },
		1u,
		true
	);
	test_lore(
		csim::LoreKind::Lied,
		{ skTestWren, skTestBram, skTestIsolde },
		2u,
		true
	);
	csim::LoreDay const now { 3 };

	// check
	// -- hurt behind her back, and he knows what he did
	csim::LoreThemes const before = csim::lore_themes(skTestWren, now);
	using Theme = csim::LoreTheme;
	CHECK(before.score(Theme::Betrayed).felt == 0.0f);
	CHECK(before.score(Theme::Betrayed).hidden > 0.0f);
	CHECK(before.score(Theme::Deceived).hidden > 0.0f);
	CHECK(before.turmoil == 0.0f);
	CHECK(before.turmoilHidden > 0.0f);
	csim::LoreThemes const his = csim::lore_themes(skTestBram, now);
	CHECK(his.score(Theme::Unfaithful).felt > 0.0f);

	// act
	test_lore(
		csim::LoreKind::Confessed,
		{ skTestWren, skTestBram, skTestIsolde },
		3u
	);

	// check
	// -- felt once found out, the lie along with it
	csim::LoreThemes const after = csim::lore_themes(skTestWren, now);
	CHECK(after.score(Theme::Betrayed).felt > 0.0f);
	CHECK(after.score(Theme::Betrayed).hidden == 0.0f);
	CHECK(after.score(Theme::Deceived).felt > 0.0f);
	CHECK(after.turmoil > 0.0f);
	csim::lore_clear();
}

TEST_CASE("lore [old hurts count for less than new ones]") {
	// arrange
	csim::lore_clear();
	std::array<csim::PersonId, 3> const parting {
		skTestBram,
		skTestWren,
		skTestNone,
	};
	test_lore(csim::LoreKind::BrokeUp, parting, 0u);
	using Theme = csim::LoreTheme;

	// act
	f32 const fresh = csim::lore_themes(
		skTestWren,
		csim::LoreDay { 0 }
	).score(Theme::Abandoned).felt;
	f32 const old = csim::lore_themes(
		skTestWren,
		csim::LoreDay { csim::skLoreDaysPerYear * 6 }
	).score(Theme::Abandoned).felt;

	// check
	CHECK(fresh > 0.0f);
	CHECK(old < fresh);
	CHECK(
		csim::lore_themes(skTestBram, csim::LoreDay { 0 })
			.score(Theme::Heartbreaker).felt > 0.0f
	);
	csim::lore_clear();
}
