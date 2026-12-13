#pragma once

#include <sim/calendar.hpp>
#include <sim/police.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// one system, serial: people call the tip line, the station takes reports in
//   and hands cases out, officers work them, and the cell is kept

// -----------------------------------------------------------------------------
// -- character reporter
// -----------------------------------------------------------------------------
// people telling the police what happened to them, or what they saw

namespace csim
{
	struct CharacterComponentReporter {
		// crimes it already told the police about, or decided not to
		std::vector<u32> reported {};
		// crimes it already named someone for
		std::vector<u32> accused {};
	};
}

// -----------------------------------------------------------------------------
// -- character officer
// -----------------------------------------------------------------------------

namespace csim
{
	// what an officer is doing right now, for showing
	enum struct OfficerDoing : u8 {
		Nothing,
		Knocking,
		Talking,
		Approaching,
		LookingAround,
	};

	// someone on the force; what it decides to do is police logic's
	struct CharacterComponentOfficer {
		u32 pair;
		// works at a desk, rather than out in the field
		bool desk;
		// where it was last sent, once there
		std::optional<WorldSite> headed {};
		// turning to see all about it until then
		CalendarTimestamp lookingAround {};
		// what it is doing right now, with whom or where, until when
		OfficerDoing doing { OfficerDoing::Nothing };
		entt::entity with { entt::null };
		std::optional<WorldSite> doingAt {};
		CalendarTimestamp doingUntil {};
		// whoever is coming to the door it knocked at, until when it waits
		//   for them, when it last knocked, where, and how many times there
		std::vector<entt::entity> answering {};
		CalendarTimestamp answeringUntil {};
		CalendarTimestamp knockedAt {};
		std::optional<WorldSite> knockedSite {};
		u32 knocks { 0u };
	};

	// returns what the officer is doing right now, such as "knocking at 12
	//   elm street", if anything in particular
	[[nodiscard]]
	auto character_officer_doing_text(
		entt::registry const & registry,
		entt::entity const officer,
		CalendarTimestamp const now
	) -> std::optional<std::string>;

	// returns true if the officer's shift is on now
	[[nodiscard]]
	auto character_officer_on_shift(
		entt::registry const & registry,
		entt::entity const officer,
		CalendarTimestamp const now
	) -> bool;
}

// -----------------------------------------------------------------------------
// -- character jailed
// -----------------------------------------------------------------------------

namespace csim
{
	// in the cell, asleep until let out
	struct CharacterComponentJailed {
		u32 caseId;
	};
}

// -----------------------------------------------------------------------------
// -- character police
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharactersPoliceInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// index of the worker running it, from executor_worker_index
		u32 worker;
	};

	// has victims and witnesses call the tip line
	auto characters_police_report(CharactersPoliceInfo const & info) -> void;

	// puts anyone held into the cell, and lets them out once their time is up
	auto characters_police_custody(CharactersPoliceInfo const & info) -> void;

	auto characters_police_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
