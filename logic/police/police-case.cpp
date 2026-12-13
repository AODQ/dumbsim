#include <police/police.hpp>
#include <police/police-impl.hpp>

#include <algorithm>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how far apart two accounts of the same crime may be, and how long after it a
//   victim may still name someone
static constexpr csim::CalendarDuration skImplPoliceSameCrime = (
	csim::calendar_hours(12u)
);
static constexpr csim::CalendarDuration skImplPoliceAccusationWindow = (
	csim::calendar_days(7u)
);

// how much each kind of report counts against whoever it describes, at full
//   credibility
static constexpr i32 skImplPoliceLiveWeight = 40;
static constexpr i32 skImplPoliceReportWeight = 30;
static constexpr i32 skImplPoliceAccusationWeight = 15;

// credibility of anyone who won't give a name, and of a victim's hunch
static constexpr u8 skImplPoliceAnonymousCredibility = 40u;
static constexpr u8 skImplPoliceAccusationCredibility = 60u;

// traits it takes for a description to mean anything
static constexpr u32 skImplPoliceLooksLeast = 3u;

auto csim::logic::impl_police() -> ImplPoliceState &
{
	static ImplPoliceState sState {};
	return sState;
}

auto csim::logic::police_clear() -> void
{
	impl_police() = ImplPoliceState {};
}

// -----------------------------------------------------------------------------
// -- police person
// -----------------------------------------------------------------------------

auto csim::logic::police_people() -> srat::slice<PolicePerson const>
{
	std::vector<PolicePerson> const & people = impl_police().people;
	return { people.data(), people.size() };
}

auto csim::logic::police_person_resolve(u32 person) -> u32
{
	std::vector<PolicePerson> const & people = impl_police().people;
	while (person < people.size() && people[person].sameAs != skPoliceNone) {
		person = people[person].sameAs;
	}
	return person;
}

auto csim::logic::police_person_text(u32 const index) -> std::string
{
	std::vector<PolicePerson> const & people = impl_police().people;
	if (index >= people.size()) { return "nobody"; }
	PolicePerson const & person = people[police_person_resolve(index)];
	if (person.persona) { return "suspected persona"; }
	if (person.name) { return character_name_text(*person.name); }
	return std::format("unknown #{}", index);
}

auto csim::logic::police_person_mut(u32 const person) -> PolicePerson &
{
	std::vector<PolicePerson> & people = impl_police().people;
	SRAT_ASSERT(person < people.size());
	return people[person];
}

