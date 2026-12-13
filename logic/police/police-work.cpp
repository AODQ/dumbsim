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
static constexpr u64 skImplPoliceTalkTicks = 6u;

// how long an officer waits at a door, and gives a lead before trying it
//   again, and how many tries it gets
static constexpr csim::CalendarDuration skImplPoliceDoorPatience = (
	csim::calendar_minutes(20u)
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

// score it takes to send a case to the judge, how far ahead of the next the
//   suspect has to be, in tenths, and the score that does without an alibi
static constexpr i32 skImplPoliceSure = 50;
static constexpr i32 skImplPoliceAhead = 13;
static constexpr i32 skImplPoliceCertain = 90;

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

// returns how much the case holds against the person as it is
static
auto impl_police_score(PoliceCase const & policeCase, u32 const person) -> i32
{
	u32 const resolved = police_person_resolve(person);
	auto const it = std::ranges::find(
		policeCase.suspects,
		resolved,
		&PoliceSuspect::person
	);
	return it == policeCase.suspects.end() ? 0 : it->score;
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

// returns the person a description stands for, or skPoliceNone
static
auto impl_police_described(
	PoliceCase const & policeCase,
	api::Description const & who,
	csim::CalendarTimestamp const now
) -> u32
{
	if (who.name) { return police_person_of_name(*who.name, now); }
	if (who.looks.count() < skImplPoliceLooksLeast) { return skPoliceNone; }
	return police_person_described_in(policeCase, who.looks, now);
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
	api::SightingAnswer const answer = (
		officer.askWhatSeen(seen, policeCase.place, policeCase.happened)
	);
	u32 const subject = (
		answer.answered == api::Answered::Told
		? impl_police_described(policeCase, answer.who, work.now)
		: skPoliceNone
	);
	bool const self = (
		subject != skPoliceNone && police_person_resolve(subject) == person
	);
	if (subject != skPoliceNone && !self) {
		// being inside someone's home means something, inside a store little
		bool const inside = (
			answer.inside && answer.confidence >= 100u && policeCase.home
		);
		(void)police_case_statement_add(
			policeCase,
			PoliceStatement {
				.kind = (
					inside
					? PoliceStatementKind::SeenInside
					: PoliceStatementKind::SeenNear
				),
				.source = person,
				.subject = subject,
				.place = policeCase.place,
				.at = answer.at,
				.taken = work.now,
				.credibility = 75u,
				.officer = officer.id(),
			},
			PoliceLinkReason::About,
			inside ? skImplPoliceSeenInside : skImplPoliceSeenNear
		);
		impl_police_person_leads(policeCase, subject, work.now);
		impl_police_radio(
			work,
			policeCase,
			&officer,
			std::format(
				"{} saw {} {}",
				police_person_text(person),
				police_person_text(subject),
				inside ? "inside" : "hanging about"
			)
		);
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

	// -- and where it was, if it is suspected
	police_case_suspects_update(policeCase);
	bool const suspect = (
		impl_police_score(policeCase, person) > 0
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

// talks to the next person around the scene, nearest first
static
auto impl_police_canvass(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer & officer,
	PoliceOfficer & state
) -> void
{
	if (state.talkedCase != policeCase.id) {
		state.talkedCase = policeCase.id;
		state.talkedTo.clear();
		state.turnedAway.clear();
	}
	std::vector<api::Seen> around {};
	for (api::Seen const & seen : officer.seen()) {
		if (seen.inside || seen.distance <= skImplPoliceCanvassRange) {
			around.emplace_back(seen);
		}
	}
	std::ranges::stable_sort(around, std::less {}, &api::Seen::distance);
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
		api::IdAnswer const answer = officer.askId(seen);
		if (answer.answered == api::Answered::Unable) { continue; }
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
		if (answer.record) {
			impl_police_interview(work, policeCase, officer, seen, person);
		}
		return;
	}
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
// -- desk work
// -----------------------------------------------------------------------------

// looks up who lives or works at the scene
static
auto impl_police_desk_residents(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer * const officer
) -> void
{
	auto const note = [&](
		std::vector<api::Record> const & records,
		PoliceLinkReason const reason
	) {
		for (api::Record const & record : records) {
			u32 const person = police_person_of_record(record, work.now);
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
	std::vector<api::Record> const residents = (
		work.station.residents(policeCase.place)
	);
	note(residents, PoliceLinkReason::LivesAt);
	std::vector<api::Record> const staff = (
		policeCase.home
		? std::vector<api::Record> {}
		: work.station.staff(policeCase.place)
	);
	note(staff, PoliceLinkReason::WorksAt);
	impl_police_radio(
		work,
		policeCase,
		officer,
		(
			policeCase.home
			? std::format("records show {} living at the scene", residents.size())
			: std::format("records show {} working at the scene", staff.size())
		)
	);
}

// looks up who has the name, and where they live
static
auto impl_police_desk_records(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer * const officer,
	u32 const index
) -> void
{
	u32 const resolved = police_person_resolve(index);
	PolicePerson const person = police_people()[resolved];
	if (person.id || !person.name) {
		impl_police_person_leads(policeCase, resolved, work.now);
		return;
	}
	std::optional<api::Record> const record = (
		work.station.recordsByName(*person.name)
	);
	if (!record) {
		impl_police_radio(
			work,
			policeCase,
			officer,
			std::format(
				"nobody on record called {}",
				police_person_text(resolved)
			)
		);
		return;
	}
	u32 const found = police_person_of_record(*record, work.now);
	police_person_merge(found, resolved);
	(void)police_case_statement_add(
		policeCase,
		PoliceStatement {
			.kind = PoliceStatementKind::Records,
			.source = skPoliceNone,
			.subject = found,
			.place = record->home,
			.at = work.now,
			.taken = work.now,
			.credibility = 100u,
			.officer = officer ? std::optional { officer->id() } : std::nullopt,
		},
		PoliceLinkReason::About,
		0
	);
	police_case_lead_add(
		policeCase,
		PoliceLead {
			.kind = PoliceLeadKind::Visit,
			.person = found,
			.added = work.now,
		}
	);
	impl_police_radio(
		work,
		policeCase,
		officer,
		std::format(
			"{} lives at {}, go talk to them",
			police_person_text(found),
			impl_police_place_name(work, record->home)
		)
	);
}

// finds who among those already known fits the description, on file or
//   known to any officer
// returns false when nobody does yet, to try again later
static
auto impl_police_desk_looks(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer * const officer,
	u32 const index
) -> bool
{
	u32 const resolved = police_person_resolve(index);
	PolicePerson const person = police_people()[resolved];
	if (person.id) { return true; }
	std::vector<u32> fitting = police_people_fitting(person.looks, resolved);

	// -- and whoever any officer knows by name who looks like that
	for (api::Officer * const each : work.officers) {
		for (
			api::Acquaintance const & known
			: each->acquaintances(person.looks)
		) {
			std::optional<api::Record> const record = (
				work.station.recordsByName(known.name)
			);
			if (!record) { continue; }
			u32 const other = police_person_of_record(*record, work.now);
			police_person_mut(other).looks.learn(known.looks);
			bool const add = (
				other != resolved
				&& !police_people()[other].officer
				&& !std::ranges::contains(fitting, other)
			);
			if (add) { fitting.emplace_back(other); }
		}
	}
	std::erase_if(
		fitting,
		[&](u32 const other) {
			std::optional<api::Place> const home = police_people()[other].home;
			return home && *home == policeCase.place;
		}
	);
	std::string const name = police_person_text(resolved);
	if (fitting.empty() || fitting.size() > skImplPoliceLooksMost) {
		bool const first = std::ranges::none_of(
			policeCase.leadsDone,
			[&](PoliceLead const & lead) {
				return (
					lead.kind == PoliceLeadKind::Looks
					&& police_person_resolve(lead.person) == resolved
					&& lead.tries > 0u
				);
			}
		);
		if (!first) { return false; }
		impl_police_radio(
			work,
			policeCase,
			officer,
			std::format(
				"the description of {} fits {} on file",
				name,
				fitting.empty() ? "nobody" : "too many"
			)
		);
		return false;
	}

	// -- them for sure, if only one does
	police_case_suspects_update(policeCase);
	i32 const score = impl_police_score(policeCase, resolved);
	if (fitting.size() == 1u) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LooksMatch,
				.from = { PoliceNodeKind::Person, resolved },
				.to = { PoliceNodeKind::Person, fitting[0] },
				.weight = 0,
			}
		);
		police_person_merge(fitting[0], resolved);
		impl_police_person_leads(policeCase, fitting[0], work.now);
		impl_police_radio(
			work,
			policeCase,
			officer,
			std::format(
				"{} matches the description of {}",
				police_person_text(fitting[0]),
				name
			)
		);
		return true;
	}

	// -- or could be any of a few
	for (u32 const other : fitting) {
		police_case_link_add(
			policeCase,
			PoliceLink {
				.reason = PoliceLinkReason::LooksLike,
				.from = { PoliceNodeKind::Person, resolved },
				.to = { PoliceNodeKind::Person, other },
				.weight = score / static_cast<i32>(fitting.size()),
			}
		);
		impl_police_person_leads(policeCase, other, work.now);
	}
	impl_police_radio(
		work,
		policeCase,
		officer,
		std::format(
			"{} people on file fit the description of {}",
			fitting.size(),
			name
		)
	);
	return true;
}

// weighs where the person says it was against what others say
static
auto impl_police_desk_alibi(
	ImplWork const & work,
	PoliceCase & policeCase,
	api::Officer * const officer,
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

		// -- someone to ask who would know, if it was at someone's home
		for (api::Record const & record : work.station.residents(*claim.place)) {
			u32 const resident = police_person_of_record(record, work.now);
			if (police_person_resolve(resident) == resolved) { continue; }
			police_case_lead_add(
				policeCase,
				PoliceLead {
					.kind = PoliceLeadKind::AskAbout,
					.person = resident,
					.subject = resolved,
					.added = work.now,
				}
			);
			break;
		}
	}
	impl_police_radio(
		work,
		policeCase,
		officer,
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
	api::Officer * const officer,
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
		officer,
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
	api::Officer * const officer,
	PoliceLead const & lead
) -> bool
{
	switch (lead.kind) {
		case PoliceLeadKind::Residents:
			impl_police_desk_residents(work, policeCase, officer);
			return true;
		case PoliceLeadKind::Records:
			impl_police_desk_records(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::Looks:
			return impl_police_desk_looks(work, policeCase, officer, lead.person);
		case PoliceLeadKind::Alibi:
			impl_police_desk_alibi(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::OtherCases:
			impl_police_desk_other_cases(work, policeCase, officer, lead.person);
			return true;
		case PoliceLeadKind::Canvass:
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
		case PoliceLeadKind::Count:
			break;
	}
	return true;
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
	PolicePerson const & person = (
		police_people()[police_person_resolve(lead.person)]
	);
	if (!person.home || !person.id) { return std::nullopt; }
	return std::optional { *person.home };
}

// gives the officer the next lead it can work, if any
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
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout:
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

// sends the officer where it is headed, and returns true once there
static
auto impl_police_go(
	api::Officer & officer,
	std::optional<api::Place> const headed
) -> bool
{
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
	switch (lead.kind) {
		// -- talks to whoever is around, one at a time
		case PoliceLeadKind::Canvass:
			impl_police_runners(work, policeCase, officer);
			if ((work.now - state.since).ticks % skImplPoliceTalkTicks == 0u) {
				impl_police_canvass(work, policeCase, officer, state);
			}
			return work.now >= state.busyUntil;

		// -- knocks now and then, until someone comes to the door
		case PoliceLeadKind::Visit:
		case PoliceLeadKind::AskAbout: {
			bool const knocks = (
				(work.now - state.since).ticks % skImplPoliceTalkTicks == 0u
			);
			if (knocks && impl_police_visit(work, policeCase, officer, lead)) {
				return true;
			}
			if (work.now < state.busyUntil) { return false; }
			impl_police_radio(
				work,
				policeCase,
				&officer,
				std::format(
					"nobody answers for {}",
					police_person_text(lead.person)
				)
			);
			impl_police_lead_retry(work, policeCase, lead);
			return true;
		}

		// -- desk work, done once the time is up
		case PoliceLeadKind::Residents:
		case PoliceLeadKind::Records:
		case PoliceLeadKind::Looks:
		case PoliceLeadKind::Alibi:
		case PoliceLeadKind::OtherCases: {
			if (work.now < state.busyUntil) { return false; }
			if (!impl_police_desk_resolve(work, policeCase, &officer, lead)) {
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
		if (!impl_police_go(officer, state.headed)) {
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
	(void)impl_police_go(officer, state.headed);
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

	// -- following up on the worst of them
	if (!policeCase.suspects.empty()) {
		u32 const top = policeCase.suspects[0].person;
		impl_police_person_leads(policeCase, top, work.now);
		if (police_people()[top].id) {
			police_case_lead_add(
				policeCase,
				PoliceLead {
					.kind = PoliceLeadKind::OtherCases,
					.person = top,
					.added = work.now,
				}
			);
		}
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
		bool const ahead = top.score * 10 >= second * skImplPoliceAhead;
		bool const checked = (
			impl_police_alibi_asked(policeCase, top.person)
			|| top.score >= skImplPoliceCertain
		);
		if (known && ahead && checked && top.score >= skImplPoliceSure) {
			policeCase.accused = top.person;
			impl_police_radio(
				work,
				policeCase,
				speaker,
				std::format(
					"sending the case against {} to the judge",
					police_person_text(top.person)
				)
			);
			impl_police_unassign(policeCase, PoliceOfficerStage::Returning);
			policeCase.status = PoliceCaseStatus::Review;
			return;
		}
	}

	// -- or nowhere left to go
	bool idle = policeCase.leads.empty();
	if (policeCase.pair != skPoliceNone) {
		for (
			PoliceOfficer const * const state
			: impl_police_pair(policeCase.pair)
		) {
			idle = idle && !state->lead;
		}
	}
	bool const stale = (
		idle && work.now - policeCase.progressed >= skImplPoliceStale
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

	// -- calls
	for (api::TipReport const & report : station.tipLine()) {
		(void)police_report_take(station, report);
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
