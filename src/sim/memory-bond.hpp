#pragma once

#include <sim/bond.hpp>
#include <sim/calendar.hpp>
#include <sim/memory-persona.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- memory bond
// -----------------------------------------------------------------------------
// what someone believes two people are to each other, where either may be
//   itself, which may be wrong or long out of date
//
// an affair is secret only because the people it would matter to believe
//   nothing of it

namespace csim
{
	struct MemoryBondBelief {
		// in order for ordered kinds, otherwise the lower persona first
		MemoryPersona a;
		MemoryPersona b;
		BondKind kind;
		// only for romance
		RomanceStage stage { RomanceStage::Flirting };
		// whoever said so, skMemoryPersonaSelf when known firsthand
		MemoryPersona source;
		// how sure it is, out of 100
		u8 confidence;
		CalendarTimestamp timestamp;
	};

	struct MemoryBondTable {
		// takes the belief on, replacing what it believed of the two for the
		//   kind
		auto believe(MemoryBondBelief const & belief) -> void;

		// stops believing the two are that to each other at all
		auto disbelieve(
			MemoryPersona const a,
			MemoryPersona const b,
			BondKind const kind
		) -> void;

		[[nodiscard]]
		auto find(
			MemoryPersona const a,
			MemoryPersona const b,
			BondKind const kind
		) const -> std::optional<MemoryBondBelief>;

		// every belief the person is part of
		[[nodiscard]]
		auto beliefsOf(
			MemoryPersona const persona
		) const -> std::vector<MemoryBondBelief>;

		[[nodiscard]]
		auto beliefs() const -> srat::slice<MemoryBondBelief const>;

		// makes one person the other, keeping the surer of any beliefs both
		//   are part of
		auto replace(
			MemoryPersona const from,
			MemoryPersona const into
		) -> void;

		// drops every belief the person is part of
		auto forget(MemoryPersona const persona) -> void;

		// moves the time of any belief after the cap back to it
		auto timestampsCap(CalendarTimestamp const cap) -> void;

	private:
		// ordered by people and kind
		std::vector<MemoryBondBelief> implBeliefs;
	};
}