auto csim::logic::police_person_of_record(
	api::Record const & record,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;

	// -- someone already identified
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson & person = people[index];
		if (person.sameAs != skPoliceNone || person.id != record.id) {
			continue;
		}
		if (!person.home) { person.home = record.home; }
		return index;
	}

	// -- someone only known by the name, who turns out to be them
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson & person = people[index];
		bool const named = (
			person.sameAs == skPoliceNone
			&& !person.id
			&& person.name
			&& *person.name == record.name
		);
		if (!named) { continue; }
		person.id = record.id;
		if (!person.home) { person.home = record.home; }
		return index;
	}

	// -- someone new
	people.emplace_back(
		PolicePerson {
			.name = record.name,
			.looks = {},
			.id = record.id,
			.home = record.home,
			.noted = now,
		}
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::logic::police_person_of_name(
	CharacterName const name,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson const & person = people[index];
		bool const named = (
			person.sameAs == skPoliceNone && person.name && *person.name == name
		);
		if (named) { return index; }
	}
	people.emplace_back(
		PolicePerson { .name = name, .looks = {}, .noted = now }
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::logic::police_person_described(
	CharacterTraits const & looks,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;
	people.emplace_back(
		PolicePerson { .name = std::nullopt, .looks = looks, .noted = now }
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::logic::police_person_described_in(
	PoliceCase const & policeCase,
	CharacterTraits const & looks,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;
	for (PoliceLink const & link : policeCase.links) {
		if (link.to.kind != PoliceNodeKind::Person) { continue; }
		u32 const index = police_person_resolve(static_cast<u32>(link.to.index));
		PolicePerson & person = people[index];
		bool const fits = (
			!person.name
			&& !person.id
			&& person.looks.shared(looks) >= skImplPoliceLooksLeast
			&& person.looks.agrees(looks)
		);
		if (!fits) { continue; }
		person.looks.learn(looks);
		return index;
	}
	return police_person_described(looks, now);
}

auto csim::logic::police_person_merge(u32 into, u32 from) -> void
{
	into = police_person_resolve(into);
	from = police_person_resolve(from);
	if (into == from) { return; }
	PolicePerson & kept = police_person_mut(into);
	PolicePerson & gone = police_person_mut(from);
	kept.looks.learn(gone.looks);
	if (!kept.name) { kept.name = gone.name; }
	if (!kept.id) { kept.id = gone.id; }
	if (!kept.home) { kept.home = gone.home; }
	gone.sameAs = into;
}

auto csim::logic::police_people_fitting(
	CharacterTraits const & looks,
	u32 const except
) -> std::vector<u32>
{
	std::vector<u32> fitting {};
	if (looks.count() < skImplPoliceLooksLeast) { return fitting; }
	std::vector<PolicePerson> const & people = impl_police().people;
	u32 const self = police_person_resolve(except);
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson const & person = people[index];
		bool const fits = (
			index != self
			&& person.sameAs == skPoliceNone
			&& !person.officer
			&& person.id
			&& person.looks.shared(looks) >= skImplPoliceLooksLeast
			&& person.looks.agrees(looks)
		);
		if (fits) { fitting.emplace_back(index); }
	}
	return fitting;
}

// -----------------------------------------------------------------------------
// -- names
// -----------------------------------------------------------------------------

auto csim::logic::police_statement_kind_name(
	PoliceStatementKind const kind
) -> char const *
{
	switch (kind) {
		case PoliceStatementKind::ReportLive: return "reported as it happened";
		case PoliceStatementKind::Report: return "reported";
		case PoliceStatementKind::Accusation: return "accused";
		case PoliceStatementKind::SeenInside: return "saw inside";
		case PoliceStatementKind::SeenNear: return "saw nearby";
		case PoliceStatementKind::NothingSeen: return "saw nothing";
		case PoliceStatementKind::Refused: return "wouldn't say";
		case PoliceStatementKind::Alibi: return "says was at";
		case PoliceStatementKind::Whereabouts: return "says was seen at";
		case PoliceStatementKind::IdChecked: return "id checked";
		case PoliceStatementKind::IdRefused: return "refused id";
		case PoliceStatementKind::Arrested: return "arrested fleeing";
		case PoliceStatementKind::Records: return "records";
		case PoliceStatementKind::Described: return "described";
		case PoliceStatementKind::Relations: return "close to";
		case PoliceStatementKind::Count: break;
	}
	return "?";
}

auto csim::logic::police_link_reason_name(
	PoliceLinkReason const reason
) -> char const *
{
	switch (reason) {
		case PoliceLinkReason::Said: return "said";
		case PoliceLinkReason::About: return "about";
		case PoliceLinkReason::At: return "at";
		case PoliceLinkReason::LivesAt: return "lives at";
		case PoliceLinkReason::WorksAt: return "works at";
		case PoliceLinkReason::NameMatches: return "name matches";
		case PoliceLinkReason::LooksMatch: return "looks match";
		case PoliceLinkReason::LooksLike: return "looks like";
		case PoliceLinkReason::Contradicts: return "contradicts";
		case PoliceLinkReason::Corroborates: return "corroborates";
		case PoliceLinkReason::OtherCase: return "other case";
		case PoliceLinkReason::Count: break;
	}
	return "?";
}

auto csim::logic::police_lead_desk(PoliceLeadKind const kind) -> bool
{
	switch (kind) {
		case PoliceLeadKind::Canvass:
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
		case PoliceLeadKind::Family:
		case PoliceLeadKind::Colleagues:
		case PoliceLeadKind::AlibiPlace:
		case PoliceLeadKind::Neighbours:
			return false;
		case PoliceLeadKind::Residents:
		case PoliceLeadKind::Records:
		case PoliceLeadKind::Looks:
		case PoliceLeadKind::Alibi:
		case PoliceLeadKind::OtherCases:
		case PoliceLeadKind::Count:
			break;
	}
	return true;
}

auto csim::logic::police_lead_kind_name(
	PoliceLeadKind const kind
) -> char const *
{
	switch (kind) {
		case PoliceLeadKind::Canvass: return "canvass the scene";
		case PoliceLeadKind::Visit: return "visit";
		case PoliceLeadKind::AskAbout: return "ask about";
		case PoliceLeadKind::Residents: return "look up residents";
		case PoliceLeadKind::Records: return "look up records";
		case PoliceLeadKind::Looks: return "match description";
		case PoliceLeadKind::Alibi: return "check alibi";
		case PoliceLeadKind::OtherCases: return "check other cases";
		case PoliceLeadKind::Family: return "ask the family";
		case PoliceLeadKind::Colleagues: return "ask at work";
		case PoliceLeadKind::AlibiPlace: return "ask where they said they were";
		case PoliceLeadKind::Neighbours: return "knock next door";
		case PoliceLeadKind::Count: break;
	}
	return "?";
}

auto csim::logic::police_case_status_name(
	PoliceCaseStatus const status
) -> char const *
{
	switch (status) {
		case PoliceCaseStatus::Queued: return "queued";
		case PoliceCaseStatus::Active: return "active";
		case PoliceCaseStatus::Review: return "awaiting verdict";
		case PoliceCaseStatus::Guilty: return "guilty";
		case PoliceCaseStatus::Innocent: return "innocent";
		case PoliceCaseStatus::Cold: return "cold";
	}
	return "?";
}

auto csim::logic::police_case_retired(PoliceCaseStatus const status) -> bool
{
	return (
		status == PoliceCaseStatus::Guilty
		|| status == PoliceCaseStatus::Innocent
		|| status == PoliceCaseStatus::Cold
	);
}

// -----------------------------------------------------------------------------
// -- police case
// -----------------------------------------------------------------------------

auto csim::logic::police_cases() -> srat::slice<PoliceCase const>
{
	std::vector<PoliceCase> const & cases = impl_police().cases;
	return { cases.data(), cases.size() };
}

auto csim::logic::police_case_mut(u32 const id) -> PoliceCase &
{
	std::vector<PoliceCase> & cases = impl_police().cases;
	SRAT_ASSERT(id < cases.size());
	return cases[id];
}

auto csim::logic::police_case_link_add(
	PoliceCase & policeCase,
	PoliceLink const & link
) -> void
{
	bool const known = std::ranges::any_of(
		policeCase.links,
		[&](PoliceLink const & other) {
			return (
				other.reason == link.reason
				&& other.from == link.from
				&& other.to == link.to
			);
		}
	);
	if (!known) { policeCase.links.emplace_back(link); }
}

auto csim::logic::police_case_lead_add(
	PoliceCase & policeCase,
	PoliceLead const & lead
) -> void
{
	auto const same = [&](PoliceLead const & other) {
		return (
			other.kind == lead.kind
			&& other.person == lead.person
			&& other.subject == lead.subject
			&& other.place == lead.place
		);
	};
	bool const known = (
		std::ranges::any_of(policeCase.leads, same)
		|| std::ranges::any_of(policeCase.leadsDone, same)
	);
	if (!known) { policeCase.leads.emplace_back(lead); }
}

auto csim::logic::police_case_statement_add(
	PoliceCase & policeCase,
	PoliceStatement const & statement,
	PoliceLinkReason const about,
	i32 const weight
) -> u32
{
	u32 const index = static_cast<u32>(policeCase.statements.size());
	policeCase.statements.emplace_back(statement);
	policeCase.progressed = std::max(policeCase.progressed, statement.taken);
	PoliceNode const node { PoliceNodeKind::Statement, index };
	if (statement.source != skPoliceNone) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::Said,
				.from = { PoliceNodeKind::Person, statement.source },
				.to = node,
				.weight = 0,
			}
		);
	}
	if (statement.subject != skPoliceNone) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = about,
				.from = node,
				.to = { PoliceNodeKind::Person, statement.subject },
				.weight = weight * statement.credibility / 100,
			}
		);
	}
	if (statement.place) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::At,
				.from = node,
				.to = { PoliceNodeKind::Place, statement.place->id },
				.weight = 0,
			}
		);
	}
	return index;
}

