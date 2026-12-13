#pragma once

#include <api/police.hpp>
#include <police/police.hpp>

#include <sim/calendar.hpp>
#include <sim/comms.hpp>
#include <sim/communication-content.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- police station
// -----------------------------------------------------------------------------
// the world's side of the police: the building, its tip line and radios, the
//   cell, and the bridge police logic works through. What the police know and
//   decide lives in logic/police

namespace csim
{
	struct PoliceStationCreateInfo {
		Workplace workplace;
		// where officers sit, and work cases from
		ZoneRegion desks;
		// a locked room nobody walks in or out of
		ZoneRegion cell;
		// where anyone let out is put, outside
		ZoneRegion release;
		// open to anyone, read only by the station
		CommsChannel tipLine;
	};

	// there is at most one, for the whole town
	auto police_station_create(
		PoliceStationCreateInfo const & createInfo
	) -> void;

	[[nodiscard]]
	auto police_station() -> PoliceStationCreateInfo const *;

	// forgets the station, everyone held and everything the police knew
	auto police_clear() -> void;

	// two officers on the same shift, sharing a radio
	struct PolicePair {
		entt::entity field;
		entt::entity desk;
		CommsChannel radio;
	};

	auto police_pair_add(PolicePair const & pair) -> u32;

	[[nodiscard]]
	auto police_pairs() -> srat::slice<PolicePair const>;
}

// -----------------------------------------------------------------------------
// -- police identities and places
// -----------------------------------------------------------------------------
// what stands for whom, kept by the world alone

namespace csim
{
	// returns the number on the character's id, the same every time
	auto police_id_of(entt::entity const character) -> api::IdNumber;

	// returns who has the id, only for the world, debugging and tests
	[[nodiscard]]
	auto police_entity_of(api::IdNumber const id) -> entt::entity;

	[[nodiscard]]
	auto police_place_of(WorldSite const site) -> api::Place;

	[[nodiscard]]
	auto police_site_of(api::Place const place) -> WorldSite;
}

// -----------------------------------------------------------------------------
// -- police witnesses
// -----------------------------------------------------------------------------

namespace csim
{
	struct CrimeNotice;

	// returns what an officer, or whoever it talks to, says out loud
	[[nodiscard]]
	auto police_talk_text(CommunicationContent const & content) -> std::string;

	// returns how a witness describes who it saw: the looks it made out, and
	//   who it takes them for, each with how sure it is
	[[nodiscard]]
	auto police_notice_description(
		CrimeNotice const & notice
	) -> api::Description;
}

// -----------------------------------------------------------------------------
// -- police custody
// -----------------------------------------------------------------------------

namespace csim
{
	// someone to put in the cell, or let out
	struct PoliceCustody {
		entt::entity entity;
		u32 caseId;
		// let out at this time, or held until the case is decided
		std::optional<CalendarTimestamp> until;
		CalendarTimestamp since;
		// already in the cell
		bool held { false };
	};

	// everyone held or to be held, in the order they were taken in
	[[nodiscard]]
	auto police_custody() -> srat::slice<PoliceCustody const>;

	[[nodiscard]]
	auto police_custody_mut() -> std::vector<PoliceCustody> &;
}

// -----------------------------------------------------------------------------
// -- police truth
// -----------------------------------------------------------------------------
// what each case is really about, for the panels, stats and tests; police
//   logic never sees it

namespace csim
{
	static constexpr u32 skPoliceNoCrime = UINT32_MAX;

	// returns the crime the case is really about, or skPoliceNoCrime
	[[nodiscard]]
	auto police_case_crime(u32 const caseId) -> u32;

	// how the judging went, against what really happened
	struct PoliceTruthTally {
		u32 convictedRightly;
		u32 acquittedWrongly;
	};

	[[nodiscard]]
	auto police_truth_tally() -> PoliceTruthTally const &;

	// returns what a tip line call or a radio message says, as text
	[[nodiscard]]
	auto police_message_text(
		CommunicationContent const & content
	) -> std::string;
}

// -----------------------------------------------------------------------------
// -- police bridge
// -----------------------------------------------------------------------------
// police logic, handed the world through its interface

namespace csim
{
	struct PoliceBridgeInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// index of the worker running it, from executor_worker_index
		u32 worker;
	};

	// runs police logic for a tick
	auto police_bridge_update(PoliceBridgeInfo const & info) -> void;

	// decides a case for the player, the judge, and keeps the truth tally
	auto police_judge(
		PoliceBridgeInfo const & info,
		u32 const caseId,
		logic::PoliceVerdict const verdict,
		std::optional<u32> const chosen = std::nullopt
	) -> void;
}
