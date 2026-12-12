#include <scenario/scenario.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-household.hpp>
#include <sim/character-police.hpp>
#include <sim/character.hpp>
#include <sim/crime.hpp>
#include <sim/executor.hpp>
#include <sim/household.hpp>
#include <sim/police.hpp>

#include <doctest/doctest.h>

#include <algorithm>

using Trait = csim::CharacterTrait;

// -----------------------------------------------------------------------------
// -- reports and cases
// -----------------------------------------------------------------------------

// returns a report of a break in at the site, describing whoever did it
static
auto test_report(
	csim::WorldSite const site,
	csim::CalendarTimestamp const at,
	csim::MemoryReportActor const & thief,
	csim::CommunicationPoliceKind const kind
) -> csim::CommunicationContent
{
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::PoliceReport,
		.plan = {},
	};
	content.report.action = csim::MemoryAction::BreakIn;
	content.report.actorCount = 2u;
	content.report.actors[0] = thief;
	content.report.actors[1].kind = csim::MemoryReportActorKind::Teller;
	content.report.site = site;
	content.report.timestamp = at;
	content.report.confidence = 100u;
	content.police.kind = kind;
	return content;
}

static
auto test_named(u16 const family) -> csim::MemoryReportActor
{
	return csim::MemoryReportActor {
		.kind = csim::MemoryReportActorKind::Named,
		.name = { .given = 1u, .family = family },
		.looks = {},
	};
}

TEST_CASE("police [reports of the same crime make one case]") {
	// arrange
	csim::police_clear();
	csim::WorldSite const home { 7u };
	csim::WorldSite const other { 8u };
	entt::entity const victim { 1u };
	entt::entity const witness { 2u };

	// act
	u32 const first = csim::police_report_take(
		csim::PoliceReportInfo {
			.caller = victim,
			.callerName = { .given = 1u, .family = 1u },
			.callerHome = std::nullopt,
			.content = test_report(
				home,
				{ 100u },
				test_named(9u),
				csim::CommunicationPoliceKind::Past
			),
			.now = { 200u },
		}
	);
	u32 const second = csim::police_report_take(
		csim::PoliceReportInfo {
			.caller = witness,
			.callerName = { .given = 1u, .family = 2u },
			.callerHome = std::nullopt,
			.content = test_report(
				home,
				{ 120u },
				test_named(9u),
				csim::CommunicationPoliceKind::Live
			),
			.now = { 210u },
		}
	);
	u32 const elsewhere = csim::police_report_take(
		csim::PoliceReportInfo {
			.caller = witness,
			.callerName = { .given = 1u, .family = 2u },
			.callerHome = std::nullopt,
			.content = test_report(
				other,
				{ 120u },
				test_named(9u),
				csim::CommunicationPoliceKind::Past
			),
			.now = { 210u },
		}
	);

	// assert
	CHECK(first == second);
	CHECK(first != elsewhere);
	csim::PoliceCase const & policeCase = csim::police_cases()[first];
	CHECK(policeCase.live);
	CHECK(policeCase.statements.size() == 2u);
	CHECK(policeCase.status == csim::PoliceCaseStatus::Queued);

	// -- both point at the same person, never the victim who called
	REQUIRE(policeCase.suspects.size() == 1u);
	csim::PolicePerson const & suspect = (
		csim::police_people()[policeCase.suspects[0].person]
	);
	REQUIRE(suspect.name);
	CHECK(suspect.name->family == 9u);
	CHECK(policeCase.suspects[0].score > 40);

	// -- and there is a scene to look around, and records to look up
	auto const has = [&](csim::PoliceLeadKind const kind) {
		return std::ranges::contains(
			policeCase.leads,
			kind,
			&csim::PoliceLead::kind
		);
	};
	CHECK(has(csim::PoliceLeadKind::Canvass));
	CHECK(has(csim::PoliceLeadKind::Residents));
	CHECK(has(csim::PoliceLeadKind::Records));
	csim::police_clear();
	CHECK(csim::police_cases().empty());
}

TEST_CASE("police [anonymous tips count for less]") {
	// arrange
	csim::police_clear();
	auto const score = [](bool const anonymous) {
		csim::CommunicationContent content = test_report(
			csim::WorldSite { anonymous ? 1u : 2u },
			{ 100u },
			test_named(anonymous ? 3u : 4u),
			csim::CommunicationPoliceKind::Past
		);
		content.police.anonymous = anonymous;
		u32 const id = csim::police_report_take(
			csim::PoliceReportInfo {
				.caller = entt::entity { 5u },
				.callerName = { .given = 2u, .family = 5u },
				.callerHome = std::nullopt,
				.content = content,
				.now = { 100u },
			}
		);
		return csim::police_cases()[id].suspects.at(0).score;
	};

	// act, assert
	CHECK(score(true) < score(false));
	csim::police_clear();
}