auto csim::logic::police_case_note(
	PoliceCase & policeCase,
	CalendarTimestamp const at,
	std::optional<api::IdNumber> const officer,
	std::string text
) -> void
{
	policeCase.notes.emplace_back(
		PoliceCaseNote { .at = at, .officer = officer, .text = std::move(text) }
	);
}

auto csim::logic::police_case_links_of(
	PoliceCase const & policeCase,
	PoliceNode const node
) -> std::vector<PoliceLink>
{
	std::vector<PoliceLink> links {};
	for (PoliceLink const & link : policeCase.links) {
		if (link.from == node || link.to == node) { links.emplace_back(link); }
	}
	return links;
}

// returns true if the person lives or works at the scene, as far as the case
//   knows
auto csim::logic::impl_police_belongs_there(
	PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	return std::ranges::any_of(
		policeCase.links,
		[&](PoliceLink const & link) {
			bool const belongs = (
				link.reason == PoliceLinkReason::LivesAt
				|| link.reason == PoliceLinkReason::WorksAt
			);
			return (
				belongs
				&& link.from.kind == PoliceNodeKind::Person
				&& police_person_resolve(static_cast<u32>(link.from.index))
					== person
				&& link.to.index == policeCase.place.id
			);
		}
	);
}

// returns the person the description stands for, or skPoliceNone when it
//   doesn't say enough
static
auto impl_police_described_person(
	csim::logic::PoliceCase const & policeCase,
	csim::api::Description const & description,
	csim::CalendarTimestamp const now
) -> u32
{
	using namespace csim::logic;
	(void)policeCase;
	if (!description.suspected) { return skPoliceNone; }
	return police_person_of_name(*description.suspected, now);
}

