#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>

#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- memory case
// -----------------------------------------------------------------------------
// what an organization such as the police knows about a crime, built only
//   from testimony, so a case can go cold or land on the wrong suspect

namespace csim
{
	// handle into the owning organization's case files
	struct MemoryCase {
		u32 index;
		u32 generation;

		auto operator<=>(MemoryCase const &) const = default;
	};

	enum struct MemoryCaseStatus : u8 {
		// gathering testimony
		Open,
		// a suspect is confident enough to act on
		Suspect,
		// someone was arrested, not necessarily the right person
		Closed,
		// no new testimony for a long time
		Cold,
	};

	// one statement taken from a witness
	struct MemoryTestimony {
		// in the organization's personas
		MemoryClaim claim;
		MemoryPersona witness;
		// how believable the witness seems, not how true the claim is
		u8 credibility;
		CalendarTimestamp takenAt;
	};

	struct MemoryCaseSuspect {
		MemoryPersona persona;
		u8 confidence;
	};

	struct MemoryCaseData {
		MemoryCaseStatus status;
		// the crime as reported, refined as testimony agrees
		MemoryClaim crime;
		CalendarTimestamp openedAt;
		CalendarTimestamp lastActivity;
		std::vector<MemoryTestimony> testimony;
		// strongest first
		std::vector<MemoryCaseSuspect> suspects;
		// people worth interviewing who haven't been yet
		std::vector<MemoryPersona> leads;
	};
}

// -----------------------------------------------------------------------------
// -- organization case files
// -----------------------------------------------------------------------------

namespace csim
{
	struct OrganizationComponentCaseFiles {
		// opens a case from a report in this organization's personas
		auto caseOpen(
			MemoryClaim const & report,
			MemoryPersona const reporter,
			CalendarTimestamp const now
		) -> MemoryCase;

		// adds testimony, updating suspects and leads
		auto caseTestify(
			MemoryCase const handle,
			MemoryTestimony const & testimony
		) -> void;

		auto caseClose(
			MemoryCase const handle,
			CalendarTimestamp const now
		) -> void;

		[[nodiscard]]
		auto caseData(MemoryCase const handle) const -> MemoryCaseData const &;

		// open cases, most recently active first
		[[nodiscard]]
		auto casesOpen() const -> std::vector<MemoryCase>;

		// shared across cases, so a suspect in one is recognised in another
		[[nodiscard]]
		auto personas() const -> MemoryPersonaTable const &;

		[[nodiscard]]
		auto personasMut() -> MemoryPersonaTable &;

		// marks open cases without recent activity as cold
		auto consolidate(CalendarTimestamp const now) -> void;

	private:
		MemoryPersonaTable implPersonas;
		std::vector<MemoryCaseData> implCases;
		std::vector<u32> implGenerations;
	};
}
