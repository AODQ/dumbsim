#pragma once

#include <sim/calendar.hpp>
#include <sim/person.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   the bond table, while building the world and from systems that run alone
// reads
//   the bond table, from anywhere while nothing writes

// -----------------------------------------------------------------------------
// -- bond kind
// -----------------------------------------------------------------------------
// what two people are to each other, as it really is
//
// this is the truth, which may be nothing like what anyone believes, kept apart
//   from how they feel about each other: someone can be married to a person
//   they despise

namespace csim
{
	enum struct BondKind : u8 {
		// the first is a parent of the second
		Parent,
		Sibling,
		Friend,
		// enemies, from a grudge to a feud
		Rival,
		// anything from flirting to marriage, and what is left after
		Romance,
	};

	// returns true if the order of the two people matters
	[[nodiscard]]
	auto bond_kind_ordered(BondKind const kind) -> bool;

	// in the order things usually go, though any can be skipped
	enum struct RomanceStage : u8 {
		Flirting,
		Dating,
		// sleeping together, with or without anything more
		Hookup,
		// together, and expected to be faithful
		Steady,
		Married,
		// over, which keeps how far it went as the peak
		Ex,
	};

	static constexpr u32 skRomanceStageCount = 6u;

	// returns true if being with someone else as well is cheating
	[[nodiscard]]
	auto romance_stage_committed(RomanceStage const stage) -> bool;

	// returns true unless it is over
	[[nodiscard]]
	auto romance_stage_current(RomanceStage const stage) -> bool;

	// returns how committed the stage is, from flirting at 0 to marriage at 3,
	//   and -1 once it is over
	[[nodiscard]]
	auto romance_stage_rank(RomanceStage const stage) -> i32;
}

// -----------------------------------------------------------------------------
// -- bond
// -----------------------------------------------------------------------------

namespace csim
{
	struct Bond {
		// in order for ordered kinds, otherwise the lower id first
		PersonId a;
		PersonId b;
		BondKind kind;
		// -- only for romance
		RomanceStage stage { RomanceStage::Flirting };
		// how far it ever went
		RomanceStage peak { RomanceStage::Flirting };
		CalendarTimestamp since;
		// when it reached the stage it is at
		CalendarTimestamp stageSince;

		// returns the one who isn't the person, who must be part of it
		[[nodiscard]]
		auto other(PersonId const person) const -> PersonId
		{
			return person == a ? b : a;
		}
	};

	struct BondSetInfo {
		PersonId a;
		PersonId b;
		BondKind kind;
		// only for romance
		RomanceStage stage { RomanceStage::Flirting };
		CalendarTimestamp timestamp;
	};

	// makes the two that to each other, or moves their romance along to the
	//   stage, keeping when it started
	// nothing stops anyone from having several romances at once
	auto bond_set(BondSetInfo const & setInfo) -> void;

	// the two are no longer that to each other, for romance use the ex stage
	//   instead so that it is remembered
	auto bond_end(
		PersonId const a,
		PersonId const b,
		BondKind const kind
	) -> void;

	[[nodiscard]]
	auto bond_find(
		PersonId const a,
		PersonId const b,
		BondKind const kind
	) -> std::optional<Bond>;

	// every bond the person is part of, in no particular order
	[[nodiscard]]
	auto bonds_of(PersonId const person) -> std::vector<Bond>;

	// every bond, ordered by people and kind
	[[nodiscard]]
	auto bonds() -> srat::slice<Bond const>;

	auto bonds_clear() -> void;

	// moves anything said to have happened after the cap back to it, so that
	//   history made up when building the world counts as long past
	auto bonds_timestamps_cap(CalendarTimestamp const cap) -> void;
}

// -----------------------------------------------------------------------------
// -- romance
// -----------------------------------------------------------------------------

namespace csim
{
	// every romance of the person that isn't over, the most serious first
	[[nodiscard]]
	auto bond_romances_of(PersonId const person) -> std::vector<Bond>;

	// returns who the person is committed to, the most serious if several
	[[nodiscard]]
	auto bond_partner(PersonId const person) -> std::optional<PersonId>;

	// returns true if the person is committed to someone and carrying on with
	//   anyone else
	[[nodiscard]]
	auto bond_unfaithful(PersonId const person) -> bool;
}