// returns the case the call is about, if there already is one
static
auto impl_police_case_find(
	csim::api::TipReport const & report
) -> std::optional<u32>
{
	using namespace csim::logic;
	bool const accuses = report.kind == csim::api::TipReport::Kind::Accusation;
	csim::CalendarDuration const window = (
		accuses ? skImplPoliceAccusationWindow : skImplPoliceSameCrime
	);
	std::vector<PoliceCase> const & cases = impl_police().cases;
	for (u32 index = static_cast<u32>(cases.size()); index-- > 0u;) {
		PoliceCase const & policeCase = cases[index];
		bool const decided = (
			policeCase.status == PoliceCaseStatus::Guilty
			|| policeCase.status == PoliceCaseStatus::Innocent
		);
		if (decided || policeCase.place != report.place) { continue; }
		csim::CalendarDuration const apart = (
			report.at > policeCase.happened
			? report.at - policeCase.happened
			: policeCase.happened - report.at
		);
		if (apart <= window) { return index; }
	}
	return std::nullopt;
}

auto csim::logic::police_report_take(
	api::Station & station,
	api::TipReport const & report
) -> u32
{
	ImplPoliceState & state = impl_police();
	CalendarTimestamp const now = station.now();
	state.tally.reports += 1u;
	using Kind = api::TipReport::Kind;
	bool const live = report.kind == Kind::Live;
	bool const accuses = report.kind == Kind::Accusation;

	// -- a case it fits, or a new one
	std::optional<u32> const found = impl_police_case_find(report);
	u32 const id = found ? *found : static_cast<u32>(state.cases.size());
	if (!found) {
		state.tally.cases += 1u;
		state.cases.emplace_back(
			PoliceCase {
				.id = id,
				.status = PoliceCaseStatus::Queued,
				.action = report.action,
				.place = report.place,
				.home = station.placeKind(report.place) == api::PlaceKind::Home,
				.happened = report.at,
				.reported = now,
				.progressed = now,
				.live = live,
			}
		);
	}
	station.file(report.ticket, id);
	PoliceCase & policeCase = state.cases[id];
	if (policeCase.status == PoliceCaseStatus::Cold) {
		policeCase.status = PoliceCaseStatus::Queued;
		police_case_note(
			policeCase,
			now,
			std::nullopt,
			"reopened by a new report"
		);
	}
	if (live) { policeCase.live = true; }

	// -- who called, and who they describe
	u32 const caller = (
		report.caller
		? police_person_of_record(*report.caller, now)
		: skPoliceNone
	);
	u32 const subject = (
		report.suspect
		? impl_police_described_person(policeCase, *report.suspect, now)
		: skPoliceNone
	);

	// -- what it amounts to
	PoliceStatementKind const statementKind = (
		accuses
		? PoliceStatementKind::Accusation
		: live ? PoliceStatementKind::ReportLive : PoliceStatementKind::Report
	);
	i32 const weight = (
		accuses
		? skImplPoliceAccusationWeight
		: live ? skImplPoliceLiveWeight : skImplPoliceReportWeight
	);
	u8 credibility = std::min<u8>(report.confidence, 100u);
	if (caller == skPoliceNone) {
		credibility = std::min(credibility, skImplPoliceAnonymousCredibility);
	}
	if (accuses) {
		credibility = std::min(credibility, skImplPoliceAccusationCredibility);
	}
	// -- what was seen is a fact for the persona, who it was a suspicion
	api::Description const seen = report.suspect.value_or(
		api::Description { .looks = {}, .looksConfidence = 0u }
	);
	u32 const named = subject == caller ? skPoliceNone : subject;
	u8 const sure = named == skPoliceNone ? 0u : seen.suspectedConfidence;
	u32 const statement = police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = statementKind,
			.source = caller,
			.subject = named,
			.place = report.place,
			.at = report.at,
			.taken = now,
			.credibility = credibility,
			.looks = seen.looks,
			.looksConfidence = seen.looksConfidence,
			.suspectedConfidence = accuses ? u8 { 60u } : sure,
			.faceSeen = seen.faceSeen,
		},
		PoliceLinkReason::About,
		weight * (accuses ? 60 : sure) / 100
	);
	if (seen.looks.count() > 0u) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::About,
				.from = { PoliceNodeKind::Statement, statement },
				.to = {
					PoliceNodeKind::Person,
					police_case_persona_person(policeCase),
				},
				.weight = 0,
			}
		);
	}
	if (report.victim && caller != skPoliceNone) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LivesAt,
				.from = { PoliceNodeKind::Person, caller },
				.to = { PoliceNodeKind::Place, report.place.id },
				.weight = 0,
			}
		);
	}

	// -- and what to look into
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Residents,
			.place = report.place,
			.added = now,
		}
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Canvass,
			.place = report.place,
			.added = now,
		}
	);
	bool const atScene = (
		report.caller && report.caller->home
		&& *report.caller->home == report.place
	);
	if (caller != skPoliceNone && !atScene) {
		police_case_lead_add(
			policeCase,
			PoliceLead {
				.kind = PoliceLeadKind::Visit,
				.person = caller,
				.added = now,
			}
		);
	}
	if (subject != skPoliceNone && subject != caller) {
		PolicePerson const & person = police_people()[subject];
		police_case_lead_add(
			policeCase,
			PoliceLead {
				.kind = (
					person.name ? PoliceLeadKind::Records : PoliceLeadKind::Looks
				),
				.person = subject,
				.added = now,
			}
		);
	}
	police_case_note(
		policeCase,
		now,
		std::nullopt,
		std::format(
			"tip line: {} from {}",
			police_statement_kind_name(statementKind),
			(
				caller == skPoliceNone
				? std::string { "someone anonymous" }
				: police_person_text(caller)
			)
		)
	);
	police_case_suspects_update(policeCase);
	return id;
}

auto csim::logic::police_tally() -> PoliceTally const &
{
	return impl_police().tally;
}

auto csim::logic::police_officers() -> srat::slice<PoliceOfficer const>
{
	std::vector<PoliceOfficer> const & officers = impl_police().officers;
	return { officers.data(), officers.size() };
}

auto csim::logic::police_pair_cases() -> srat::slice<u32 const>
{
	std::vector<u32> const & pairs = impl_police().pairCases;
	return { pairs.data(), pairs.size() };
}
