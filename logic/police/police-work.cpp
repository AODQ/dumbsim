#include <police/police.hpp>
#include <police/police-impl.hpp>

#include <algorithm>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace api = csim::api;
using namespace csim::logic;

// how long officers look around a scene, how far they look, and the ticks
//   each talk takes
static constexpr csim::CalendarDuration skImplPoliceCanvass = (
	csim::calendar_minutes(40u)
);
static constexpr u32 skImplPoliceCanvassRange = 8u;

// how far off officers look for anyone to walk up to and talk to, and how
//   many talking turns they try catching up with someone before giving up
static constexpr u32 skImplPoliceCanvassReach = 30u;
static constexpr u32 skImplPoliceApproachTurns = 20u;

// talking turns with nobody left around before officers move on
static constexpr u32 skImplPoliceIdleTurns = 30u;
static constexpr u64 skImplPoliceTalkTicks = 6u;

// how long an officer waits at a door, and gives a lead before trying it
//   again, and how many tries it gets
static constexpr csim::CalendarDuration skImplPoliceDoorPatience = (
	csim::calendar_minutes(20u)
);

// how many traits the persona needs before anyone at the scene is asked
//   whether they saw someone like it, and how sure a name given then is
static constexpr u32 skImplPoliceSceneLikeLeast = 2u;
static constexpr u8 skImplPoliceSceneLikeNamed = 15u;

// how many traits of someone's looks a description has to share, without
//   any against, to be taken for them
static constexpr u32 skImplPoliceSeenLikeShared = 4u;

// how long before the time of day someone says they were somewhere officers
//   go to ask there
static constexpr csim::CalendarDuration skImplPoliceSameTimeEarly = (
	csim::calendar_minutes(15u)
);

// how long officers ask around where someone says it was
static constexpr csim::CalendarDuration skImplPoliceAlibiAsking = (
	csim::calendar_minutes(30u)
);
static constexpr csim::CalendarDuration skImplPoliceRetry = (
	csim::calendar_hours(3u)
);
static constexpr u32 skImplPoliceTries = 4u;

// longest it takes to get anywhere, before giving up on it
static constexpr csim::CalendarDuration skImplPoliceTravelMost = (
	csim::calendar_hours(2u)
);

// how long desk work on a lead takes
static constexpr csim::CalendarDuration skImplPoliceDeskWork = (
	csim::calendar_minutes(20u)
);

// how long after it was called in anyone running from the scene is held
static constexpr csim::CalendarDuration skImplPoliceFresh = (
	csim::calendar_hours(1u)
);

// how much each kind of statement counts against whoever it is about
static constexpr i32 skImplPoliceSeenInside = 40;
static constexpr i32 skImplPoliceSeenNear = 12;
static constexpr i32 skImplPoliceArrested = 50;
static constexpr i32 skImplPoliceIdRefused = 8;

// how many traits the persona needs before anyone is asked who looks like it,
//   and how sure looks are that someone pictured from memory
static constexpr u32 skImplPoliceLooksPicture = 4u;
static constexpr u8 skImplPoliceLooksPictured = 60u;

// how many other cases' wanted are asked about at most, whoever is talked to
static constexpr usize skImplPoliceWantedMost = 3u;
static constexpr i32 skImplPoliceAlibiRefused = 10;
static constexpr i32 skImplPoliceAtScene = 20;
static constexpr i32 skImplPoliceContradicted = 30;
static constexpr i32 skImplPoliceCorroborated = -30;
static constexpr i32 skImplPoliceOtherCase = 10;

// how far apart in time two accounts of where someone was may be
static constexpr csim::CalendarDuration skImplPoliceAlibiWindow = (
	csim::calendar_hours(1u)
);

// traits it takes for a description to mean anything, and most people it may
//   fit to be worth anything
static constexpr u32 skImplPoliceLooksLeast = 3u;
static constexpr usize skImplPoliceLooksMost = 4u;

// match it takes to send a case to the judge, how far ahead of the next the
//   suspect has to be, and the match that does without asking for an alibi
static constexpr i32 skImplPoliceSure = 60;
static constexpr i32 skImplPoliceAhead = 10;
static constexpr i32 skImplPoliceCertain = 85;

// how many candidates are followed up at once, and how many leads are spent
//   on one at the most
static constexpr u32 skImplPoliceFollowed = 2u;
static constexpr u32 skImplPoliceEffortMost = 12u;

// how long a case goes without anything new, and at the most, before it is
//   cold
static constexpr csim::CalendarDuration skImplPoliceStale = (
	csim::calendar_hours(6u)
);
static constexpr csim::CalendarDuration skImplPoliceOld = (
	csim::calendar_days(2u)
);

// ticks between weighing up every case
static constexpr u64 skImplPoliceUpkeepInterval = 10u;

namespace
{
	// everything a tick of police work has to hand
	struct ImplWork {
		api::Station & station;
		srat::slice<api::Officer * const> officers;
		csim::CalendarTimestamp now;

		// returns the officer's interface, if it is about this tick
		[[nodiscard]]
		auto officer(api::IdNumber const id) const -> api::Officer *
		{
			for (api::Officer * const each : officers) {
				if (each->id() == id) { return each; }
			}
			return nullptr;
		}
	};
}

// returns the officer's state, by id
static
auto impl_police_officer(api::IdNumber const id) -> PoliceOfficer *
{
	for (PoliceOfficer & officer : impl_police().officers) {
		if (officer.id == id) { return &officer; }
	}
	return nullptr;
}

// says something on the case, over the radio if an officer says it
static
auto impl_police_radio(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer * const officer,
	std::string text
) -> void
{
	if (officer) { officer->radio(policeCase.id, text); }
	police_case_note(
		policeCase,
		work.now,
		officer ? std::optional { officer->id() } : std::nullopt,
		std::move(text)
	);
}

static
auto impl_police_place_name(
	ImplWork const & work,
	std::optional<api::Place> const place
) -> std::string
{
	if (!place) { return "no fixed address"; }
	return std::string { work.station.placeName(*place) };
}

// adds what to look into about someone just named or described
static
auto impl_police_person_leads(
	PoliceCase & policeCase,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	if (index == skPoliceNone) { return; }
	u32 const resolved = police_person_resolve(index);
	PolicePerson const & person = police_people()[resolved];
	PoliceLeadKind kind = PoliceLeadKind::Visit;
	if (!person.id) {
		kind = person.name ? PoliceLeadKind::Records : PoliceLeadKind::Looks;
	}
	police_case_lead_add(
		policeCase,
		PoliceLead { .kind = kind, .person = resolved, .added = now }
	);
}

// returns true if the person was already asked where it was
static
auto impl_police_alibi_asked(
	PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	u32 const resolved = police_person_resolve(person);
	return std::ranges::any_of(
		policeCase.statements,
		[&](PoliceStatement const & statement) {
			bool const own = (
				statement.subject != skPoliceNone
				&& police_person_resolve(statement.subject) == resolved
			);
			return own && (
				statement.kind == PoliceStatementKind::Alibi
				|| (
					statement.kind == PoliceStatementKind::Refused
					&& statement.source == statement.subject
				)
			);
		}
	);
}

// returns the person a witness suspects it was, or skPoliceNone
static
auto impl_police_described(
	api::Description const & who,
	csim::CalendarTimestamp const now
) -> u32
{
	if (!who.suspected) { return skPoliceNone; }
	return police_person_of_name(*who.suspected, now);
}

// returns the candidate the person is, if they are one and not ruled out
static
auto impl_police_viable(
	PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	PoliceCandidate const * const candidate = (
		police_case_candidate(policeCase, person)
	);
	return candidate && !candidate->ruledOut;
}

// -----------------------------------------------------------------------------
// -- talking to people
// -----------------------------------------------------------------------------

// asks the person where it was at the time
static
auto impl_police_ask_alibi(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person
) -> void
{
	api::WhereaboutsAnswer const answer = (
		officer.askWhereabouts(seen, std::nullopt, policeCase.happened)
	);
	std::string const name = police_person_text(person);
	if (answer.answered == api::Answered::Unable) { return; }
	bool const forgot = (
		answer.answered == api::Answered::Ignorant
		|| (answer.answered == api::Answered::Told && !answer.place)
	);
	if (forgot) {
		// -- doesn't remember, which holds nothing against them
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::Alibi,
				.source = person,
				.subject = person,
				.place = std::nullopt,
				.at = policeCase.happened,
				.taken = work.now,
				.credibility = 100u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			0
		);
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format("{} doesn't remember where they were", name)
		);
		return;
	}
	if (answer.answered != api::Answered::Told || !answer.place) {
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::Refused,
				.source = person,
				.subject = person,
				.place = std::nullopt,
				.at = policeCase.happened,
				.taken = work.now,
				.credibility = 100u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			skImplPoliceAlibiRefused
		);
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format("{} won't say where they were", name)
		);
		return;
	}
	bool const there = *answer.place == policeCase.place;
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::Alibi,
			.source = person,
			.subject = person,
			.place = answer.place,
			.at = policeCase.happened,
			.taken = work.now,
			.credibility = 100u,
			.officer = officer.id(),
		},
		PoliceLinkReason::About,
		there ? skImplPoliceAtScene : 0
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Alibi,
			.person = person,
			.added = work.now,
		}
	);
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{} says they were at {}",
			name,
			impl_police_place_name(work, answer.place)
		)
	);
}

