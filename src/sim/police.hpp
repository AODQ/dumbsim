#pragma once

#include <sim/calendar.hpp>
#include <sim/character-name.hpp>
#include <sim/character-traits.hpp>
#include <sim/comms.hpp>
#include <sim/communication-content.hpp>
#include <sim/memory-event.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- police station
// -----------------------------------------------------------------------------
// where officers work from, take reports in on a tip line, and hold people
//
// the police only know what they were told and saw for themselves, so a case
//   can go cold, or land on the wrong person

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

	// how many of the tip line's messages the station has read
	[[nodiscard]]
	auto police_tip_read_mut() -> u32 &;

	// forgets the station, every case and everyone held
	auto police_clear() -> void;
}

// -----------------------------------------------------------------------------
// -- police person
// -----------------------------------------------------------------------------
// someone as the police know them, from a name, a description or an id

namespace csim
{
	static constexpr u32 skPoliceNone = UINT32_MAX;

	struct PolicePerson {
		std::optional<CharacterName> name;
		// what anyone made out of their looks
		CharacterTraits looks;
		// who they are for certain, once their id was seen, else entt::null
		entt::entity entity { entt::null };
		// where they live, once looked up
		std::optional<WorldSite> home;
		// seen to be the same as another person, whose index it is
		u32 sameAs { skPoliceNone };
		CalendarTimestamp noted;
		// an officer of the station
		bool officer { false };
	};

	// every person the police know of, in the order they were noted
	[[nodiscard]]
	auto police_people() -> srat::slice<PolicePerson const>;

	// returns the index of the person, after following who they turned out
	//   to be
	[[nodiscard]]
	auto police_person_resolve(u32 const person) -> u32;

	// returns a name for the person, as the police know them
	[[nodiscard]]
	auto police_person_text(u32 const person) -> std::string;
}

// -----------------------------------------------------------------------------
// -- police statement
// -----------------------------------------------------------------------------
// one thing the police were told, or saw

namespace csim
{
	enum struct PoliceStatementKind : u8 {
		// over the tip line, as it happened
		ReportLive,
		// over the tip line, afterwards
		Report,
		// a victim naming who it thinks did it
		Accusation,
		// someone seen in the house, or by it
		SeenInside,
		SeenNear,
		// asked, and had nothing to say
		NothingSeen,
		Refused,
		// where the person says it was at the time
		Alibi,
		// someone else saying where the person was at the time
		Whereabouts,
		// an officer saw their id
		IdChecked,
		IdRefused,
		// an officer saw them running from the scene, and held them
		Arrested,
		// looked up in records
		Records,
		// desk work, linking what is known
		Analysis,
		Count,
	};

	struct PoliceStatement {
		PoliceStatementKind kind;
		// who said it, or skPoliceNone for anyone anonymous or an officer
		u32 source;
		// who it is about, if anyone
		u32 subject;
		// where it says it happened, or where the subject was
		std::optional<WorldSite> site;
		// the time it is about, and when it was taken
		CalendarTimestamp at;
		CalendarTimestamp taken;
		// how much it is believed, out of 100
		u8 credibility;
		// the officer who took it, if any
		entt::entity officer { entt::null };
	};

	[[nodiscard]]
	auto police_statement_kind_name(
		PoliceStatementKind const kind
	) -> char const *;
}

// -----------------------------------------------------------------------------
// -- police board
// -----------------------------------------------------------------------------
// the evidence board, people, statements and places with links between them

namespace csim
{
	enum struct PoliceNodeKind : u8 {
		Person,
		Statement,
		Place,
	};

	struct PoliceNode {
		PoliceNodeKind kind;
		// a person index, a statement index within the case, or a site id
		u64 index;

		auto operator<=>(PoliceNode const &) const = default;
	};

	enum struct PoliceLinkReason : u8 {
		// who it came from
		Said,
		// who it is about
		About,
		// where it happened
		At,
		LivesAt,
		WorksAt,
		// the same name, or the description fits only them
		NameMatches,
		LooksMatch,
		// fits them among a few others
		LooksLike,
		// two people say they were in different places at the time
		Contradicts,
		Corroborates,
		// the person is suspected in another case too
		OtherCase,
		Count,
	};

