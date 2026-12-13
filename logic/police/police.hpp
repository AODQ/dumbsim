#pragma once

#include <api/calendar.hpp>
#include <api/character-name.hpp>
#include <api/character-traits.hpp>
#include <api/memory-action.hpp>
#include <api/police.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- police
// -----------------------------------------------------------------------------
// what the police know and decide: case files built only from what they were
//   told and saw, officers working them in pairs, and the case sent to the
//   judge. Everything comes through the police interface in api/police.hpp,
//   so a case can go cold, or land on the wrong person

// -----------------------------------------------------------------------------
// -- police person
// -----------------------------------------------------------------------------
// someone as the police know them, from a name, a description or an id

namespace csim::logic
{
	static constexpr u32 skPoliceNone = UINT32_MAX;

	struct PolicePerson {
		std::optional<CharacterName> name;
		// what anyone made out of their looks, and how sure the police are of
		//   them, out of 100, all of it when an officer saw them up close
		CharacterTraits looks;
		u8 looksConfidence { 0u };
		// who they are for certain, once their id was seen
		std::optional<api::IdNumber> id {};
		// where they live and work, once known
		std::optional<api::Place> home {};
		std::optional<api::Place> workplace {};
		std::optional<api::Area> workArea {};
		// seen to be the same as another person, whose index it is
		u32 sameAs { skPoliceNone };
		CalendarTimestamp noted {};
		// an officer of the station
		bool officer { false };
		// stands for a case's suspected persona, rather than anyone real
		bool persona { false };
	};

	// every person the police know of, in the order they were noted
	[[nodiscard]]
	auto police_people() -> srat::slice<PolicePerson const>;

	[[nodiscard]]
	auto police_person_mut(u32 const person) -> PolicePerson &;

	// returns the index of the person, after following who they turned out
	//   to be
	[[nodiscard]]
	auto police_person_resolve(u32 const person) -> u32;

	// returns a name for the person, as the police know them
	[[nodiscard]]
	auto police_person_text(u32 const person) -> std::string;