// asks the person where someone else was at the time
static
auto impl_police_ask_about(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person,
	u32 const subject
) -> void
{
	PolicePerson const & about = police_people()[police_person_resolve(subject)];
	if (!about.name) { return; }
	api::WhereaboutsAnswer const answer = (
		officer.askWhereabouts(seen, about.name, policeCase.happened)
	);
	if (answer.answered != api::Answered::Told || !answer.place) {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"{} doesn't know where {} was",
				police_person_text(person),
				police_person_text(subject)
			)
		);
		return;
	}
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::Whereabouts,
			.source = person,
			.subject = subject,
			.place = answer.place,
			.at = answer.at,
			.taken = work.now,
			.credibility = 70u,
			.officer = officer.id(),
		},
		PoliceLinkReason::About,
		0
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Alibi,
			.person = subject,
			.added = work.now,
		}
	);
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{} says {} was at {}",
			police_person_text(person),
			police_person_text(subject),
			impl_police_place_name(work, answer.place)
		)
	);
}

// notes who answered for their id, or who wouldn't, returns the person
static
auto impl_police_identified(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::IdAnswer const & answer
) -> u32
{
	// -- turned away, which is noted along with their looks
	if (!answer.record) {
		u32 const person = police_person_described(answer.looks, work.now);
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::IdRefused,
				.source = skPoliceNone,
				.subject = person,
				.place = std::nullopt,
				.at = work.now,
				.taken = work.now,
				.credibility = 100u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			skImplPoliceIdRefused
		);
		police_case_lead_add(
			policeCase,
			PoliceLead {
				.kind = PoliceLeadKind::Looks,
				.person = person,
				.added = work.now,
			}
		);
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format("{} won't show id", police_person_text(person))
		);
		return person;
	}

	// -- or known for certain from now on
	u32 const person = police_person_of_record(*answer.record, work.now);
	PolicePerson & known = police_person_mut(person);
	known.looks = answer.looks;
	known.looksConfidence = 100u; // seen face to face
	if (answer.record->home) { known.home = answer.record->home; }
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::IdChecked,
			.source = skPoliceNone,
			.subject = person,
			.place = answer.record->home,
			.at = work.now,
			.taken = work.now,
			.credibility = 100u,
			.officer = officer.id(),
		},
		PoliceLinkReason::About,
		0
	);
	if (answer.record->home && *answer.record->home == policeCase.place) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LivesAt,
				.from = { PoliceNodeKind::Person, person },
				.to = { PoliceNodeKind::Place, policeCase.place.id },
				.weight = 0,
			}
		);
	}
	return person;
}

// notes what a witness saw: the looks, a fact for the persona, apart from who
//   they think it was
static
auto impl_police_sighting(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const source,
	api::SightingAnswer const & answer
) -> void
{
	api::Description const & who = answer.who;
	u32 named = impl_police_described(who, work.now);
	if (named != skPoliceNone && police_person_resolve(named) == source) {
		named = skPoliceNone;
	}

	// -- being inside someone's home means something, inside a store little
	bool const inside = answer.inside && policeCase.home;
	u8 const sure = named == skPoliceNone ? u8 { 0u } : who.suspectedConfidence;
	i32 const weight = inside ? skImplPoliceSeenInside : skImplPoliceSeenNear;
	u32 const index = police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = (
				inside
				? PoliceStatementKind::SeenInside
				: PoliceStatementKind::SeenNear
			),
			.source = source,
			.subject = named,
			.place = policeCase.place,
			.at = answer.at,
			.taken = work.now,
			.credibility = 75u,
			.officer = officer.id(),
			.looks = who.looks,
			.looksConfidence = who.looksConfidence,
			.suspectedConfidence = sure,
			.faceSeen = who.faceSeen,
		},
		PoliceLinkReason::About,
		weight * sure / 100
	);
	if (who.looks.count() > 0u) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::About,
				.from = { PoliceNodeKind::Statement, index },
				.to = {
					PoliceNodeKind::Person,
					police_case_persona_person(policeCase),
				},
				.weight = 0,
			}
		);
	}
	if (named != skPoliceNone) {
		impl_police_person_leads(policeCase, named, work.now);
	}
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{} saw someone {}: {} details{}",
			police_person_text(source),
			inside ? "inside" : "about",
			who.looks.count(),
			(
				named == skPoliceNone
				? std::string {}
				: std::format(
					", thinks it was {} ({})",
					police_person_text(named),
					sure >= 50u ? "sure" : "not sure"
				)
			)
		)
	);
}

// asks the person whether it knows anyone who looks like the persona, once
//   the persona says enough to picture someone by
static
auto impl_police_looks_like(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person
) -> void
{
	csim::CharacterTraits const looks = policeCase.persona.looks();
	if (looks.count() < skImplPoliceLooksPicture) { return; }
	api::LooksLikeAnswer const answer = officer.askWhoLooksLike(seen, looks);
	if (answer.answered != api::Answered::Told) { return; }
	u32 const stand = police_case_persona_person(policeCase);
	for (api::Acquaintance const & known : answer.people) {
		u32 const named = police_person_of_name(known.name, work.now);
		u32 const resolved = police_person_resolve(named);
		if (resolved == police_person_resolve(person)) { continue; }
		PolicePerson & data = police_person_mut(resolved);
		if (data.officer) { continue; }
		data.looks.learn(known.looks);
		data.looksConfidence = std::max<u8>(
			data.looksConfidence,
			skImplPoliceLooksPictured
		);
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::Described,
				.source = person,
				.subject = resolved,
				.place = std::nullopt,
				.at = work.now,
				.taken = work.now,
				.credibility = 70u,
				.officer = officer.id(),
				.looks = known.looks,
				.looksConfidence = skImplPoliceLooksPictured,
			},
			PoliceLinkReason::About,
			0
		);
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LooksLike,
				.from = { PoliceNodeKind::Person, stand },
				.to = { PoliceNodeKind::Person, resolved },
				.weight = 0,
			}
		);
		impl_police_person_leads(policeCase, resolved, work.now);
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"{} says {} looks like who was seen",
				police_person_text(person),
				police_person_text(resolved)
			)
		);
	}
}

// asks the person about who is wanted for the other open cases, the ones
//   described best first, as officers do whoever they talk to
static
auto impl_police_wanted(
	ImplWork const & work,
	u32 const caseId,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person
) -> void
{
	std::vector<std::pair<u32, u32>> wanted {};
	for (PoliceCase const & other : impl_police().cases) {
		bool const open = (
			other.id != caseId
			&& (
				other.status == PoliceCaseStatus::Queued
				|| other.status == PoliceCaseStatus::Active
			)
		);
		if (!open) { continue; }
		u32 const traits = other.persona.looks().count();
		if (traits < skImplPoliceLooksPicture) { continue; }
		wanted.emplace_back(other.id, traits);
	}
	std::ranges::stable_sort(
		wanted,
		std::greater {},
		&std::pair<u32, u32>::second
	);
	usize const most = std::min(wanted.size(), skImplPoliceWantedMost);
	for (usize index = 0u; index < most; ++index) {
		impl_police_looks_like(
			work,
			police_case_mut(wanted[index].first),
			officer,
			seen,
			person
		);
	}
}

// asks the person whether it saw anyone around the scene then who looks like
//   the persona, and returns what it describes as a sighting if it did
static
auto impl_police_seen_like_scene(
	PoliceCase const & policeCase,
	api::Officer & officer,
	api::Seen const & seen
) -> std::optional<api::SightingAnswer>
{
	csim::CharacterTraits const looks = policeCase.persona.looks();
	if (looks.count() < skImplPoliceSceneLikeLeast) { return std::nullopt; }
	api::SeenLikeAnswer const like = officer.askSawSomeoneLike(
		seen,
		looks,
		policeCase.place,
		policeCase.happened
	);
	if (like.answered != api::Answered::Told) { return std::nullopt; }
	return api::SightingAnswer {
		.answered = api::Answered::Told,
		.who = {
			.looks = like.looks,
			.looksConfidence = like.confidence,
			.suspected = like.name,
			.suspectedConfidence = like.name ? skImplPoliceSceneLikeNamed : u8 {},
			.faceSeen = false,
		},
		.inside = false,
		.at = like.at,
	};
}

