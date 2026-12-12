#include <sim/police.hpp>

#include <sim/crime.hpp>
#include <sim/memory-report.hpp>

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

struct ImplPoliceState {
	std::optional<csim::PoliceStationCreateInfo> station {};
	std::vector<csim::PolicePerson> people {};
	std::vector<csim::PoliceCase> cases {};
	std::vector<csim::PoliceCustody> custody {};
	std::vector<csim::PolicePair> pairs {};
	u32 tipRead { 0u };
	csim::PoliceTally tally {};
};

static
auto impl_police() -> ImplPoliceState &
{
	static ImplPoliceState sState {};
	return sState;
}

// -----------------------------------------------------------------------------
// -- police station
// -----------------------------------------------------------------------------

auto csim::police_station_create(
	PoliceStationCreateInfo const & createInfo
) -> void
{
	impl_police().station = createInfo;
}

auto csim::police_station() -> PoliceStationCreateInfo const *
{
	ImplPoliceState const & state = impl_police();
	return state.station ? &*state.station : nullptr;
}

auto csim::police_tip_read_mut() -> u32 &
{
	return impl_police().tipRead;
}

auto csim::police_clear() -> void
{
	impl_police() = ImplPoliceState {};
}

// -----------------------------------------------------------------------------
// -- police person
// -----------------------------------------------------------------------------

auto csim::police_people() -> srat::slice<PolicePerson const>
{
	std::vector<PolicePerson> const & people = impl_police().people;
	return { people.data(), people.size() };
}

auto csim::police_person_resolve(u32 person) -> u32
{
	std::vector<PolicePerson> const & people = impl_police().people;
	while (person < people.size() && people[person].sameAs != skPoliceNone) {
		person = people[person].sameAs;
	}
	return person;
}

auto csim::police_person_text(u32 const index) -> std::string
{
	std::vector<PolicePerson> const & people = impl_police().people;
	if (index >= people.size()) { return "nobody"; }
	PolicePerson const & person = people[police_person_resolve(index)];
	if (person.name) { return character_name_text(*person.name); }
	return std::format("unknown #{}", index);
}

auto csim::police_person_mut(u32 const person) -> PolicePerson &
{
	std::vector<PolicePerson> & people = impl_police().people;
	SRAT_ASSERT(person < people.size());
	return people[person];
}

auto csim::police_person_of_entity(
	entt::entity const entity,
	CharacterName const name,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;

	// -- someone already identified
	for (u32 index = 0u; index < people.size(); ++index) {
		if (people[index].sameAs != skPoliceNone) { continue; }
		if (people[index].entity == entity) { return index; }
	}

	// -- someone only known by the name, who turns out to be them
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson & person = people[index];
		bool const named = (
			person.sameAs == skPoliceNone
			&& person.entity == entt::null
			&& person.name
			&& *person.name == name
		);
		if (!named) { continue; }
		person.entity = entity;
		return index;
	}

	// -- someone new
	people.emplace_back(
		PolicePerson {
			.name = name,
			.looks = {},
			.entity = entity,
			.home = std::nullopt,
			.sameAs = skPoliceNone,
			.noted = now,
		}
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::police_person_of_name(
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
		PolicePerson {
			.name = name,
			.looks = {},
			.entity = entt::null,
			.home = std::nullopt,
			.sameAs = skPoliceNone,
			.noted = now,
		}
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::police_person_described(
	CharacterTraits const & looks,
	CalendarTimestamp const now
) -> u32
{
	std::vector<PolicePerson> & people = impl_police().people;
	people.emplace_back(
		PolicePerson {
			.name = std::nullopt,
			.looks = looks,
			.entity = entt::null,
			.home = std::nullopt,
			.sameAs = skPoliceNone,
			.noted = now,
		}
	);
	return static_cast<u32>(people.size() - 1u);
}

auto csim::police_person_described_in(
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
			&& person.entity == entt::null
			&& person.looks.shared(looks) >= skImplPoliceLooksLeast
			&& person.looks.agrees(looks)
		);
		if (!fits) { continue; }
		person.looks.learn(looks);
		return index;
	}
	return police_person_described(looks, now);
}