TEST_CASE("police [descriptions match only people already identified]") {
	// arrange
	csim::police_clear();
	csim::CharacterTraits looks {};
	looks.set(Trait::Height, 2u);
	looks.set(Trait::HairColor, 3u);
	looks.set(Trait::Top, 1u);
	u32 const known = csim::police_person_of_entity(
		entt::entity { 4u },
		{ .given = 1u, .family = 1u },
		{}
	);
	csim::police_person_mut(known).looks = looks;
	u32 const unknown = (
		csim::police_person_of_name({ .given = 2u, .family = 0u }, {})
	);
	csim::police_person_mut(unknown).looks = looks;
	u32 const described = csim::police_person_described(looks, {});

	// act
	std::vector<u32> const fitting = (
		csim::police_people_fitting(looks, described)
	);
	csim::police_person_merge(known, described);

	// assert
	REQUIRE(fitting.size() == 1u);
	CHECK(fitting[0] == known);
	CHECK(csim::police_person_resolve(described) == known);
	csim::police_clear();
}

TEST_CASE("police [the judge's verdict holds the guilty, and tallies]") {
	// arrange
	csim::police_clear();
	u32 const id = csim::police_report_take(
		csim::PoliceReportInfo {
			.caller = entt::entity { 1u },
			.callerName = { .given = 1u, .family = 1u },
			.callerHome = std::nullopt,
			.content = test_report(
				csim::WorldSite { 3u },
				{ 10u },
				test_named(2u),
				csim::CommunicationPoliceKind::Past
			),
			.now = { 20u },
		}
	);
	csim::PoliceCase & policeCase = csim::police_case_mut(id);
	u32 const accused = policeCase.suspects.at(0).person;
	csim::police_person_mut(accused).entity = entt::entity { 2u };
	policeCase.accused = accused;
	policeCase.status = csim::PoliceCaseStatus::Review;

	// act
	csim::police_case_judge(id, csim::PoliceVerdict::Guilty, { 30u });

	// -- only once
	policeCase.status = csim::PoliceCaseStatus::Queued;
	csim::police_case_judge(id, csim::PoliceVerdict::Innocent, { 40u });

	// assert
	REQUIRE(csim::police_custody().size() == 1u);
	csim::PoliceCustody const & custody = csim::police_custody()[0];
	CHECK(custody.entity == entt::entity { 2u });
	REQUIRE(custody.until);
	CHECK(
		*custody.until
		== csim::CalendarTimestamp { 30u } + csim::skPoliceSentence
	);
	CHECK(csim::police_tally().convicted == 1u);
	CHECK(csim::police_tally().acquitted == 0u);
	csim::police_clear();
}

// -----------------------------------------------------------------------------
// -- town
// -----------------------------------------------------------------------------

namespace
{
struct TestPoliceTown {
	entt::registry registry {};
	csim::Schedule schedule {};
	csim::Scenario scenario {};
	csim::Executor executor {};
	u64 tick { 0u };

	TestPoliceTown()
	{
		schedule = csim::schedule_create();
		scenario = csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		);
		executor = csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		);
	}

	~TestPoliceTown()
	{
		csim::executor_destroy(executor);
		csim::scenario_destroy(scenario);
		csim::schedule_destroy(schedule);
	}

	auto run(u64 const ticks) -> void
	{
		for (u64 const end = tick + ticks; tick < end; ++tick) {
			csim::schedule_run(
				csim::ScheduleRunInfo {
					.schedule = schedule,
					.executor = executor,
					.registry = registry,
					.timestamp = { tick },
					.runInParallel = true,
				}
			);
		}
	}
};
}

