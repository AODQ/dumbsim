#pragma once

#include <sim/calendar.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-name.hpp>
#include <sim/character-traits.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <array>
#include <optional>

// -----------------------------------------------------------------------------
// -- memory report
// -----------------------------------------------------------------------------
// a claim put into words, for someone who knows different people

namespace csim
{
	enum struct MemoryReportActorKind : u8 {
		// nobody the teller can describe
		Unknown,
		// the one telling it
		Teller,
		Named,
		// only described by their looks
		Looks,
	};

	struct MemoryReportActor {
		MemoryReportActorKind kind;
		// only when named
		CharacterName name;
		// only when described by their looks
		CharacterTraits looks;

		auto operator<=>(MemoryReportActor const &) const = default;
	};

	struct MemoryReport {
		MemoryAction action;
		u8 actorCount;
		// in role order
		std::array<MemoryReportActor, skMemoryEventActorsMax> actors;
		std::optional<WorldSite> site;
		CalendarTimestamp timestamp;
		// how sure the teller is
		u8 confidence;
		// what it is really about, only for debugging
		MemoryEvent event;

		auto operator<=>(MemoryReport const &) const = default;
	};

	struct MemoryReportCreateInfo {
		MemoryClaim const & claim;
		MemoryPersonaTable const & personas;
		u8 confidence;
		MemoryEvent event;
	};

	// returns the claim as its believer would tell it
	[[nodiscard]]
	auto memory_report_create(
		MemoryReportCreateInfo const & createInfo
	) -> MemoryReport;

	struct MemoryReportUnderstandInfo {
		MemoryReport const & report;
		// the listener's, gaining anyone named that it doesn't know yet
		MemoryPersonaTable & personas;
		// who the listener takes the teller to be
		MemoryPersona teller;
		// the listener's own name
		std::optional<CharacterName> name;
		CalendarTimestamp timestamp;
	};

	// returns what a listener makes of the report, taking anyone described for
	//   the one person it knows who fits
	[[nodiscard]]
	auto memory_report_understand(
		MemoryReportUnderstandInfo const & understandInfo
	) -> MemoryClaim;
}

// -----------------------------------------------------------------------------
// -- memory claim agreement
// -----------------------------------------------------------------------------

namespace csim
{
	// returns true if both could be about the same thing, as far as their
	//   believer can tell
	[[nodiscard]]
	auto memory_claim_fits(MemoryClaim const & a, MemoryClaim const & b) -> bool;

	// adds what the other claim knows and this one doesn't
	auto memory_claim_complete(
		MemoryClaim & claim,
		MemoryClaim const & other
	) -> void;
}