// talks to the person about the case, once it showed its id
static
auto impl_police_interview(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person
) -> void
{
	// -- what it saw
	api::SightingAnswer answer = (
		officer.askWhatSeen(seen, policeCase.place, policeCase.happened)
	);
	bool saw = (
		answer.answered == api::Answered::Told
		&& (answer.who.looks.count() > 0u || answer.who.suspected)
	);

	// -- or, when it has nothing to tell, whether it saw anyone like who
	//   others did
	if (!saw && answer.answered != api::Answered::Unable) {
		std::optional<api::SightingAnswer> const like = (
			impl_police_seen_like_scene(policeCase, officer, seen)
		);
		if (like) {
			answer = *like;
			saw = true;
		}
	}
	if (saw) {
		impl_police_sighting(work, policeCase, officer, person, answer);
	} else if (answer.answered != api::Answered::Unable) {
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::NothingSeen,
				.source = person,
				.subject = skPoliceNone,
				.place = policeCase.place,
				.at = policeCase.happened,
				.taken = work.now,
				.credibility = 100u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			0
		);
	}

	// -- who it knows that looks like who was seen, counting what it just said,
	//   and like who is wanted for other cases
	police_case_suspects_update(policeCase);
	impl_police_looks_like(work, policeCase, officer, seen, person);
	impl_police_wanted(work, policeCase.id, officer, seen, person);

	// -- and where it was, if it could be them
	police_case_suspects_update(policeCase);
	bool const suspect = (
		impl_police_viable(policeCase, person)
		&& !impl_police_alibi_asked(policeCase, person)
	);
	if (suspect) {
		impl_police_ask_alibi(work, policeCase, officer, seen, person);
	}
}

// holds whoever is seen running from the scene
static
auto impl_police_arrest(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen
) -> void
{
	std::optional<api::Record> const record = (
		officer.arrest(seen, policeCase.id)
	);
	if (!record) { return; }
	u32 const person = police_person_of_record(*record, work.now);
	police_person_mut(person).looks.learn(seen.looks);
	police_person_mut(person).looksConfidence = 100u;
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::Arrested,
			.source = skPoliceNone,
			.subject = person,
			.place = policeCase.place,
			.at = work.now,
			.taken = work.now,
			.credibility = 100u,
			.officer = officer.id(),
		},
		PoliceLinkReason::About,
		skImplPoliceArrested
	);
	impl_police_tally_arrest();
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"caught {} running from the scene",
			police_person_text(person)
		)
	);
}

// holds anyone in sight running away from something just called in
static
auto impl_police_runners(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer
) -> void
{
	bool const fresh = (
		policeCase.live && work.now - policeCase.happened <= skImplPoliceFresh
	);
	if (!fresh) { return; }
	for (api::Seen const & seen : officer.seen()) {
		bool const runs = (
			seen.demeanour == api::Demeanour::Fleeing
			&& seen.distance <= skImplPoliceCanvassRange
		);
		if (runs) {
			impl_police_arrest(work, policeCase, officer, seen);
			return;
		}
	}
}

// asks the person whether it saw someone looking like the subject at the
//   place around the time, and notes it if it did
// returns false when the subject's looks aren't known well enough to ask by
static
auto impl_police_ask_seen_like(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const person,
	u32 const subject,
	api::Place const place
) -> bool
{
	u32 const resolved = police_person_resolve(subject);
	PolicePerson const & about = police_people()[resolved];
	if (about.looks.count() < skImplPoliceSeenLikeShared) { return false; }
	api::SeenLikeAnswer const answer = officer.askSawSomeoneLike(
		seen,
		about.looks,
		place,
		policeCase.happened
	);
	if (answer.answered == api::Answered::Unable) { return true; }
	std::string const asker = police_person_text(person);
	std::string const name = police_person_text(resolved);
	if (answer.answered != api::Answered::Told) {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format("{} saw nobody like {} there", asker, name)
		);
		return true;
	}

	// -- someone else, if it knew them by another name or they don't fit
	bool const other = answer.name && about.name && *answer.name != *about.name;
	bool const fits = (
		!other
		&& answer.looks.agrees(about.looks)
		&& answer.looks.shared(about.looks) >= skImplPoliceSeenLikeShared
	);
	if (!fits) {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"{} saw someone there, but not like {}",
				asker,
				name
			)
		);
		return true;
	}
	bool const named = answer.name.has_value();
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::Whereabouts,
			.source = person,
			.subject = resolved,
			.place = place,
			.at = answer.at,
			.taken = work.now,
			.credibility = static_cast<u8>(
				named ? 70u : answer.confidence * 8u / 10u
			),
			.officer = officer.id(),
			.looks = answer.looks,
			.looksConfidence = answer.confidence,
		},
		PoliceLinkReason::About,
		0
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Alibi,
			.person = resolved,
			.added = work.now,
		}
	);
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{} saw {} there around then: {} details",
			asker,
			named ? name : std::format("someone like {}", name),
			answer.looks.count()
		)
	);
	return true;
}

// talks to the next person around the scene, nearest first
static
auto impl_police_canvass(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceOfficer & state,
	// whoever to ask about, rather than what they saw, and where they say
	//   they were
	u32 const about = skPoliceNone,
	std::optional<api::Place> const aboutPlace = std::nullopt
) -> void
{
	if (state.talkedCase != policeCase.id) {
		state.talkedCase = policeCase.id;
		state.talkedTo.clear();
		state.turnedAway.clear();
	}
	std::vector<api::Seen> around {};
	for (api::Seen const & seen : officer.seen()) {
		if (seen.inside || seen.distance <= skImplPoliceCanvassReach) {
			around.emplace_back(seen);
		}
	}
	// -- passers-by first, as they are about to go, then anyone standing
	//   about, then anyone inside; nearest first among them
	auto const order = [](api::Seen const & seen) {
		u32 const kind = seen.inside ? 2u : (seen.moving ? 0u : 1u);
		return std::pair { kind, seen.distance };
	};
	std::ranges::stable_sort(around, std::less {}, order);
	for (api::Seen const & seen : around) {
		// -- anyone who already turned the officer away, by the look of them
		bool const turnedAway = std::ranges::any_of(
			state.turnedAway,
			[&](csim::CharacterTraits const & looks) {
				return (
					looks.agrees(seen.looks)
					&& looks.shared(seen.looks) == seen.looks.count()
				);
			}
		);
		if (turnedAway) { continue; }

		// -- someone further off is walked up to first
		bool const close = (
			seen.inside || seen.distance <= skImplPoliceCanvassRange
		);
		bool const known = seen.looks.count() > 0u;
		state.idleTurns = 0u;
		if (!close) {
			bool const same = (
				state.approaching.agrees(seen.looks)
				&& state.approaching.shared(seen.looks) == seen.looks.count()
			);
			state.approachTurns = same ? state.approachTurns + 1u : 1u;
			state.approaching = seen.looks;
			if (state.approachTurns > skImplPoliceApproachTurns && known) {
				// -- can't catch up with them, so on to someone else
				state.turnedAway.emplace_back(seen.looks);
				state.approachTurns = 0u;
				continue;
			}
			officer.approach(seen);
			return;
		}
		state.approachTurns = 0u;
		api::IdAnswer const answer = officer.askId(seen);
		if (answer.answered == api::Answered::Unable) { continue; }
		if (known) { state.turnedAway.emplace_back(seen.looks); }
		if (answer.record) {
			if (std::ranges::contains(state.talkedTo, answer.record->id)) {
				continue;
			}
			state.talkedTo.emplace_back(answer.record->id);
		} else {
			state.turnedAway.emplace_back(answer.looks);
		}
		u32 const person = (
			impl_police_identified(work, policeCase, officer, answer)
		);

		// -- someone who won't show their id is still asked what they saw,
		//   going down by their looks
		if (about == skPoliceNone) {
			impl_police_interview(work, policeCase, officer, seen, person);
			return;
		}
		if (!answer.record) { return; }
		bool const self = (
			police_person_resolve(person) == police_person_resolve(about)
		);
		if (self) { return; }
		bool const described = (
			aboutPlace
			&& impl_police_ask_seen_like(
				work,
				policeCase,
				officer,
				seen,
				person,
				about,
				*aboutPlace
			)
		);
		if (!described) {
			impl_police_ask_about(work, policeCase, officer, seen, person, about);
		}
		return;
	}
	// -- nobody left to talk to, so a look all around, and in time on
	state.idleTurns += 1u;
	officer.lookAround();
	if (state.idleTurns >= skImplPoliceIdleTurns) {
		state.busyUntil = std::min(state.busyUntil, work.now);
	}
}

// knocks next door to the scene, and asks whoever answers what they saw,
//   shown their id or not
// returns true once anyone answered
static
auto impl_police_knock_next_door(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer
) -> bool
{
	std::vector<api::Seen> const answered = officer.knock();
	for (api::Seen const & seen : answered) {
		api::IdAnswer const answer = officer.askId(seen);
		if (answer.answered == api::Answered::Unable) { continue; }
		u32 const person = (
			impl_police_identified(work, policeCase, officer, answer)
		);
		impl_police_interview(work, policeCase, officer, seen, person);
	}
	return !answered.empty();
}