TEST_CASE("police [the town has a station, with officers in pairs]") {
	// arrange, act
	TestPoliceTown town {};

	// assert
	csim::PoliceStationCreateInfo const * const station = csim::police_station();
	REQUIRE(station);
	CHECK(csim::comms_channel_open(station->tipLine));
	CHECK(csim::police_pairs().size() == 4u);
	for (csim::PolicePair const & pair : csim::police_pairs()) {
		CHECK(pair.field != pair.desk);
		CHECK(
			town.registry.all_of<csim::CharacterComponentOfficer>(pair.field)
		);
		CHECK(
			csim::comms_channel_kind(pair.radio) == csim::CommsChannelKind::Radio
		);
	}

	// -- someone always on shift
	for (u32 hour = 0u; hour < 24u; ++hour) {
		csim::CalendarTimestamp const at {
			csim::calendar_days(1u).ticks + csim::calendar_hours(hour).ticks
		};
		bool const anyone = std::ranges::any_of(
			csim::police_pairs(),
			[&](csim::PolicePair const & pair) {
				return csim::character_officer_on_shift(
					town.registry,
					pair.field,
					at
				);
			}
		);
		CHECK(anyone);
	}
}

TEST_CASE("police [the cell holds someone asleep, and lets them go]") {
	// arrange
	TestPoliceTown town {};
	town.run(csim::calendar_hours(8u).ticks);
	entt::entity const held = csim::household_members(csim::households()[5])[0];
	csim::police_custody_mut().emplace_back(
		csim::PoliceCustody {
			.entity = held,
			.caseId = csim::skPoliceNone,
			.until = csim::CalendarTimestamp { town.tick }
				+ csim::calendar_hours(3u),
			.since = { town.tick },
			.held = false,
		}
	);
	csim::PoliceStationCreateInfo const & station = *csim::police_station();
	auto const position = [&]() {
		return town.registry.get<csim::CharacterComponentPosition>(held).value;
	};

	// act, assert
	town.run(csim::calendar_hours(2u).ticks);
	CHECK(csim::zone_region_contains(station.cell, position()));
	CHECK(town.registry.all_of<csim::CharacterComponentJailed>(held));
	CHECK(
		town.registry.get<csim::CharacterComponentActivity>(held).kind
		== csim::CharacterActivityKind::Sleeping
	);

	// -- let out once the time is up, free to go about its day
	town.run(csim::calendar_hours(2u).ticks);
	CHECK_FALSE(csim::zone_region_contains(station.cell, position()));
	CHECK_FALSE(town.registry.all_of<csim::CharacterComponentJailed>(held));
	CHECK(csim::police_custody().empty());
	town.run(csim::calendar_hours(1u).ticks);
	CHECK(
		town.registry.get<csim::CharacterComponentActivity>(held).kind
		!= csim::CharacterActivityKind::Sleeping
	);
}

TEST_CASE("police [a break in is called in, and officers work the case]") {
	// arrange
	TestPoliceTown town {};
	srat::slice<csim::Household const> const live = csim::households();
	entt::entity const thief = csim::household_members(live[0])[0];
	entt::entity const victim = csim::household_members(live[9])[0];
	csim::character_inclination_shift(town.registry, thief, 100);
	REQUIRE(
		csim::crime_plan(
			town.registry,
			thief,
			victim,
			csim::household_home(live[9]),
			{}
		)
	);

	// act
	town.run(csim::calendar_days(4u).ticks);

	// assert
	REQUIRE(!csim::crimes().empty());
	csim::Crime const & crime = csim::crimes()[0];
	bool const happened = (
		crime.status == csim::CrimeStatus::Done
		|| crime.status == csim::CrimeStatus::Interrupted
	);
	REQUIRE(happened);

	// -- the police heard about it
	CHECK(csim::police_tally().reports > 0u);
	csim::PoliceCase const * found = nullptr;
	for (csim::PoliceCase const & each : csim::police_cases()) {
		if (each.site == csim::household_home(live[9])) { found = &each; }
	}
	REQUIRE(found);
	csim::PoliceCase const & policeCase = *found;
	CHECK(policeCase.debugCrime == 0u);

	// -- and went out for it, whether or not anyone was in
	CHECK(!policeCase.leadsDone.empty());
	CHECK(policeCase.notes.size() > 2u);
	CHECK(policeCase.status != csim::PoliceCaseStatus::Queued);

	// -- and the victim is never a suspect
	for (csim::PoliceSuspect const & suspect : policeCase.suspects) {
		CHECK(csim::police_people()[suspect.person].entity != victim);
	}
	MESSAGE(
		"case status: ",
		std::string { csim::police_case_status_name(policeCase.status) },
		", statements ",
		policeCase.statements.size(),
		", suspects ",
		policeCase.suspects.size()
	);
	for (csim::PoliceCaseNote const & note : policeCase.notes) {
		MESSAGE(csim::calendar_date(note.at).hour, ": ", note.text);
	}
}
