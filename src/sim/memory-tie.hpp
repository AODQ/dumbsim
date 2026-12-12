#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>
#include <sim/memory-subject.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <array>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- memory tie
// -----------------------------------------------------------------------------
// what someone believes a person feels about another or about a place, where
//   the people may include itself

namespace csim
{
	enum struct MemoryTieKind : u8 {
		// from despising to adoring
		Liking,
		// living together
		Household,
		// from calm to furious, which wears off within days
		Irritation,
		// from trusting to certain of being lied to
		Distrust,
		// from repulsed to infatuated, which swings wildly and soon settles
		//   back to wherever chemistry leaves it
		Attraction,
		// from contempt to admiration, built up slowly and kept
		Respect,
		// from unafraid to terrified, never below zero, which wears off slowly
		Fear,
	};

	// strength is at most this, either way
	static constexpr i32 skMemoryTieStrengthMax = 100;

	// something that changed a tie
	struct MemoryTieReason {
		MemoryAction action;
		i8 change;
		// whoever said so, skMemoryPersonaSelf when seen firsthand
		MemoryPersona source;
		CalendarTimestamp timestamp;
	};

	static constexpr usize skMemoryTieReasonsMax = 3u;

	struct MemoryTie {
		// either may be skMemoryPersonaSelf
		MemoryPersona from;
		MemorySubject to;
		MemoryTieKind kind;
		i8 strength;
		u8 reasonCount;
		// latest last
		std::array<MemoryTieReason, skMemoryTieReasonsMax> reasons;
		// what it drifts back to when nothing happens, left by first
		//   impressions
		i8 rest = 0;
	};

	// first impressions never go further than this
	static constexpr i32 skMemoryTieRestMax = 35;

	struct MemoryTieTable {
		// returns 0 when neutral
		[[nodiscard]]
		auto strength(
			MemoryPersona const from,
			MemorySubject const to,
			MemoryTieKind const kind
		) const -> i32;

		// returns the tie unless it is neutral
		[[nodiscard]]
		auto find(
			MemoryPersona const from,
			MemorySubject const to,
			MemoryTieKind const kind
		) const -> std::optional<MemoryTie>;

		// every tie the person is part of
		[[nodiscard]]
		auto tiesOf(
			MemoryPersona const persona
		) const -> std::vector<MemoryTie>;

		[[nodiscard]]
		auto ties() const -> srat::slice<MemoryTie const>;

		// strengthens or weakens the tie by as much as the reason says
		// the same reason again adds to the last one
		auto change(
			MemoryPersona const from,
			MemorySubject const to,
			MemoryTieKind const kind,
			MemoryTieReason const & reason
		) -> void;

		// makes a first impression, that its own liking of the person drifts
		//   back to
		auto impress(
			MemoryPersona const person,
			MemoryTieReason const & reason
		) -> void;

		// sets where the tie drifts back to when nothing happens, such as the
		//   attraction chemistry leaves, without changing how strong it is now
		auto restAssign(
			MemoryPersona const from,
			MemorySubject const to,
			MemoryTieKind const kind,
			i32 const rest
		) -> void;

		// drifts everything that fades towards where it rests, once a night, with
		//   irritation wearing off by as much as given
		auto fade(i32 const irritation = 25) -> void;

		// makes one person the other, keeping the stronger of any ties both
		//   are part of
		auto replace(
			MemoryPersona const from,
			MemoryPersona const into
		) -> void;

		// drops every tie the person is part of
		auto forget(MemoryPersona const persona) -> void;

		// moves the time of any reason after the cap back to it
		auto timestampsCap(CalendarTimestamp const cap) -> void;

	private:
		// ordered by from, to and kind
		std::vector<MemoryTie> implTies;
	};
}

// -----------------------------------------------------------------------------
// -- memory action effect
// -----------------------------------------------------------------------------
// what an action does to the ties of everyone involved, or watching

namespace csim
{
	enum struct MemoryEffectRole : u8 {
		Actor0,
		Actor1,
		Actor2,
		// anyone who knows of it without being part of it
		Observer,
	};

	struct MemoryActionEffect {
		MemoryEffectRole from;
		MemoryEffectRole to;
		MemoryTieKind kind;
		i8 change;
	};

	[[nodiscard]]
	auto memory_action_effects(
		MemoryAction const action
	) -> srat::slice<MemoryActionEffect const>;

	struct MemoryClaimApplyInfo {
		MemoryTieTable & ties;
		MemoryClaim const & claim;
		// MemoryPerceived bits of the actors that are news, only ties with one
		//   of them change
		u8 news;
		// whoever said so, skMemoryPersonaSelf when seen firsthand
		MemoryPersona source;
		// how much of it is believed, out of 100
		u32 confidence;
		CalendarTimestamp timestamp;
	};

	// changes ties by what the claim's action does to them
	auto memory_claim_apply(MemoryClaimApplyInfo const & applyInfo) -> void;

	// hearsay never moves one's own feelings further than this
	static constexpr i32 skMemoryTieHearsayMax = 30;

	// returns the part of the change that keeps the strength within the limit,
	//   never pulling it back when it already is beyond
	[[nodiscard]]
	auto memory_tie_change_limit(
		i32 const strength,
		i32 const change,
		i32 const limit
	) -> i32;
}