// knocks at the person's home, and talks to them if they come to the door
// returns true once it did
static
auto impl_police_visit(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceLead const & lead
) -> bool
{
	PolicePerson const & visited = (
		police_people()[police_person_resolve(lead.person)]
	);
	if (!visited.id) { return false; }
	for (api::Seen const & seen : officer.knock()) {
		api::IdAnswer const answer = officer.askId(seen);
		if (!answer.record || answer.record->id != *visited.id) { continue; }
		u32 const person = (
			impl_police_identified(work, policeCase, officer, answer)
		);
		if (lead.kind == PoliceLeadKind::Visit) {
			impl_police_interview(work, policeCase, officer, seen, person);
		} else {
			impl_police_ask_about(
				work,
				policeCase,
				officer,
				seen,
				person,
				lead.subject
			);
		}
		return true;
	}
	return false;
}

// -----------------------------------------------------------------------------
// -- the records line
// -----------------------------------------------------------------------------

// asks city hall, noting what for so the answer can be put to use
static
auto impl_police_ask(
	PoliceCase const & policeCase,
	api::Officer & officer,
	api::RecordsQuery const & query,
	ImplPoliceWaitKind const kind,
	u32 const person,
	csim::CharacterTraits const & looks = {}
) -> void
{
	u32 const ticket = officer.recordsAsk(query);
	impl_police().waits.emplace_back(
		ImplPoliceWait {
			.ticket = ticket,
			.caseId = policeCase.id,
			.kind = kind,
			.person = person,
			.looks = looks,
		}
	);
}

// notes what a record says of where someone lives and works
static
auto impl_police_recorded(
	api::Record const & record,
	csim::CalendarTimestamp const now
) -> u32
{
	u32 const person = police_person_of_record(record, now);
	PolicePerson & known = police_person_mut(person);
	if (record.home) { known.home = record.home; }
	if (record.workplace) { known.workplace = record.workplace; }
	if (record.workArea) { known.workArea = record.workArea; }
	return person;
}

// puts what city hall answered to use, on the case it was asked for
static
auto impl_police_records(
	ImplWork const & work,
	api::RecordsAnswer const & answer
) -> void
{
	std::vector<ImplPoliceWait> & waits = impl_police().waits;
	auto const found = std::ranges::find(
		waits,
		answer.ticket,
		&ImplPoliceWait::ticket
	);
	if (found == waits.end()) { return; }
	ImplPoliceWait const wait = *found;
	waits.erase(found);
	if (wait.caseId >= police_cases().size()) { return; }
	PoliceCase & policeCase = police_case_mut(wait.caseId);
	policeCase.progressed = work.now;
	auto const belong = [&](PoliceLinkReason const reason) {
		for (api::Record const & record : answer.records) {
			u32 const person = impl_police_recorded(record, work.now);
			police_case_link_add(
				policeCase,
				PoliceLink {
					.reason = reason,
					.from = { PoliceNodeKind::Person, person },
					.to = { PoliceNodeKind::Place, policeCase.place.id },
					.weight = 0,
				}
			);
		}
	};
	switch (wait.kind) {
		case ImplPoliceWaitKind::SceneResidents:
			belong(PoliceLinkReason::LivesAt);
			police_case_note(
				policeCase,
				work.now,
				std::nullopt,
				std::format(
					"city hall: {} live at the scene",
					answer.records.size()
				)
			);
			return;
		case ImplPoliceWaitKind::SceneStaff:
			belong(PoliceLinkReason::WorksAt);
			police_case_note(
				policeCase,
				work.now,
				std::nullopt,
				std::format(
					"city hall: {} work at the scene",
					answer.records.size()
				)
			);
			return;
		case ImplPoliceWaitKind::Person: {
			if (answer.records.empty()) {
				police_case_note(
					policeCase,
					work.now,
					std::nullopt,
					std::format(
						"city hall has nobody called {}",
						police_person_text(wait.person)
					)
				);
				return;
			}
			u32 const person = impl_police_recorded(answer.records[0], work.now);
			police_person_merge(person, wait.person);
			u32 const resolved = police_person_resolve(person);
			PolicePerson const & known = police_people()[resolved];
			(void)police_case_statement_add(
				policeCase,
				PoliceStatement {
					.kind = PoliceStatementKind::Records,
					.source = skPoliceNone,
					.subject = resolved,
					.place = known.home,
					.at = work.now,
					.taken = work.now,
					.credibility = 100u,
				},
				PoliceLinkReason::About,
				0
			);
			impl_police_person_leads(policeCase, resolved, work.now);
			police_case_note(
				policeCase,
				work.now,
				std::nullopt,
				std::format(
					"city hall: {} lives at {}",
					police_person_text(resolved),
					impl_police_place_name(work, known.home)
				)
			);
			return;
		}
		case ImplPoliceWaitKind::AlibiResidents:
			for (api::Record const & record : answer.records) {
				u32 const resident = impl_police_recorded(record, work.now);
				if (resident == police_person_resolve(wait.person)) { continue; }
				police_case_lead_add(
					policeCase,
					PoliceLead {
						.kind = PoliceLeadKind::AskAbout,
						.person = resident,
						.subject = police_person_resolve(wait.person),
						.added = work.now,
					}
				);
				break;
			}
			return;
		case ImplPoliceWaitKind::Acquaintance: {
			if (answer.records.empty()) { return; }
			u32 const person = impl_police_recorded(answer.records[0], work.now);
			PolicePerson & known = police_person_mut(person);
			known.looks.learn(wait.looks);
			known.looksConfidence = std::max<u8>(known.looksConfidence, 60u);
			police_case_link_add(
				policeCase,
				PoliceLink {
					.reason = PoliceLinkReason::LooksLike,
					.from = {
						PoliceNodeKind::Person,
						police_case_persona_person(policeCase),
					},
					.to = { PoliceNodeKind::Person, person },
					.weight = 0,
				}
			);
			impl_police_person_leads(policeCase, person, work.now);
			return;
		}
	}
}

// -----------------------------------------------------------------------------
// -- desk work
// -----------------------------------------------------------------------------

// asks city hall who lives or works at the scene
static
auto impl_police_desk_residents(
	PoliceCase & policeCase,
	api::Officer & officer
) -> void
{
	impl_police_ask(
		policeCase,
		officer,
		api::RecordsQuery {
			.kind = api::RecordsQueryKind::Residents,
			.place = policeCase.place,
		},
		ImplPoliceWaitKind::SceneResidents,
		skPoliceNone
	);
	if (policeCase.home) { return; }
	impl_police_ask(
		policeCase,
		officer,
		api::RecordsQuery {
			.kind = api::RecordsQueryKind::Staff,
			.place = policeCase.place,
		},
		ImplPoliceWaitKind::SceneStaff,
		skPoliceNone
	);
}

// asks city hall who has the name, and where they live and work
static
auto impl_police_desk_records(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const index
) -> void
{
	u32 const resolved = police_person_resolve(index);
	PolicePerson const person = police_people()[resolved];
	if (person.id || !person.name) {
		impl_police_person_leads(policeCase, resolved, work.now);
		return;
	}
	impl_police_ask(
		policeCase,
		officer,
		api::RecordsQuery {
			.kind = api::RecordsQueryKind::Person,
			.name = person.name,
		},
		ImplPoliceWaitKind::Person,
		resolved
	);
}

// finds who fits the persona, among those already known and those any
//   officer knows by face
// returns false when nobody does yet, to try again later
static
auto impl_police_desk_looks(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer
) -> bool
{
	police_case_suspects_update(policeCase);
	PolicePersona const & persona = policeCase.persona;
	if (persona.sightings == 0u) { return true; }
	u32 const stand = police_case_persona_person(policeCase);

	// -- on file
	u32 found = 0u;
	srat::slice<PolicePerson const> const people = police_people();
	for (u32 index = 0u; index < people.size(); ++index) {
		PolicePerson const & person = people[index];
		bool const skip = (
			person.sameAs != skPoliceNone
			|| person.officer
			|| person.persona
			|| person.looks.count() == 0u
			|| impl_police_belongs_there(policeCase, index)
		);
		if (skip) { continue; }
		PolicePersonaFit const fit = police_persona_fit(persona, person.looks);
		if (fit.clashes || fit.fit < 80u || fit.coverage < 60u) { continue; }
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LooksLike,
				.from = { PoliceNodeKind::Person, stand },
				.to = { PoliceNodeKind::Person, index },
				.weight = 0,
			}
		);
		impl_police_person_leads(policeCase, index, work.now);
		found += 1u;
	}

	// -- and anyone an officer knows by face, looked up at city hall
	u32 asked = 0u;
	csim::CharacterTraits const looks = persona.looks();
	for (api::Officer * const each : work.officers) {
		for (api::Acquaintance const & known : each->acquaintances(looks)) {
			PolicePersonaFit const fit = police_persona_fit(persona, known.looks);
			if (fit.clashes || fit.fit < 80u) { continue; }
			u32 const person = police_person_of_name(known.name, work.now);
			if (police_people()[police_person_resolve(person)].officer) {
				continue;
			}
			impl_police_ask(
				policeCase,
				officer,
				api::RecordsQuery {
					.kind = api::RecordsQueryKind::Person,
					.name = known.name,
				},
				ImplPoliceWaitKind::Acquaintance,
				person,
				known.looks
			);
			asked += 1u;
		}
	}
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"the persona fits {} on file, and {} we know of",
			found,
			asked
		)
	);
	return found + asked > 0u;
}