auto csim::police_person_merge(u32 into, u32 from) -> void
{
	into = police_person_resolve(into);
	from = police_person_resolve(from);
	if (into == from) { return; }
	PolicePerson & kept = police_person_mut(into);
	PolicePerson & gone = police_person_mut(from);
	kept.looks.learn(gone.looks);
	if (!kept.name) { kept.name = gone.name; }
	if (kept.entity == entt::null) { kept.entity = gone.entity; }
	if (!kept.home) { kept.home = gone.home; }
	gone.sameAs = into;
}

auto csim::police_people_fitting(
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
			&& person.entity != entt::null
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

auto csim::police_statement_kind_name(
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
		case PoliceStatementKind::Analysis: return "desk work";
		case PoliceStatementKind::Count: break;
	}
	return "?";
}

auto csim::police_link_reason_name(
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

auto csim::police_lead_desk(PoliceLeadKind const kind) -> bool
{
	switch (kind) {
		case PoliceLeadKind::Canvass:
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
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

auto csim::police_lead_kind_name(PoliceLeadKind const kind) -> char const *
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
		case PoliceLeadKind::Count: break;
	}
	return "?";
}

auto csim::police_case_status_name(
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

auto csim::police_case_retired(PoliceCaseStatus const status) -> bool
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

auto csim::police_cases() -> srat::slice<PoliceCase const>
{
	std::vector<PoliceCase> const & cases = impl_police().cases;
	return { cases.data(), cases.size() };
}

auto csim::police_case_mut(u32 const id) -> PoliceCase &
{
	std::vector<PoliceCase> & cases = impl_police().cases;
	SRAT_ASSERT(id < cases.size());
	return cases[id];
}

auto csim::police_case_link_add(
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

auto csim::police_case_lead_add(
	PoliceCase & policeCase,
	PoliceLead const & lead
) -> void
{
	auto const same = [&](PoliceLead const & other) {
		return (
			other.kind == lead.kind
			&& other.person == lead.person
			&& other.subject == lead.subject
			&& other.site == lead.site
		);
	};
	bool const known = (
		std::ranges::any_of(policeCase.leads, same)
		|| std::ranges::any_of(policeCase.leadsDone, same)
	);
	if (!known) { policeCase.leads.emplace_back(lead); }
}

auto csim::police_case_statement_add(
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
	if (statement.site) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::At,
				.from = node,
				.to = { PoliceNodeKind::Place, statement.site->id },
				.weight = 0,
			}
		);
	}
	return index;
}

auto csim::police_case_note(
	PoliceCase & policeCase,
	CalendarTimestamp const at,
	entt::entity const officer,
	std::string text
) -> void
{
	policeCase.notes.emplace_back(
		PoliceCaseNote { .at = at, .officer = officer, .text = std::move(text) }
	);
}