	struct PoliceLink {
		PoliceLinkReason reason;
		PoliceNode from;
		PoliceNode to;
		// how much it counts against the person it leads to, may be negative
		i32 weight;
	};

	[[nodiscard]]
	auto police_link_reason_name(
		PoliceLinkReason const reason
	) -> char const *;
}

// -----------------------------------------------------------------------------
// -- police lead
// -----------------------------------------------------------------------------
// something left to look into, out in the field or at a desk

namespace csim
{
	enum struct PoliceLeadKind : u8 {
		// -- in the field
		// talking to anyone around the scene
		Canvass,
		// going to the person's home, asking what it saw, or where it was
		Visit,
		// asking someone where the subject was at the time
		AskAbout,
		// -- at a desk
		// who lives at the scene
		Residents,
		// who has the name, and where they live
		Records,
		// who among those already known fits the description
		Looks,
		// whether what the person says fits what others say
		Alibi,
		// whether the person turns up in other cases
		OtherCases,
		Count,
	};

	struct PoliceLead {
		PoliceLeadKind kind;
		u32 person { skPoliceNone };
		// for asking about someone, who it is about
		u32 subject { skPoliceNone };
		std::optional<WorldSite> site {};
		CalendarTimestamp added {};
		u32 tries { 0u };
	};

	// returns true if the lead is worked at a desk, rather than out
	[[nodiscard]]
	auto police_lead_desk(PoliceLeadKind const kind) -> bool;

	[[nodiscard]]
	auto police_lead_kind_name(PoliceLeadKind const kind) -> char const *;
}

// -----------------------------------------------------------------------------
// -- police case
// -----------------------------------------------------------------------------

namespace csim
{
	enum struct PoliceCaseStatus : u8 {
		// waiting for officers
		Queued,
		Active,
		// sent to the judge
		Review,
		Guilty,
		Innocent,
		Cold,
	};

	[[nodiscard]]
	auto police_case_status_name(
		PoliceCaseStatus const status
	) -> char const *;

	// returns true if nothing more is done about it
	[[nodiscard]]
	auto police_case_retired(PoliceCaseStatus const status) -> bool;

	struct PoliceSuspect {
		u32 person;
		i32 score;
	};

	// one line said over the radio, or noted on the case
	struct PoliceCaseNote {
		CalendarTimestamp at;
		entt::entity officer;
		std::string text;
	};

	struct PoliceCase {
		u32 id;
		PoliceCaseStatus status;
		MemoryAction action;
		WorldSite site;
		// when it happened, as first reported
		CalendarTimestamp happened;
		CalendarTimestamp reported;
		// when anything was last learned, and when it was retired
		CalendarTimestamp progressed;
		CalendarTimestamp retired {};
		// reported while it was happening
		bool live;
		std::vector<PoliceStatement> statements {};
		std::vector<PoliceLink> links {};
		std::vector<PoliceLead> leads {};
		// looked into already, so not again
		std::vector<PoliceLead> leadsDone {};
		// strongest first
		std::vector<PoliceSuspect> suspects {};
		// who the case is made against, once sent to the judge
		u32 accused { skPoliceNone };
		// index of the pair working it, or skPoliceNone
		u32 pair { skPoliceNone };
		std::vector<PoliceCaseNote> notes {};
		// the crime it is really about, only for debugging, or skPoliceNone
		u32 debugCrime { skPoliceNone };
	};

	// every case, in the order they were opened
	[[nodiscard]]
	auto police_cases() -> srat::slice<PoliceCase const>;

	[[nodiscard]]
	auto police_case_mut(u32 const id) -> PoliceCase &;

	struct PoliceReportInfo {
		// who called it in, entt::null for anyone anonymous
		entt::entity caller;
		CharacterName callerName;
		// where the caller lives, from the phone company
		std::optional<WorldSite> callerHome;
		CommunicationContent content;
		CalendarTimestamp now;
	};

	// takes in a report off the tip line, adding to a case it fits or opening
	//   a new one
	// returns the case
	auto police_report_take(PoliceReportInfo const & reportInfo) -> u32;