// returns the next time of day the same as then, a little before, when the
//   same people are likeliest to be about again
static
auto impl_police_same_time(
	csim::CalendarTimestamp const now,
	csim::CalendarTimestamp const then
) -> csim::CalendarTimestamp
{
	u64 const day = csim::calendar_days(1u).ticks;
	u64 const early = skImplPoliceSameTimeEarly.ticks;
	u64 const want = (then.tick + day - early % day) % day;
	u64 const wait = (want + day - now.tick % day) % day;
	return csim::CalendarTimestamp { now.tick + wait };
}

// weighs where the person says it was against what others say, and asks who
//   lives there, to ask them
static
auto impl_police_desk_alibi(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const index
) -> void
{
	u32 const resolved = police_person_resolve(index);
	std::vector<PoliceStatement> const statements = policeCase.statements;
	auto const about = [&](PoliceStatement const & statement) {
		return (
			statement.subject != skPoliceNone
			&& police_person_resolve(statement.subject) == resolved
		);
	};
	auto const near = [](
		csim::CalendarTimestamp const a,
		csim::CalendarTimestamp const b
	) {
		return (a > b ? a - b : b - a) <= skImplPoliceAlibiWindow;
	};
	u32 contradicted = 0u;
	u32 corroborated = 0u;
	for (u32 alibi = 0u; alibi < statements.size(); ++alibi) {
		PoliceStatement const & claim = statements[alibi];
		bool const own = (
			claim.kind == PoliceStatementKind::Alibi
			&& about(claim)
			&& claim.place
		);
		if (!own) { continue; }
		for (u32 other = 0u; other < statements.size(); ++other) {
			PoliceStatement const & said = statements[other];
			if (other == alibi || !about(said) || !said.place) { continue; }
			if (said.source == claim.source) { continue; }
			bool const places = (
				said.kind == PoliceStatementKind::SeenInside
				|| said.kind == PoliceStatementKind::SeenNear
				|| said.kind == PoliceStatementKind::Whereabouts
				|| said.kind == PoliceStatementKind::Arrested
			);
			if (!places || !near(said.at, claim.at)) { continue; }
			bool const agrees = *said.place == *claim.place;
			police_case_link_add(
				policeCase,
				PoliceLink {
					.reason = (
						agrees
						? PoliceLinkReason::Corroborates
						: PoliceLinkReason::Contradicts
					),
					.from = { PoliceNodeKind::Statement, other },
					.to = { PoliceNodeKind::Person, resolved },
					.weight = (
						agrees ? skImplPoliceCorroborated : skImplPoliceContradicted
					),
				}
			);
			(agrees ? corroborated : contradicted) += 1u;
		}

		// -- whoever lives where it says it was would know, or anyone about
		//   somewhere open to all
		if (work.station.placeKind(*claim.place) == api::PlaceKind::Home) {
			impl_police_ask(
				policeCase,
				officer,
				api::RecordsQuery {
					.kind = api::RecordsQueryKind::Residents,
					.place = claim.place,
				},
				ImplPoliceWaitKind::AlibiResidents,
				resolved
			);
		} else {
			police_case_lead_add(
				policeCase,
				PoliceLead {
					.kind = PoliceLeadKind::AlibiPlace,
					.person = resolved,
					.place = claim.place,
					.added = impl_police_same_time(work.now, claim.at),
				}
			);
		}
	}
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{}'s alibi: {} against it, {} for it",
			police_person_text(resolved),
			contradicted,
			corroborated
		)
	);
}

// looks for the person in other cases
static
auto impl_police_desk_other_cases(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const index
) -> void
{
	u32 const resolved = police_person_resolve(index);
	u32 found = 0u;
	for (PoliceCase const & other : police_cases()) {
		if (other.id == policeCase.id) { continue; }
		bool const suspected = std::ranges::any_of(
			other.suspects,
			[&](PoliceSuspect const & suspect) {
				return police_person_resolve(suspect.person) == resolved;
			}
		);
		bool const convicted = (
			other.status == PoliceCaseStatus::Guilty
			&& other.accused != skPoliceNone
			&& police_person_resolve(other.accused) == resolved
		);
		if (!suspected && !convicted) { continue; }
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::OtherCase,
				.from = { PoliceNodeKind::Place, other.place.id },
				.to = { PoliceNodeKind::Person, resolved },
				.weight = (
					convicted ? skImplPoliceOtherCase * 2 : skImplPoliceOtherCase
				),
			}
		);
		found += 1u;
	}
	impl_police_radio(
		work,
		policeCase,
		&officer,
		std::format(
			"{} comes up in {} other cases",
			police_person_text(resolved),
			found
		)
	);
}

// finishes desk work on the lead
// returns false when it is to be tried again later
static
auto impl_police_desk_resolve(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceLead const & lead
) -> bool
{
	switch (lead.kind) {
		case PoliceLeadKind::Residents:
			impl_police_desk_residents(policeCase, officer);
			return true;
		case PoliceLeadKind::Records:
			impl_police_desk_records(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::Looks:
			return impl_police_desk_looks(work, policeCase, officer);
		case PoliceLeadKind::Alibi:
			impl_police_desk_alibi(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::OtherCases:
			impl_police_desk_other_cases(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::Canvass:
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
		case PoliceLeadKind::Family:
		case PoliceLeadKind::Colleagues:
		case PoliceLeadKind::AlibiPlace:
		case PoliceLeadKind::Neighbours:
		case PoliceLeadKind::Count:
			break;
	}
	return true;
}

// -----------------------------------------------------------------------------
// -- asking about someone
// -----------------------------------------------------------------------------

// asks someone what the subject looks like, who they are close to, and where
//   they were at the time
// returns true if they had anything to say
static
auto impl_police_ask_around(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	api::Seen const & seen,
	u32 const subject
) -> bool
{
	u32 const resolved = police_person_resolve(subject);
	PolicePerson const about = police_people()[resolved];
	if (!about.name) { return false; }
	csim::CharacterName const name = *about.name;
	bool said = false;

	// -- what they look like
	api::DescribeAnswer const looks = officer.askDescribe(seen, name);
	if (looks.answered == api::Answered::Unable) { return false; }
	if (looks.answered == api::Answered::Told && looks.looks.count() > 0u) {
		PolicePerson & known = police_person_mut(resolved);
		known.looks.learn(looks.looks);
		u8 const sure = static_cast<u8>(looks.confidence * 8u / 10u);
		known.looksConfidence = std::max(known.looksConfidence, sure);
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::Described,
				.source = skPoliceNone,
				.subject = resolved,
				.place = std::nullopt,
				.at = work.now,
				.taken = work.now,
				.credibility = 70u,
				.officer = officer.id(),
				.looks = looks.looks,
				.looksConfidence = looks.confidence,
			},
			PoliceLinkReason::About,
			0
		);
		said = true;
	}

	// -- who they are close to, to ask in turn
	api::RelativesAnswer const close = officer.askRelatives(seen, name);
	u32 friends = 0u;
	if (close.answered == api::Answered::Told) {
		for (api::Relative const & relative : close.relatives) {
			if (relative.relation == api::Relation::Family) { continue; }
			u32 const other = police_person_of_name(relative.name, work.now);
			if (police_person_resolve(other) == resolved) { continue; }
			police_case_lead_add(
				policeCase,
				PoliceLead {
					.kind = PoliceLeadKind::Records,
					.person = other,
					.added = work.now,
				}
			);
			police_case_lead_add(
				policeCase,
				PoliceLead {
					.kind = PoliceLeadKind::AskAbout,
					.person = other,
					.subject = resolved,
					.added = work.now,
				}
			);
			friends += 1u;
			if (friends >= 2u) { break; }
		}
		if (!close.relatives.empty()) {
			(void)police_case_statement_add(
				policeCase,
				PoliceStatement {
					.kind = PoliceStatementKind::Relations,
					.source = skPoliceNone,
					.subject = resolved,
					.place = std::nullopt,
					.at = work.now,
					.taken = work.now,
					.credibility = 70u,
					.officer = officer.id(),
				},
				PoliceLinkReason::About,
				0
			);
			said = true;
		}
	}

	// -- and where they were
	api::WhereaboutsAnswer const where = (
		officer.askWhereabouts(seen, name, policeCase.happened)
	);
	if (where.answered == api::Answered::Told && where.place) {
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = PoliceStatementKind::Whereabouts,
				.source = skPoliceNone,
				.subject = resolved,
				.place = where.place,
				.at = where.at,
				.taken = work.now,
				.credibility = 70u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			0
		);
		police_case_lead_add(
			policeCase,
			PoliceLead {
				.kind = PoliceLeadKind::Alibi,
				.person = resolved,
				.added = work.now,
			}
		);
		said = true;
	}
	if (said) {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"asked about {}: {} details, {} friends{}",
				police_person_text(resolved),
				looks.looks.count(),
				friends,
				(
					where.place
					? std::format(
						", was at {}",
						impl_police_place_name(work, where.place)
					)
					: std::string {}
				)
			)
		);
	}
	return said;
}