auto csim::police_case_links_of(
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

auto csim::police_message_text(
	CommunicationContent const & content
) -> std::string
{
	// -- an officer, over the radio
	CommunicationPolice const & police = content.police;
	if (content.kind == CommunicationKind::Radio) {
		std::vector<PoliceCase> const & cases = impl_police().cases;
		if (police.caseId >= cases.size()) { return "radio"; }
		PoliceCase const & policeCase = cases[police.caseId];
		if (police.note >= policeCase.notes.size()) { return "radio"; }
		return std::format(
			"case {}: {}",
			police.caseId,
			policeCase.notes[police.note].text
		);
	}

	// -- or someone calling the tip line
	MemoryReport const & report = content.report;
	char const * const kind = (
		police.kind == CommunicationPoliceKind::Live ? "happening now"
		: police.kind == CommunicationPoliceKind::Accusation ? "i know who did it"
		: "it already happened"
	);
	std::string text = std::format(
		"{} ({}){}",
		report.action == MemoryAction::BreakIn ? "break-in" : "theft",
		kind,
		report.site && world_site_valid(*report.site)
		? std::format(" at {}", world_site_name(*report.site))
		: std::string {}
	);
	MemoryReportActor const & actor = report.actors[0];
	if (actor.kind == MemoryReportActorKind::Named) {
		text += std::format(", it was {}", character_name_text(actor.name));
	}
	if (actor.kind == MemoryReportActorKind::Looks) {
		text += std::format(
			", saw someone, {} things about their looks",
			actor.looks.count()
		);
	}
	if (police.anonymous) { text += ", won't give a name"; }
	return text;
}

// returns true if the person lives at the scene, as far as the case knows
static
auto impl_police_lives_there(
	csim::PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	return std::ranges::any_of(
		policeCase.links,
		[&](csim::PoliceLink const & link) {
			bool const belongs = (
				link.reason == csim::PoliceLinkReason::LivesAt
				|| link.reason == csim::PoliceLinkReason::WorksAt
			);
			return (
				belongs
				&& link.from.kind == csim::PoliceNodeKind::Person
				&& csim::police_person_resolve(static_cast<u32>(link.from.index))
					== person
				&& link.to.index == policeCase.site.id
			);
		}
	);
}

auto csim::police_case_suspects_update(PoliceCase & policeCase) -> void
{
	// -- everything pointing at a person
	std::vector<PoliceSuspect> suspects {};
	for (PoliceLink const & link : policeCase.links) {
		if (link.to.kind != PoliceNodeKind::Person || link.weight == 0) {
			continue;
		}
		u32 const person = police_person_resolve(static_cast<u32>(link.to.index));
		auto const it = std::ranges::find(
			suspects,
			person,
			&PoliceSuspect::person
		);
		if (it != suspects.end()) {
			it->score += link.weight;
			continue;
		}
		suspects.emplace_back(
			PoliceSuspect { .person = person, .score = link.weight }
		);
	}

	// -- other than whoever was robbed, or works the case
	std::erase_if(
		suspects,
		[&](PoliceSuspect const & suspect) {
			return (
				suspect.score <= 0
				|| police_people()[suspect.person].officer
				|| impl_police_lives_there(policeCase, suspect.person)
			);
		}
	);
	std::ranges::stable_sort(suspects, std::greater {}, &PoliceSuspect::score);
	policeCase.suspects = std::move(suspects);
}

// returns the person the report describes, or skPoliceNone
static
auto impl_police_actor_person(
	csim::PoliceCase const & policeCase,
	csim::MemoryReportActor const & actor,
	u32 const teller,
	csim::CalendarTimestamp const now
) -> u32
{
	switch (actor.kind) {
		case csim::MemoryReportActorKind::Unknown: return csim::skPoliceNone;
		case csim::MemoryReportActorKind::Teller: return teller;
		case csim::MemoryReportActorKind::Named:
			return csim::police_person_of_name(actor.name, now);
		case csim::MemoryReportActorKind::Looks:
			if (actor.looks.count() < skImplPoliceLooksLeast) {
				return csim::skPoliceNone;
			}
			return csim::police_person_described_in(policeCase, actor.looks, now);
	}
	return csim::skPoliceNone;
}

// returns the case the report is about, if there already is one
static
auto impl_police_case_find(
	csim::CommunicationContent const & content
) -> std::optional<u32>
{
	csim::MemoryReport const & report = content.report;
	if (!report.site) { return std::nullopt; }
	bool const accuses = (
		content.police.kind == csim::CommunicationPoliceKind::Accusation
	);
	csim::CalendarDuration const window = (
		accuses ? skImplPoliceAccusationWindow : skImplPoliceSameCrime
	);
	std::vector<csim::PoliceCase> const & cases = impl_police().cases;
	for (u32 index = static_cast<u32>(cases.size()); index-- > 0u;) {
		csim::PoliceCase const & policeCase = cases[index];
		bool const decided = (
			policeCase.status == csim::PoliceCaseStatus::Guilty
			|| policeCase.status == csim::PoliceCaseStatus::Innocent
		);
		if (decided || policeCase.site != *report.site) { continue; }
		csim::CalendarDuration const apart = (
			report.timestamp > policeCase.happened
			? report.timestamp - policeCase.happened
			: policeCase.happened - report.timestamp
		);
		if (apart <= window) { return index; }
	}
	return std::nullopt;
}

auto csim::police_report_take(PoliceReportInfo const & reportInfo) -> u32
{
	ImplPoliceState & state = impl_police();
	CommunicationContent const & content = reportInfo.content;
	MemoryReport const & report = content.report;
	CalendarTimestamp const now = reportInfo.now;
	state.tally.reports += 1u;
	CommunicationPoliceKind const kind = content.police.kind;
	bool const live = kind == CommunicationPoliceKind::Live;

	// -- a case it fits, or a new one
	std::optional<u32> const found = impl_police_case_find(content);
	u32 const id = (
		found ? *found : static_cast<u32>(state.cases.size())
	);
	if (!found) {
		state.tally.cases += 1u;
		state.cases.emplace_back(
			PoliceCase {
				.id = id,
				.status = PoliceCaseStatus::Queued,
				.action = report.action,
				.site = report.site.value_or(WorldSite {}),
				.happened = report.timestamp,
				.reported = now,
				.progressed = now,
				.live = live,
				.debugCrime = content.police.debugCrime,
			}
		);
	}
	PoliceCase & policeCase = state.cases[id];
	if (policeCase.status == PoliceCaseStatus::Cold) {
		policeCase.status = PoliceCaseStatus::Queued;
		police_case_note(policeCase, now, entt::null, "reopened by a new report");
	}
	if (live && !policeCase.live) { policeCase.live = true; }
	if (policeCase.debugCrime == skPoliceNone) {
		policeCase.debugCrime = content.police.debugCrime;
	}

	// -- who called, and who they describe
	u32 const caller = (
		reportInfo.caller == entt::null || content.police.anonymous
		? skPoliceNone
		: police_person_of_entity(reportInfo.caller, reportInfo.callerName, now)
	);
	if (caller != skPoliceNone && reportInfo.callerHome) {
		police_person_mut(caller).home = reportInfo.callerHome;
	}
	u32 const subject = (
		report.actorCount > 0u
		? impl_police_actor_person(policeCase, report.actors[0], caller, now)
		: skPoliceNone
	);
	u32 const victim = (
		report.actorCount > 1u
		? impl_police_actor_person(policeCase, report.actors[1], caller, now)
		: skPoliceNone
	);

	// -- what it amounts to
	PoliceStatementKind const statementKind = (
		kind == CommunicationPoliceKind::Accusation
		? PoliceStatementKind::Accusation
		: live ? PoliceStatementKind::ReportLive : PoliceStatementKind::Report
	);
	i32 const weight = (
		kind == CommunicationPoliceKind::Accusation
		? skImplPoliceAccusationWeight
		: live ? skImplPoliceLiveWeight : skImplPoliceReportWeight
	);
	u8 credibility = std::min<u8>(report.confidence, 100u);
	if (caller == skPoliceNone) {
		credibility = std::min(credibility, skImplPoliceAnonymousCredibility);
	}
	if (kind == CommunicationPoliceKind::Accusation) {
		credibility = std::min(credibility, skImplPoliceAccusationCredibility);
	}
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = statementKind,
			.source = caller,
			.subject = subject == caller ? skPoliceNone : subject,
			.site = report.site,
			.at = report.timestamp,
			.taken = now,
			.credibility = credibility,
			.officer = entt::null,
		},
		PoliceLinkReason::About,
		weight
	);
	if (victim != skPoliceNone && report.site) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LivesAt,
				.from = { PoliceNodeKind::Person, victim },
				.to = { PoliceNodeKind::Place, report.site->id },
				.weight = 0,
			}
		);
	}

	// -- and what to look into
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Residents,
			.site = report.site,
			.added = now,
		}
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Canvass,
			.site = report.site,
			.added = now,
		}
	);
	bool const atScene = (
		reportInfo.callerHome && report.site
		&& *reportInfo.callerHome == *report.site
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
		entt::null,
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

// -----------------------------------------------------------------------------
// -- police pair
// -----------------------------------------------------------------------------

auto csim::police_pair_add(PolicePair const & pair) -> u32
{
	std::vector<PolicePair> & pairs = impl_police().pairs;
	pairs.emplace_back(pair);
	return static_cast<u32>(pairs.size() - 1u);
}

auto csim::police_pairs() -> srat::slice<PolicePair const>
{
	std::vector<PolicePair> const & pairs = impl_police().pairs;
	return { pairs.data(), pairs.size() };
}

auto csim::police_pair_mut(u32 const pair) -> PolicePair &
{
	std::vector<PolicePair> & pairs = impl_police().pairs;
	SRAT_ASSERT(pair < pairs.size());
	return pairs[pair];
}

// -----------------------------------------------------------------------------
// -- police verdict
// -----------------------------------------------------------------------------

auto csim::police_case_judge(
	u32 const id,
	PoliceVerdict const verdict,
	CalendarTimestamp const now
) -> void
{
	ImplPoliceState & state = impl_police();
	PoliceCase & policeCase = police_case_mut(id);
	if (policeCase.status != PoliceCaseStatus::Review) { return; }
	policeCase.retired = now;
	entt::entity const accused = (
		policeCase.accused == skPoliceNone
		? entt::null
		: police_people()[police_person_resolve(policeCase.accused)].entity
	);

	// -- against who really did it
	bool const right = (
		policeCase.debugCrime < crimes().size()
		&& crimes()[policeCase.debugCrime].thief == accused
	);
	bool const guilty = verdict == PoliceVerdict::Guilty;
	policeCase.status = (
		guilty ? PoliceCaseStatus::Guilty : PoliceCaseStatus::Innocent
	);
	if (guilty) {
		state.tally.convicted += 1u;
		state.tally.convictedRightly += right ? 1u : 0u;
	} else {
		state.tally.acquitted += 1u;
		state.tally.acquittedWrongly += right ? 1u : 0u;
	}
	police_case_note(
		policeCase,
		now,
		entt::null,
		std::format(
			"judged {}",
			guilty ? "guilty" : "innocent"
		)
	);

	// -- held for the sentence, or let go
	bool held = false;
	for (PoliceCustody & custody : state.custody) {
		if (custody.caseId != id) { continue; }
		bool const them = custody.entity == accused;
		custody.until = guilty && them ? now + skPoliceSentence : now;
		held = held || them;
	}
	if (guilty && !held && accused != entt::null) {
		state.custody.emplace_back(
			PoliceCustody {
				.entity = accused,
				.caseId = id,
				.until = now + skPoliceSentence,
				.since = now,
				.held = false,
			}
		);
	}
}

auto csim::police_custody() -> srat::slice<PoliceCustody const>
{
	std::vector<PoliceCustody> const & custody = impl_police().custody;
	return { custody.data(), custody.size() };
}

auto csim::police_custody_mut() -> std::vector<PoliceCustody> &
{
	return impl_police().custody;
}

auto csim::police_tally() -> PoliceTally const &
{
	return impl_police().tally;
}

auto csim::police_tally_mut() -> PoliceTally &
{
	return impl_police().tally;
}