	// returns the person with the id, noting them from the record when new
	auto police_person_of_record(
		api::Record const & record,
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
// -- police statement
// -----------------------------------------------------------------------------
// one thing the police were told, or saw

namespace csim::logic
{
	enum struct PoliceStatementKind : u8 {
		// over the tip line, as it happened
		ReportLive,
		// over the tip line, afterwards
		Report,
		// a victim naming who it thinks did it
		Accusation,
		// someone seen in the place, or by it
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
		// someone saying what the subject looks like, and who they are close
		//   to
		Described,
		Relations,
		Count,
	};

	struct PoliceStatement {
		PoliceStatementKind kind;
		// who said it, or skPoliceNone for anyone anonymous or an officer
		u32 source;
		// who it is about, if anyone
		u32 subject;
		// where it says it happened, or where the subject was
		std::optional<api::Place> place;
		// the time it is about, and when it was taken
		CalendarTimestamp at;
		CalendarTimestamp taken;
		// how much it is believed, out of 100
		u8 credibility;
		// the officer who took it, if any
		std::optional<api::IdNumber> officer {};
		// for sightings: the looks made out, a fact, and how sure the witness
		//   was of them, apart from how sure it was of who it was, the subject
		CharacterTraits looks {};
		u8 looksConfidence { 0u };
		u8 suspectedConfidence { 0u };
		bool faceSeen { false };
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

namespace csim::logic
{
	enum struct PoliceNodeKind : u8 {
		Person,
		Statement,
		Place,
	};

	struct PoliceNode {
		PoliceNodeKind kind;
		// a person index, a statement index within the case, or a place id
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
	auto police_link_reason_name(PoliceLinkReason const reason) -> char const *;
}

// -----------------------------------------------------------------------------
// -- police lead
// -----------------------------------------------------------------------------
// something left to look into, out in the field or at a desk

namespace csim::logic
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
		// who lives or works at the scene
		Residents,
		// who has the name, and where they live
		Records,
		// who among those already known fits the description
		Looks,
		// whether what the person says fits what others say
		Alibi,
		// whether the person turns up in other cases
		OtherCases,
		// -- in the field, again
		// asking the person's family what they look like, and who their
		//   friends are
		Family,
		// asking at the person's work where they were, and what they look like
		Colleagues,
		// asking around where the person says it was whether anyone saw it
		//   there
		AlibiPlace,
		// knocking next door to the scene, asking whoever answers what they
		//   saw
		Neighbours,
		Count,
	};

	struct PoliceLead {
		PoliceLeadKind kind;
		u32 person { skPoliceNone };
		// for asking about someone, who it is about
		u32 subject { skPoliceNone };
		std::optional<api::Place> place {};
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

namespace csim::logic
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
	auto police_case_status_name(PoliceCaseStatus const status) -> char const *;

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
		std::optional<api::IdNumber> officer;
		std::string text;
	};

	// who the suspect is, as far as every sighting goes: for each trait, how
	//   much was said for each of its values
	struct PolicePersona {
		srat::array<srat::array<f32, 8>, skCharacterTraitCount> votes {};
		// sightings it was built from
		u32 sightings { 0u };

		// returns the trait's most likely value, and how strongly it stands
		//   out from the others, zero for nothing known
		[[nodiscard]]
		auto value(CharacterTrait const trait) const -> u32;

		[[nodiscard]]
		auto strength(CharacterTrait const trait) const -> f32;

		// the traits that stand out, as looks
		[[nodiscard]]
		auto looks() const -> CharacterTraits;
	};

	// someone the case could be about, and how well they fit it
	struct PoliceCandidate {
		u32 person;
		// out of 100, all of it together
		u8 match { 0u };
		// how well their known looks fit the persona, and how much of the
		//   persona their known looks cover, out of 100
		u8 fit { 0u };
		u8 coverage { 0u };
		// everyone known who fits the persona as well
		u32 fitting { 0u };
		// how many in the whole town would likely fit it too, going by how
		//   common each trait is among everyone known
		u32 alike { 0u };
		// how sure the witnesses who named them were, together, out of 100
		u8 named { 0u };
		// what others say of where they were: against it, for it
		u32 contradicted { 0u };
		u32 corroborated { 0u };
		bool arrested { false };
		// leads spent on them
		u32 effort { 0u };
		// clearly not the one, so no more leads are spent on them
		bool ruledOut { false };
		// why, in a sentence
		std::string reason {};
	};

	struct PoliceCase {
		u32 id;
		PoliceCaseStatus status;
		MemoryAction action;
		api::Place place;
		// someone's home, where anyone else inside is worth something
		bool home;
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
		// looked into already, or being looked into, so not again
		std::vector<PoliceLead> leadsDone {};
		// strongest first
		std::vector<PoliceSuspect> suspects {};
		// who did it, as far as the sightings go, and everyone it could be
		PolicePersona persona {};
		std::vector<PoliceCandidate> candidates {};
		// the person on the board that stands for the persona
		u32 personaPerson { skPoliceNone };
		// leads spent on each person, by person
		std::vector<std::pair<u32, u32>> effort {};
		// who the case is made against, once sent to the judge
		u32 accused { skPoliceNone };
		// index of the pair working it, or skPoliceNone
		u32 pair { skPoliceNone };
		std::vector<PoliceCaseNote> notes {};
	};

	// every case, in the order they were opened
	[[nodiscard]]
	auto police_cases() -> srat::slice<PoliceCase const>;

	[[nodiscard]]
	auto police_case_mut(u32 const id) -> PoliceCase &;

	// takes in a call off the tip line, adding to a case it fits or opening a
	//   new one, returns the case
	auto police_report_take(
		api::Station & station,
		api::TipReport const & report
	) -> u32;

	// builds the case's persona from its sightings, weighs everyone it could
	//   be against it, rules out who clearly isn't, and lists the rest as
	//   suspects, most likely first
	auto police_case_suspects_update(PoliceCase & policeCase) -> void;

	// returns the person standing for the case's persona, noted if new
	auto police_case_persona_person(PoliceCase & policeCase) -> u32;

	// returns the candidate, if the person is one
	[[nodiscard]]
	auto police_case_candidate(
		PoliceCase const & policeCase,
		u32 const person
	) -> PoliceCandidate const *;

	// returns how well looks fit the persona, out of 100, how much of the
	//   persona they cover, out of 100, and whether they clearly clash
	struct PolicePersonaFit {
		u8 fit;
		u8 coverage;
		bool clashes;
	};

	[[nodiscard]]
	auto police_persona_fit(
		PolicePersona const & persona,
		CharacterTraits const & looks
	) -> PolicePersonaFit;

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
		PoliceCase & policeCase,
		PoliceLink const & link
	) -> void;

	// adds the lead unless there is one like it already, or was
	auto police_case_lead_add(
		PoliceCase & policeCase,
		PoliceLead const & lead
	) -> void;

	auto police_case_note(
		PoliceCase & policeCase,
		CalendarTimestamp const at,
		std::optional<api::IdNumber> const officer,
		std::string text
	) -> void;

	// returns someone the case already has who fits the description and
	//   isn't known by name, learning more of their looks, or notes someone
	//   new
	auto police_person_described_in(
		PoliceCase const & policeCase,
		CharacterTraits const & looks,
		CalendarTimestamp const now
	) -> u32;
}

// -----------------------------------------------------------------------------
// -- police officers
// -----------------------------------------------------------------------------

namespace csim::logic
{
	enum struct PoliceOfficerStage : u8 {
		// off shift
		Off,
		// at the station, with nothing to do
		Station,
		// on the way somewhere for a lead
		Going,
		// working a lead where it is, until busyUntil
		Working,
		// on the way back to the station
		Returning,
	};

	struct PoliceOfficer {
		api::IdNumber id;
		u32 pair;
		// works at a desk, rather than out in the field
		bool desk;
		PoliceOfficerStage stage { PoliceOfficerStage::Off };
		// what it is working, and where it has to be for it, the station when
		//   there is no place
		std::optional<PoliceLead> lead {};
		std::optional<api::Place> headed {};
		// an area of it to be in, such as someone's floor at work
		std::optional<api::Area> headedArea {};
		// when the stage began, and when what it is doing is done
		CalendarTimestamp since {};
		CalendarTimestamp busyUntil {};
		// who it already talked to on its case, and which case that is
		std::vector<api::IdNumber> talkedTo {};
		// the looks of anyone done with: who wouldn't show their id, was
		//   talked to already, or couldn't be caught up with
		std::vector<CharacterTraits> turnedAway {};
		u32 talkedCase { skPoliceNone };
		// who it is walking up to, by the look of them, and for how many turns
		CharacterTraits approaching {};
		u32 approachTurns { 0u };
		// turns in a row with nobody left around to talk to
		u32 idleTurns { 0u };
	};

	// every officer, as the station knows them
	[[nodiscard]]
	auto police_officers() -> srat::slice<PoliceOfficer const>;

	// the case each pair works, by pair index, or skPoliceNone
	[[nodiscard]]
	auto police_pair_cases() -> srat::slice<u32 const>;
}

// -----------------------------------------------------------------------------
// -- police work
// -----------------------------------------------------------------------------

namespace csim::logic
{
	// takes calls in, hands cases out, moves officers through them and sends
	//   cases to the judge or lets them go cold, once a tick
	auto police_update(
		api::Station & station,
		srat::slice<api::Officer * const> const officers
	) -> void;

	enum struct PoliceVerdict : u8 {
		Guilty,
		Innocent,
	};

	// how long anyone found guilty is held
	static constexpr CalendarDuration skPoliceSentence = calendar_days(6u);

	// decides a case sent for review about the person the judge picked, the
	//   one the police made it against unless told otherwise, holding the
	//   guilty for their sentence
	// returns who it was decided about, if it was decided
	auto police_case_judge(
		api::Station & station,
		u32 const id,
		PoliceVerdict const verdict,
		std::optional<u32> const chosen = std::nullopt
	) -> std::optional<api::IdNumber>;

	// how the police are doing, as far as they can tell
	struct PoliceTally {
		u32 reports;
		u32 cases;
		u32 convicted;
		u32 acquitted;
		u32 cold;
		u32 arrests;
	};

	[[nodiscard]]
	auto police_tally() -> PoliceTally const &;

	// forgets every case, person and officer
	auto police_clear() -> void;
}