// knocks at the subject's home and asks whoever answers about them, or
//   talks to them if they come to the door themselves
// returns true once anyone was asked
static
auto impl_police_family(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const subject
) -> bool
{
	PolicePerson const & about = police_people()[police_person_resolve(subject)];
	bool asked = false;
	for (api::Seen const & seen : officer.knock()) {
		api::IdAnswer const answer = officer.askId(seen);
		bool const them = (
			answer.record && about.id && answer.record->id == *about.id
		);
		if (them) {
			u32 const person = (
				impl_police_identified(work, policeCase, officer, answer)
			);
			if (!impl_police_alibi_asked(policeCase, person)) {
				impl_police_ask_alibi(work, policeCase, officer, seen, person);
			}
			asked = true;
			continue;
		}
		asked = (
			impl_police_ask_around(work, policeCase, officer, seen, subject)
			|| asked
		);
	}
	return asked;
}

// asks whoever is about the subject's work about them
// returns true once anyone was asked
static
auto impl_police_colleagues(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	u32 const subject
) -> bool
{
	std::vector<api::Seen> around {};
	for (api::Seen const & seen : officer.seen()) {
		if (seen.distance <= skImplPoliceCanvassRange) {
			around.emplace_back(seen);
		}
	}
	std::ranges::stable_sort(around, std::less {}, &api::Seen::distance);
	u32 asked = 0u;
	for (api::Seen const & seen : around) {
		if (impl_police_ask_around(work, policeCase, officer, seen, subject)) {
			asked += 1u;
		}
		if (asked >= 2u) { break; }
	}
	return asked > 0u;
}

// -----------------------------------------------------------------------------
// -- officer work
// -----------------------------------------------------------------------------

// puts the lead back to try later, unless it was tried enough
static
auto impl_police_lead_retry(
	ImplWork const & work,
	PoliceCase & policeCase,
	PoliceLead lead
) -> void
{
	lead.tries += 1u;
	if (lead.tries >= skImplPoliceTries) { return; }
	lead.added = work.now + skImplPoliceRetry;
	policeCase.leads.emplace_back(lead);
}

// returns where the officer has to be for the lead, nothing for the station,
//   or false when it can't be worked yet
static
auto impl_police_lead_place(
	PoliceCase const & policeCase,
	PoliceLead const & lead
) -> std::optional<std::optional<api::Place>>
{
	if (police_lead_desk(lead.kind)) {
		return std::optional<api::Place> {};
	}
	if (lead.kind == PoliceLeadKind::Canvass) {
		return std::optional { lead.place.value_or(policeCase.place) };
	}
	if (
		lead.kind == PoliceLeadKind::AlibiPlace
		|| lead.kind == PoliceLeadKind::Neighbours
	) {
		if (!lead.place) { return std::nullopt; }
		return std::optional { *lead.place };
	}
	PolicePerson const & person = (
		police_people()[police_person_resolve(lead.person)]
	);
	if (lead.kind == PoliceLeadKind::Colleagues) {
		if (!person.workplace || !person.workArea) { return std::nullopt; }
		return std::optional { *person.workplace };
	}
	if (!person.home || !person.id) { return std::nullopt; }
	return std::optional { *person.home };
}

// returns who a lead is spent on: who it is about, or else who it goes to
static
auto impl_police_lead_target(PoliceLead const & lead) -> u32
{
	u32 const target = (
		lead.subject != skPoliceNone ? lead.subject : lead.person
	);
	return target == skPoliceNone ? target : police_person_resolve(target);
}

// gives the officer the next lead it can work, if any, and counts it against
//   whoever it is spent on
static
auto impl_police_lead_take(
	ImplWork const & work,
	PoliceCase & policeCase,
	PoliceOfficer & state
) -> bool
{
	auto const it = std::ranges::find_if(
		policeCase.leads,
		[&](PoliceLead const & lead) {
			return (
				lead.added <= work.now
				&& police_lead_desk(lead.kind) == state.desk
				&& impl_police_lead_place(policeCase, lead)
			);
		}
	);
	if (it == policeCase.leads.end()) { return false; }
	state.lead = *it;
	state.headed = *impl_police_lead_place(policeCase, *it);
	state.headedArea.reset();
	state.idleTurns = 0u;
	if (it->kind == PoliceLeadKind::AlibiPlace) {
		// -- anyone there may be asked, whoever they were asked about before
		state.talkedTo.clear();
		state.turnedAway.clear();
	}
	if (it->kind == PoliceLeadKind::Colleagues) {
		state.headedArea = police_people()[police_person_resolve(it->person)]
			.workArea;
	}
	u32 const target = impl_police_lead_target(*it);
	if (target != skPoliceNone) {
		auto spent = std::ranges::find(
			policeCase.effort,
			target,
			&std::pair<u32, u32>::first
		);
		if (spent == policeCase.effort.end()) {
			policeCase.effort.emplace_back(target, 0u);
			spent = policeCase.effort.end() - 1;
		}
		spent->second += 1u;
	}
	policeCase.leadsDone.emplace_back(*it);
	policeCase.leads.erase(it);
	state.stage = PoliceOfficerStage::Going;
	state.since = work.now;
	return true;
}

// returns how long the lead is worked for at the most, once there
static
auto impl_police_lead_length(
	PoliceLeadKind const kind
) -> csim::CalendarDuration
{
	switch (kind) {
		case PoliceLeadKind::Canvass: return skImplPoliceCanvass;
		case PoliceLeadKind::AlibiPlace: return skImplPoliceAlibiAsking;
		case PoliceLeadKind::Neighbours:
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
		case PoliceLeadKind::Family:
		case PoliceLeadKind::Colleagues:
			return skImplPoliceDoorPatience;
		case PoliceLeadKind::Residents:
		case PoliceLeadKind::Records:
		case PoliceLeadKind::Looks:
		case PoliceLeadKind::Alibi:
		case PoliceLeadKind::OtherCases:
		case PoliceLeadKind::Count:
			break;
	}
	return skImplPoliceDeskWork;
}

// sends the officer where it is headed, the area of it if there is one, and
//   returns true once there
static
auto impl_police_go(
	api::Officer & officer,
	std::optional<api::Place> const headed,
	std::optional<api::Area> const area = std::nullopt
) -> bool
{
	if (area) {
		if (officer.inArea(*area)) { return true; }
		officer.goToArea(*area);
		return false;
	}
	if (!headed) {
		if (officer.atStation()) { return true; }
		officer.goToStation();
		return false;
	}
	if (officer.here() == headed) { return true; }
	officer.goTo(*headed);
	return false;
}

// works the lead once the officer is there
// returns true once it is done with it
static
auto impl_police_lead_work(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceOfficer & state
) -> bool
{
	PoliceLead const lead = *state.lead;
	bool const turn = (
		(work.now - state.since).ticks % skImplPoliceTalkTicks == 0u
	);
	auto const nobody = [&]() {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"nobody to ask about {}",
				police_person_text(impl_police_lead_target(lead))
			)
		);
		impl_police_lead_retry(work, policeCase, lead);
	};
	switch (lead.kind) {
		// -- talks to whoever is around, one at a time
		case PoliceLeadKind::Canvass: {
			impl_police_runners(work, policeCase, officer);
			if (turn) { impl_police_canvass(work, policeCase, officer, state); }
			if (work.now < state.busyUntil) { return false; }

			// -- done around the scene, then next door to it
			std::vector<api::Place> const next = (
				policeCase.home
				? work.station.neighbours(policeCase.place)
				: std::vector<api::Place> {}
			);
			for (api::Place const door : next) {
				police_case_lead_add(
					policeCase,
					PoliceLead {
						.kind = PoliceLeadKind::Neighbours,
						.place = door,
						.added = work.now,
					}
				);
			}
			return true;
		}

		// -- knocks now and then, until someone comes to the door, and asks
		//   them what they saw
		case PoliceLeadKind::Neighbours: {
			bool const answered = (
				turn && impl_police_knock_next_door(work, policeCase, officer)
			);
			return answered || work.now >= state.busyUntil;
		}

		// -- asks whoever is around where the person says it was
		case PoliceLeadKind::AlibiPlace:
			if (turn) {
				impl_police_canvass(
					work,
					policeCase,
					officer,
					state,
					lead.person,
					lead.place
				);
			}
			return work.now >= state.busyUntil;

		// -- knocks now and then, until someone comes to the door
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout: {
			if (turn && impl_police_visit(work, policeCase, officer, lead)) {
				return true;
			}
			if (work.now < state.busyUntil) { return false; }
			nobody();
			return true;
		}

		// -- asks the family at home, or colleagues at work
		case PoliceLeadKind::Family: {
			bool const asked = (
				turn && impl_police_family(work, policeCase, officer, lead.person)
			);
			if (asked) { return true; }
			if (work.now < state.busyUntil) { return false; }
			nobody();
			return true;
		}
		case PoliceLeadKind::Colleagues: {
			bool const asked = (
				turn
				&& impl_police_colleagues(work, policeCase, officer, lead.person)
			);
			if (asked) { return true; }
			if (work.now < state.busyUntil) { return false; }
			nobody();
			return true;
		}

		// -- desk work, done once the time is up
		case PoliceLeadKind::Residents:
		case PoliceLeadKind::Records:
		case PoliceLeadKind::Looks:
		case PoliceLeadKind::Alibi:
		case PoliceLeadKind::OtherCases: {
			if (work.now < state.busyUntil) { return false; }
			if (!impl_police_desk_resolve(work, policeCase, officer, lead)) {
				impl_police_lead_retry(work, policeCase, lead);
			}
			return true;
		}
		case PoliceLeadKind::Count: break;
	}
	return true;
}