	// recounts who the case points to
	auto police_case_suspects_update(PoliceCase & policeCase) -> void;

	// returns the case's links to the node, either way
	[[nodiscard]]
	auto police_case_links_of(
		PoliceCase const & policeCase,
		PoliceNode const node
	) -> std::vector<PoliceLink>;

	// adds a statement and links it to who said it, who it is about and
	//   where, returns its index
	auto police_case_statement_add(
		PoliceCase & policeCase,
		PoliceStatement const & statement,
		PoliceLinkReason const about,
		i32 const weight
	) -> u32;

	// adds the link unless there is one like it already
	auto police_case_link_add(
		PoliceCase & policeCase, PoliceLink const & link
	) -> void;

	// returns what a tip line report or a radio message says, as text
	[[nodiscard]]
	auto police_message_text(
		CommunicationContent const & content
	) -> std::string;

	// adds the lead unless there is one like it already
	auto police_case_lead_add(
		PoliceCase & policeCase, PoliceLead const & lead
	) -> void;

	auto police_case_note(
		PoliceCase & policeCase,
		CalendarTimestamp const at,
		entt::entity const officer,
		std::string text
	) -> void;
}

// -----------------------------------------------------------------------------
// -- police people records
// -----------------------------------------------------------------------------

namespace csim
{
	// returns the person known by the entity, noting them with their name
	//   when new
	auto police_person_of_entity(
		entt::entity const entity,
		CharacterName const name,
		CalendarTimestamp const now
	) -> u32;

	// returns the person known by the name, noting someone new if nobody is
	auto police_person_of_name(
		CharacterName const name,
		CalendarTimestamp const now
	) -> u32;

	// notes someone only described
	auto police_person_described(
		CharacterTraits const & looks,
		CalendarTimestamp const now
	) -> u32;

	// returns someone the case already has who fits the description and
	//   isn't known by name, learning more of their looks, or notes someone
	//   new
	auto police_person_described_in(
		PoliceCase const & policeCase,
		CharacterTraits const & looks,
		CalendarTimestamp const now
	) -> u32;

	[[nodiscard]]
	auto police_person_mut(u32 const person) -> PolicePerson &;

	// makes the one the other, once they are found to be the same
	auto police_person_merge(u32 const into, u32 const from) -> void;

	// returns everyone already identified who fits the description, other than
	//   the person itself
	[[nodiscard]]
	auto police_people_fitting(
		CharacterTraits const & looks,
		u32 const except
	) -> std::vector<u32>;
}

// -----------------------------------------------------------------------------
// -- police pair
// -----------------------------------------------------------------------------
// two officers on the same shift, working one case at a time, one out in the
//   field and the other at a desk, talking over their own radio channel

namespace csim
{
	struct PolicePair {
		entt::entity field;
		entt::entity desk;
		CommsChannel radio;
		// the case it works, or skPoliceNone
		u32 caseId { skPoliceNone };
	};

	auto police_pair_add(PolicePair const & pair) -> u32;

	[[nodiscard]]
	auto police_pairs() -> srat::slice<PolicePair const>;

	[[nodiscard]]
	auto police_pair_mut(u32 const pair) -> PolicePair &;
}

// -----------------------------------------------------------------------------
// -- police verdict
// -----------------------------------------------------------------------------
// the player as judge

namespace csim
{
	// how long anyone found guilty is held
	static constexpr CalendarDuration skPoliceSentence = calendar_days(6u);

	enum struct PoliceVerdict : u8 {
		Guilty,
		Innocent,
	};

	// decides a case sent for review, the guilty are jailed by the police
	//   system on its next tick
	auto police_case_judge(
		u32 const id,
		PoliceVerdict const verdict,
		CalendarTimestamp const now
	) -> void;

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

	// how the judging went, against what really happened
	struct PoliceTally {
		u32 reports;
		u32 cases;
		u32 convicted;
		// of those, how many really did it
		u32 convictedRightly;
		u32 acquitted;
		u32 acquittedWrongly;
		u32 cold;
		u32 arrests;
	};

	[[nodiscard]]
	auto police_tally() -> PoliceTally const &;

	[[nodiscard]]
	auto police_tally_mut() -> PoliceTally &;
}
