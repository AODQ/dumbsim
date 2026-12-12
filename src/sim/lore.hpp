#pragma once

#include <sim/bond.hpp>
#include <sim/calendar.hpp>
#include <sim/person.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <array>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   the chronicle, only from systems that run alone and while building the
//   world
// reads
//   the chronicle, from anywhere while nothing writes

// -----------------------------------------------------------------------------
// -- lore day
// -----------------------------------------------------------------------------
// when something happened, in days since the world began, negative for what
//   happened before it, so that history made up when the world is built and
//   what happens once it runs share one timeline

namespace csim
{
	struct LoreDay {
		i64 value;

		auto operator<=>(LoreDay const &) const = default;
	};

	static constexpr i64 skLoreDaysPerYear = (
		static_cast<i64>(skCalendarDaysPerMonth * skCalendarMonthsPerYear)
	);

	// days added to the calendar's to tell when something happened, negative
	//   while history is being made up
	auto lore_clock_offset_set(i64 const days) -> void;

	[[nodiscard]]
	auto lore_clock_offset() -> i64;

	// returns the lore day of the timestamp
	[[nodiscard]]
	auto lore_day(CalendarTimestamp const timestamp) -> LoreDay;
}

// -----------------------------------------------------------------------------
// -- lore entry
// -----------------------------------------------------------------------------
// something that really happened between people, the truth that whatever
//   anyone believes may differ from

namespace csim
{
	enum struct LoreKind : u8 {
		// -- family, from before anything is told
		// the first is a parent of the second
		Parent,
		Siblings,

		// -- friends and enemies
		Befriended,
		FellOut,
		// enemies, from before anything is told
		Rivals,

		// -- romance, the first and second, at the stage
		Flirted,
		// went as far as the stage
		Courted,
		// the first asked the second to go as far as the stage, who said no
		Refused,
		// the first ended it with the second
		BrokeUp,
		// flirting that went nowhere was forgotten
		Faded,

		// -- cheating, the first carrying on with the second behind the
		//   third's back
		Affair,
		// the first heard the second was seeing the third
		Suspected,
		// the first accused the second of seeing the third
		Accused,
		// the second denied seeing the third to the first, and it was true
		Denied,
		// the second denied seeing the third to the first, which was a lie
		Lied,
		// the second admitted seeing the third to the first, and left
		Admitted,
		// the second confessed seeing the third to the first
		Confessed,
		// the first forgave the second
		Forgave,
	};

	static constexpr u32 skLoreKindCount = 18u;

	static constexpr u32 skLoreActorsMax = 3u;

	struct LoreEntry {
		LoreDay day;
		LoreKind kind;
		u8 actorCount;
		std::array<PersonId, skLoreActorsMax> actors;
		// only for romance
		RomanceStage stage { RomanceStage::Flirting };
		// unknown to whoever it would hurt, until found out
		bool secret { false };
		// already so when the world began, rather than told of as it happened
		bool seeded { false };
	};

	struct LoreRecordInfo {
		LoreKind kind;
		std::array<PersonId, skLoreActorsMax> actors {
			skPersonIdSentinel,
			skPersonIdSentinel,
			skPersonIdSentinel,
		};
		RomanceStage stage { RomanceStage::Flirting };
		CalendarTimestamp timestamp;
		bool secret { false };
		bool seeded { false };
	};

	// adds to the chronicle, revealing whatever the entry brings to light,
	//   such as an affair once confessed
	auto lore_record(LoreRecordInfo const & recordInfo) -> void;

	// every entry, in the order they happened
	[[nodiscard]]
	auto lore_entries() -> srat::slice<LoreEntry const>;

	// every entry the person is part of, in the order they happened
	[[nodiscard]]
	auto lore_entries_of(PersonId const person) -> std::vector<LoreEntry>;

	// returns true if the person is one of the entry's actors
	[[nodiscard]]
	auto lore_entry_involves(
		LoreEntry const & entry,
		PersonId const person
	) -> bool;

	// returns true if the entry is romance or cheating, rather than family
	//   or friends
	[[nodiscard]]
	auto lore_kind_romantic(LoreKind const kind) -> bool;

	// forgets everything
	auto lore_clear() -> void;
}

// -----------------------------------------------------------------------------
// -- lore theme
// -----------------------------------------------------------------------------
// what someone's past amounts to, scored from what happened to it, older
//   things counting for less
//
// each is felt for what it knows of, and hidden for what it doesn't, such as
//   being cheated on behind its back or believing a lie

namespace csim
{
	enum struct LoreTheme : u8 {
		// cheated on
		Betrayed,
		// believed a partner's lie
		Deceived,
		// left by someone
		Abandoned,
		// asked for more and turned down
		Rejected,
		// left someone
		Heartbreaker,
		// cheated on someone
		Unfaithful,
		// forgave a cheat
		Forgiving,
		// years with whoever it is with now
		Devoted,
		// enemies made and friendships lost
		Feuding,
		// friends made
		Befriending,
	};

	static constexpr u32 skLoreThemeCount = 10u;

	struct LoreThemeScore {
		f32 felt;
		f32 hidden;
	};

	struct LoreThemes {
		std::array<LoreThemeScore, skLoreThemeCount> scores;
		// how much hurt and wrongdoing there is in it, as felt and hidden
		f32 turmoil;
		f32 turmoilHidden;

		[[nodiscard]]
		auto score(LoreTheme const theme) const -> LoreThemeScore const &
		{
			return scores[static_cast<u32>(theme)];
		}
	};

	// returns true if the theme is a hurt or a wrong rather than something good
	[[nodiscard]]
	auto lore_theme_troubled(LoreTheme const theme) -> bool;

	// returns what the person's past amounts to by the day
	[[nodiscard]]
	auto lore_themes(PersonId const person, LoreDay const now) -> LoreThemes;

	// returns what everyone's past amounts to by the day, by person id, in
	//   one pass over the chronicle
	[[nodiscard]]
	auto lore_themes_all(LoreDay const now) -> std::vector<LoreThemes>;
}