// moves the officer through its work on the case
static
auto impl_police_officer_update(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceOfficer & state
) -> void
{
	using Stage = PoliceOfficerStage;

	// -- something new to do, when free
	bool const free = (
		state.stage == Stage::Station || state.stage == Stage::Returning
	);
	if (free && !impl_police_lead_take(work, policeCase, state)) {
		if (state.stage == Stage::Returning && impl_police_go(officer, {})) {
			state.stage = Stage::Station;
		}
		return;
	}

	// -- on the way
	if (state.stage == Stage::Going) {
		if (!impl_police_go(officer, state.headed, state.headedArea)) {
			if (work.now - state.since >= skImplPoliceTravelMost) {
				impl_police_lead_retry(work, policeCase, *state.lead);
				state.lead.reset();
				state.stage = Stage::Returning;
				return;
			}
			if (state.lead->kind == PoliceLeadKind::Canvass) {
				impl_police_runners(work, policeCase, officer);
			}
			return;
		}
		state.stage = Stage::Working;
		state.since = work.now;
		state.busyUntil = work.now + impl_police_lead_length(state.lead->kind);
	}

	// -- there, until done
	if (state.stage != Stage::Working) { return; }
	(void)impl_police_go(officer, state.headed, state.headedArea);
	if (!impl_police_lead_work(work, policeCase, officer, state)) { return; }
	state.lead.reset();
	if (officer.atStation()) {
		state.stage = Stage::Station;
		return;
	}
	state.stage = Stage::Returning;
	if (state.desk) {
		impl_police_radio(
			work,
			policeCase,
			&officer,
			"heading back to the station"
		);
	}
}

// takes the officer off whatever it was doing
static
auto impl_police_officer_release(
	PoliceCase * const policeCase,
	PoliceOfficer & state,
	PoliceOfficerStage const stage
) -> void
{
	if (state.lead && policeCase) {
		std::erase_if(
			policeCase->leadsDone,
			[&](PoliceLead const & lead) {
				return (
					lead.kind == state.lead->kind
					&& lead.person == state.lead->person
					&& lead.subject == state.lead->subject
					&& lead.place == state.lead->place
				);
			}
		);
		policeCase->leads.emplace_back(*state.lead);
	}
	state.lead.reset();
	state.stage = stage;
}

// returns the pair's two officers, field first
static
auto impl_police_pair(u32 const pair) -> std::vector<PoliceOfficer *>
{
	std::vector<PoliceOfficer *> found {};
	for (PoliceOfficer & officer : impl_police().officers) {
		if (officer.pair == pair) { found.emplace_back(&officer); }
	}
	std::ranges::stable_sort(found, std::less {}, &PoliceOfficer::desk);
	return found;
}

// returns the pair's officer who says what the pair decides, its desk partner
static
auto impl_police_speaker(
	ImplWork const & work,
	u32 const pair
) -> api::Officer *
{
	for (PoliceOfficer * const each : impl_police_pair(pair)) {
		if (each->desk) { return work.officer(each->id); }
	}
	return nullptr;
}

// gives the pair the case, sending both out to the scene
static
auto impl_police_assign(
	ImplWork const & work,
	u32 const pair,
	PoliceCase & policeCase
) -> void
{
	impl_police().pairCases[pair] = policeCase.id;
	policeCase.pair = pair;
	policeCase.status = PoliceCaseStatus::Active;

	// -- both look around the scene at first, if it wasn't yet
	auto const canvass = std::ranges::find(
		policeCase.leads,
		PoliceLeadKind::Canvass,
		&PoliceLead::kind
	);
	if (canvass != policeCase.leads.end()) {
		PoliceLead const lead = *canvass;
		policeCase.leads.erase(canvass);
		policeCase.leadsDone.emplace_back(lead);
		for (PoliceOfficer * const state : impl_police_pair(pair)) {
			state->lead = lead;
			state->headed = lead.place.value_or(policeCase.place);
			state->stage = PoliceOfficerStage::Going;
			state->since = work.now;
		}
	}
	impl_police_radio(
		work,
		policeCase,
		impl_police_speaker(work, pair),
		std::format(
			"taking the {} at {}",
			policeCase.live ? "call" : "report",
			work.station.placeName(policeCase.place)
		)
	);
}

// puts the case back in the queue, taken off its pair
static
auto impl_police_unassign(
	PoliceCase & policeCase,
	PoliceOfficerStage const stage
) -> void
{
	if (policeCase.pair == skPoliceNone) { return; }
	for (PoliceOfficer * const state : impl_police_pair(policeCase.pair)) {
		impl_police_officer_release(&policeCase, *state, stage);
	}
	impl_police().pairCases[policeCase.pair] = skPoliceNone;
	policeCase.pair = skPoliceNone;
	if (policeCase.status == PoliceCaseStatus::Active) {
		policeCase.status = PoliceCaseStatus::Queued;
	}
}

// returns true if both of the pair are on shift and about
static
auto impl_police_pair_on(ImplWork const & work, u32 const pair) -> bool
{
	std::vector<PoliceOfficer *> const officers = impl_police_pair(pair);
	if (officers.size() < 2u) { return false; }
	for (PoliceOfficer const * const state : officers) {
		api::Officer const * const officer = work.officer(state->id);
		if (!officer || !officer->onShift()) { return false; }
	}
	return true;
}

// hands queued cases to free pairs, calls in progress first, taking a pair off
//   an older case for one if nobody is free
static
auto impl_police_dispatch(ImplWork const & work) -> void
{
	std::vector<u32> & pairCases = impl_police().pairCases;

	// -- shifts that started, and ended
	for (u32 pair = 0u; pair < pairCases.size(); ++pair) {
		if (impl_police_pair_on(work, pair)) {
			for (PoliceOfficer * const state : impl_police_pair(pair)) {
				if (state->stage == PoliceOfficerStage::Off) {
					state->stage = PoliceOfficerStage::Returning;
				}
			}
			continue;
		}
		if (pairCases[pair] != skPoliceNone) {
			PoliceCase & policeCase = police_case_mut(pairCases[pair]);
			police_case_note(
				policeCase,
				work.now,
				std::nullopt,
				"shift over, back in the queue"
			);
			impl_police_unassign(policeCase, PoliceOfficerStage::Off);
			continue;
		}
		for (PoliceOfficer * const state : impl_police_pair(pair)) {
			impl_police_officer_release(
				nullptr,
				*state,
				PoliceOfficerStage::Off
			);
		}
	}

	// -- what is waiting, calls first, then the oldest
	std::vector<u32> queue {};
	for (PoliceCase const & policeCase : police_cases()) {
		if (policeCase.status == PoliceCaseStatus::Queued) {
			queue.emplace_back(policeCase.id);
		}
	}
	std::ranges::stable_sort(
		queue,
		[](u32 const a, u32 const b) {
			return police_cases()[a].live && !police_cases()[b].live;
		}
	);
	for (u32 const id : queue) {
		PoliceCase & policeCase = police_case_mut(id);
		std::optional<u32> free {};
		std::optional<u32> busy {};
		for (u32 pair = 0u; pair < pairCases.size(); ++pair) {
			if (!impl_police_pair_on(work, pair)) { continue; }
			if (pairCases[pair] == skPoliceNone) {
				free = pair;
				break;
			}
			if (!busy && !police_cases()[pairCases[pair]].live) { busy = pair; }
		}
		if (!free && policeCase.live && busy) {
			PoliceCase & older = police_case_mut(pairCases[*busy]);
			police_case_note(
				older,
				work.now,
				std::nullopt,
				"put aside for a call"
			);
			impl_police_unassign(older, PoliceOfficerStage::Returning);
			free = busy;
		}
		if (!free) { break; }
		impl_police_assign(work, *free, policeCase);
	}
}

// -----------------------------------------------------------------------------
// -- case upkeep
// -----------------------------------------------------------------------------

// weighs up the case, follows up on whoever it points to, and sends it to the
//   judge or lets it go cold
static
auto impl_police_case_update(
	ImplWork const & work,
	PoliceCase & policeCase
) -> void
{
	bool const working = (
		policeCase.status == PoliceCaseStatus::Queued
		|| policeCase.status == PoliceCaseStatus::Active
	);
	if (!working) { return; }
	police_case_suspects_update(policeCase);

	// -- no more leads on anyone clearly not the one
	for (PoliceCandidate const & candidate : policeCase.candidates) {
		if (!candidate.ruledOut) { continue; }
		std::erase_if(
			policeCase.leads,
			[&](PoliceLead const & lead) {
				return impl_police_lead_target(lead) == candidate.person;
			}
		);
	}

	// -- after the persona: on the likeliest two, until they are worth no more
	u32 followed = 0u;
	for (PoliceCandidate const & candidate : policeCase.candidates) {
		if (candidate.ruledOut || candidate.effort >= skImplPoliceEffortMost) {
			continue;
		}
		if (followed >= skImplPoliceFollowed) { break; }
		followed += 1u;
		u32 const person = candidate.person;
		PolicePerson const & known = police_people()[person];
		auto const add = [&](PoliceLeadKind const kind) {
			police_case_lead_add(
				policeCase,
				PoliceLead { .kind = kind, .person = person, .added = work.now }
			);
		};

		// -- who they are, where they live and work
		if (!known.id) {
			if (known.name) { add(PoliceLeadKind::Records); }
			continue;
		}
		add(PoliceLeadKind::OtherCases);

		// -- what they look like, seen up close or from those who know them
		if (candidate.coverage < 60u) {
			add(PoliceLeadKind::Visit);
			add(PoliceLeadKind::Family);
			continue;
		}

		// -- where they were, and whether anyone backs it up
		if (!impl_police_alibi_asked(policeCase, person)) {
			add(PoliceLeadKind::Visit);
			continue;
		}
		add(PoliceLeadKind::Family);
		if (known.workArea) { add(PoliceLeadKind::Colleagues); }
	}

	// -- and nobody yet who fits what was seen
	bool const looking = std::ranges::none_of(
		policeCase.candidates,
		[](PoliceCandidate const & candidate) { return !candidate.ruledOut; }
	);
	if (policeCase.persona.sightings > 0u && looking) {
		police_case_lead_add(
			policeCase,
			PoliceLead {
				.kind = PoliceLeadKind::Looks,
				.person = police_case_persona_person(policeCase),
				.added = work.now,
			}
		);
	}

	// -- sure enough to go to the judge
	api::Officer * const speaker = (
		policeCase.pair == skPoliceNone
		? nullptr
		: impl_police_speaker(work, policeCase.pair)
	);
	if (!policeCase.suspects.empty()) {
		PoliceSuspect const top = policeCase.suspects[0];
		i32 const second = (
			policeCase.suspects.size() > 1u ? policeCase.suspects[1].score : 0
		);
		bool const known = police_people()[top.person].id.has_value();
		bool const ahead = top.score - second >= skImplPoliceAhead;
		bool const checked = (
			impl_police_alibi_asked(policeCase, top.person)
			|| top.score >= skImplPoliceCertain
		);
		if (known && ahead && checked && top.score >= skImplPoliceSure) {
			policeCase.accused = top.person;
			PoliceCandidate const * const candidate = (
				police_case_candidate(policeCase, top.person)
			);
			impl_police_radio(
				work,
				policeCase,
				speaker,
				std::format(
					"sending the case against {} to the judge, a {}% match: {}",
					police_person_text(top.person),
					top.score,
					candidate ? candidate->reason : std::string {}
				)
			);
			impl_police_unassign(policeCase, PoliceOfficerStage::Returning);
			policeCase.status = PoliceCaseStatus::Review;
			return;
		}
	}

	// -- or nowhere left to go, nor anything still to hear from city hall
	bool idle = (
		policeCase.leads.empty()
		&& std::ranges::none_of(
			impl_police().waits,
			[&](ImplPoliceWait const & wait) {
				return wait.caseId == policeCase.id;
			}
		)
	);
	if (policeCase.pair != skPoliceNone) {
		for (
			PoliceOfficer const * const state
			: impl_police_pair(policeCase.pair)
		) {
			idle = idle && !state->lead;
		}
	}
	// -- someone described well enough stays wanted until the case is old,
	//   asked about by officers whoever they talk to
	bool const wanted = (
		policeCase.persona.looks().count() >= skImplPoliceLooksPicture
	);
	bool const stale = (
		idle
		&& !wanted
		&& work.now - policeCase.progressed >= skImplPoliceStale
	);
	bool const old = work.now - policeCase.reported >= skImplPoliceOld;
	if (!stale && !old) { return; }
	impl_police_radio(
		work,
		policeCase,
		speaker,
		stale ? "nothing left to go on, the case goes cold" : "too old, gone cold"
	);
	impl_police_unassign(policeCase, PoliceOfficerStage::Returning);
	policeCase.status = PoliceCaseStatus::Cold;
	policeCase.retired = work.now;
	impl_police().tally.cold += 1u;
	work.station.release(policeCase.id);
}

// learns who the officers are, the first time, and keeps track of pairs
static
auto impl_police_roster(ImplWork const & work) -> void
{
	ImplPoliceState & state = impl_police();
	for (api::OfficerStatus const & status : work.station.officers()) {
		if (status.pair >= state.pairCases.size()) {
			state.pairCases.resize(status.pair + 1u, skPoliceNone);
		}
		if (impl_police_officer(status.id)) { continue; }
		state.officers.emplace_back(
			PoliceOfficer {
				.id = status.id,
				.pair = status.pair,
				.desk = status.desk,
			}
		);
		u32 const person = police_person_of_record(
			api::Record { .id = status.id, .name = status.name, .home = {} },
			work.now
		);
		police_person_mut(person).officer = true;
	}
}

// -----------------------------------------------------------------------------
// -- police work
// -----------------------------------------------------------------------------

auto csim::logic::impl_police_tally_arrest() -> void
{
	impl_police().tally.arrests += 1u;
}

auto csim::logic::police_update(
	api::Station & station,
	srat::slice<api::Officer * const> const officers
) -> void
{
	ImplWork const work {
		.station = station,
		.officers = officers,
		.now = station.now(),
	};
	impl_police_roster(work);
	impl_police().population = station.population();

	// -- calls
	for (api::TipReport const & report : station.tipLine()) {
		(void)police_report_take(station, report);
	}

	// -- and what city hall answered
	for (api::Officer * const officer : officers) {
		for (api::RecordsAnswer const & answer : officer->recordsAnswers()) {
			impl_police_records(work, answer);
		}
	}

	// -- who works what
	impl_police_dispatch(work);
	std::vector<u32> const & pairCases = impl_police().pairCases;
	for (PoliceOfficer & state : impl_police().officers) {
		api::Officer * const officer = work.officer(state.id);
		if (!officer || state.stage == PoliceOfficerStage::Off) { continue; }
		u32 const caseId = pairCases[state.pair];
		if (caseId == skPoliceNone) {
			if (impl_police_go(*officer, {})) {
				state.stage = PoliceOfficerStage::Station;
			} else {
				state.stage = PoliceOfficerStage::Returning;
			}
			continue;
		}
		impl_police_officer_update(
			work,
			police_case_mut(caseId),
			*officer,
			state
		);
	}

	// -- weighing up every case now and then
	if (work.now.tick % skImplPoliceUpkeepInterval != 0u) { return; }
	for (u32 id = 0u; id < police_cases().size(); ++id) {
		impl_police_case_update(work, police_case_mut(id));
	}
}

auto csim::logic::police_case_judge(
	api::Station & station,
	u32 const id,
	PoliceVerdict const verdict,
	std::optional<u32> const chosen
) -> std::optional<api::IdNumber>
{
	PoliceCase & policeCase = police_case_mut(id);
	if (policeCase.status != PoliceCaseStatus::Review) { return std::nullopt; }
	if (chosen) {
		u32 const person = police_person_resolve(*chosen);
		if (person != police_person_resolve(policeCase.accused)) {
			police_case_note(
				policeCase,
				station.now(),
				std::nullopt,
				std::format(
					"the judge looks at {} instead",
					police_person_text(person)
				)
			);
		}
		policeCase.accused = person;
	}
	CalendarTimestamp const now = station.now();
	policeCase.retired = now;
	bool const guilty = verdict == PoliceVerdict::Guilty;
	policeCase.status = (
		guilty ? PoliceCaseStatus::Guilty : PoliceCaseStatus::Innocent
	);
	ImplPoliceState & state = impl_police();
	(guilty ? state.tally.convicted : state.tally.acquitted) += 1u;
	police_case_note(
		policeCase,
		now,
		std::nullopt,
		guilty ? "judged guilty" : "judged innocent"
	);

	// -- held for the sentence, and anyone else let go
	std::optional<api::IdNumber> const accused = (
		policeCase.accused == skPoliceNone
		? std::nullopt
		: police_people()[police_person_resolve(policeCase.accused)].id
	);
	station.release(id);
	if (guilty && accused) {
		station.sentence(*accused, id, skPoliceSentence);
	}
	return accused;
}
