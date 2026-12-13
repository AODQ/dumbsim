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
#include <sim/city-hall.hpp>
#include <sim/character-routine.hpp>

#include <api/police.hpp>
#include <police/police.hpp>

#include <doctest/doctest.h>

#include <algorithm>

namespace api = csim::api;
namespace logic = csim::logic;
using Trait = csim::CharacterTrait;

// -----------------------------------------------------------------------------
// -- police logic, against a station with no world behind it
// -----------------------------------------------------------------------------

namespace
{
	// a station that only knows what the test tells it, and keeps what police
	//   logic asks of it
	class TestStation final : public api::Station {
	public:
		csim::CalendarTimestamp at { 100u };
		std::vector<api::TipReport> calls {};
		std::vector<std::pair<u32, u32>> filed {};
		std::vector<std::pair<api::IdNumber, u32>> sentenced {};
		std::vector<u32> released {};
		u32 town { 400u };

		auto now() const -> csim::CalendarTimestamp override { return at; }

		auto placeName(api::Place const) const -> std::string_view override
		{
			return "house";
		}

		auto placeKind(api::Place const) const -> api::PlaceKind override
		{
			return api::PlaceKind::Home;
		}

		auto tipLine() -> std::vector<api::TipReport> override
		{
			return std::exchange(calls, {});
		}

		auto officers() const
			-> srat::slice<api::OfficerStatus const> override
		{
			return {};
		}

		auto population() const -> u32 override { return town; }

		auto neighbours(api::Place const) const
			-> std::vector<api::Place> override
		{
			return {};
		}

		auto file(u32 const ticket, u32 const caseId) -> void override
		{
			filed.emplace_back(ticket, caseId);
		}

		auto sentence(
			api::IdNumber const id,
			u32 const caseId,
			std::optional<csim::CalendarDuration> const
		) -> void override
		{
			sentenced.emplace_back(id, caseId);
		}

		auto release(u32 const caseId) -> void override
		{
			released.emplace_back(caseId);
		}
	};
}

// returns a call about a break in at the place, from someone who saw who did
//   it and takes them for someone, fairly sure
static
auto test_call(
	api::Place const place,
	csim::CalendarTimestamp const at,
	u16 const thief,
	api::TipReport::Kind const kind,
	std::optional<api::Record> const caller,
	csim::CharacterTraits const & looks = {}
) -> api::TipReport
{
	return api::TipReport {
		.ticket = 0u,
		.kind = kind,
		.caller = caller,
		.action = csim::MemoryAction::BreakIn,
		.place = place,
		.at = at,
		.suspect = api::Description {
			.looks = looks,
			.looksConfidence = 85u,
			.suspected = csim::CharacterName { .given = 1u, .family = thief },
			.suspectedConfidence = 70u,
			.faceSeen = true,
		},
		.victim = true,
		.confidence = 100u,
	};
}

// returns looks of a tall person with dark hair
static
auto test_tall(u32 const hair = 2u) -> csim::CharacterTraits
{
	csim::CharacterTraits looks {};
	looks.set(Trait::Height, 3u);
	looks.set(Trait::HairColor, hair);
	looks.set(Trait::Top, 1u);
	return looks;
}

static
auto test_record(u32 const id, u16 const family) -> api::Record
{
	return api::Record {
		.id = { id },
		.name = { .given = 1u, .family = family },
		.home = std::nullopt,
	};
}

TEST_CASE("police [reports of the same crime make one case]") {
	// arrange
	logic::police_clear();
	TestStation station {};
	api::Place const home { 7u };
	api::Place const other { 8u };
	using Kind = api::TipReport::Kind;

	// act
	u32 const first = logic::police_report_take(
		station,
		test_call(home, { 100u }, 9u, Kind::Past, test_record(1u, 1u))
	);
	u32 const second = logic::police_report_take(
		station,
		test_call(home, { 120u }, 9u, Kind::Live, test_record(2u, 2u))
	);
	u32 const elsewhere = logic::police_report_take(
		station,
		test_call(other, { 120u }, 9u, Kind::Past, test_record(2u, 2u))
	);

	// assert
	CHECK(first == second);
	CHECK(first != elsewhere);
	CHECK(station.filed.size() == 3u);
	logic::PoliceCase const & policeCase = logic::police_cases()[first];
	CHECK(policeCase.live);
	CHECK(policeCase.statements.size() == 2u);
	CHECK(policeCase.status == logic::PoliceCaseStatus::Queued);

	// -- both point at the same person, never the victim who called
	REQUIRE(policeCase.suspects.size() == 1u);
	logic::PolicePerson const & suspect = (
		logic::police_people()[policeCase.suspects[0].person]
	);
	REQUIRE(suspect.name);
	CHECK(suspect.name->family == 9u);
	CHECK(policeCase.suspects[0].score > 40);

	// -- and there is a scene to look around, and records to look up
	auto const has = [&](logic::PoliceLeadKind const kind) {
		return std::ranges::contains(
			policeCase.leads,
			kind,
			&logic::PoliceLead::kind
		);
	};
	CHECK(has(logic::PoliceLeadKind::Canvass));
	CHECK(has(logic::PoliceLeadKind::Residents));
	CHECK(has(logic::PoliceLeadKind::Records));
	logic::police_clear();
	CHECK(logic::police_cases().empty());
}

TEST_CASE("police [sightings build a persona, which rules out who clashes]") {
	// arrange
	logic::police_clear();
	TestStation station {};
	api::Place const home { 7u };
	using Kind = api::TipReport::Kind;

	// -- two callers saw someone tall with dark hair, one took them for
	//   family 9, the other for family 10
	api::Record const first = test_record(1u, 1u);
	api::Record const second = test_record(2u, 2u);
	u32 const id = logic::police_report_take(
		station,
		test_call(home, { 100u }, 9u, Kind::Past, first, test_tall())
	);
	(void)logic::police_report_take(
		station,
		test_call(home, { 110u }, 10u, Kind::Past, second, test_tall())
	);
	logic::PoliceCase & policeCase = logic::police_case_mut(id);

	// -- family 9 turns out fair haired, family 10 dark haired, both tall
	auto const person = [&](u16 const family) {
		u32 const found = logic::police_person_of_name(
			{ .given = 1u, .family = family },
			{}
		);
		return logic::police_person_resolve(found);
	};
	logic::PolicePerson & clash = logic::police_person_mut(person(9u));
	clash.id = api::IdNumber { 99u };
	clash.looks = test_tall(5u);
	clash.looksConfidence = 100u;
	logic::PolicePerson & fits = logic::police_person_mut(person(10u));
	fits.id = api::IdNumber { 100u };
	fits.looks = test_tall();
	fits.looksConfidence = 100u;

	// act
	logic::police_case_suspects_update(policeCase);

	// assert
	// -- what both saw is the persona
	CHECK(policeCase.persona.sightings == 2u);
	CHECK(policeCase.persona.value(Trait::Height) == 3u);
	CHECK(policeCase.persona.value(Trait::HairColor) == 2u);

	// -- whoever clashes with it is ruled out, whoever fits leads
	logic::PoliceCandidate const * const ruled = (
		logic::police_case_candidate(policeCase, person(9u))
	);
	logic::PoliceCandidate const * const leads = (
		logic::police_case_candidate(policeCase, person(10u))
	);
	REQUIRE(ruled);
	REQUIRE(leads);
	CHECK(ruled->ruledOut);
	CHECK_FALSE(leads->ruledOut);
	CHECK(leads->fit == 100u);
	CHECK(leads->match > ruled->match);
	REQUIRE_FALSE(policeCase.suspects.empty());
	CHECK(policeCase.suspects[0].person == person(10u));
	CHECK_FALSE(leads->reason.empty());
	logic::police_clear();
}

TEST_CASE("police [anonymous tips count for less]") {
	// arrange
	logic::police_clear();
	TestStation station {};
	auto const score = [&](bool const anonymous) {
		u32 const id = logic::police_report_take(
			station,
			test_call(
				api::Place { anonymous ? 1u : 2u },
				{ 100u },
				anonymous ? 3u : 4u,
				api::TipReport::Kind::Past,
				anonymous ? std::nullopt : std::optional { test_record(5u, 5u) }
			)
		);
		return logic::police_cases()[id].suspects.at(0).score;
	};

	// act, assert
	CHECK(score(true) < score(false));
	logic::police_clear();
}

TEST_CASE("police [descriptions match only people already identified]") {
	// arrange
	logic::police_clear();
	csim::CharacterTraits looks {};
	looks.set(Trait::Height, 2u);
	looks.set(Trait::HairColor, 3u);
	looks.set(Trait::Top, 1u);
	u32 const known = logic::police_person_of_record(test_record(4u, 1u), {});
	logic::police_person_mut(known).looks = looks;
	u32 const unknown = (
		logic::police_person_of_name({ .given = 2u, .family = 0u }, {})
	);
	logic::police_person_mut(unknown).looks = looks;
	u32 const described = logic::police_person_described(looks, {});

	// act
	std::vector<u32> const fitting = (
		logic::police_people_fitting(looks, described)
	);
	logic::police_person_merge(known, described);

	// assert
	REQUIRE(fitting.size() == 1u);
	CHECK(fitting[0] == known);
	CHECK(logic::police_person_resolve(described) == known);
	logic::police_clear();
}

TEST_CASE("police [the judge's verdict holds the guilty, and tallies]") {
	// arrange
	logic::police_clear();
	TestStation station {};
	u32 const id = logic::police_report_take(
		station,
		test_call(
			api::Place { 3u },
			{ 10u },
			2u,
			api::TipReport::Kind::Past,
			test_record(1u, 1u)
		)
	);
	logic::PoliceCase & policeCase = logic::police_case_mut(id);
	u32 const accused = policeCase.suspects.at(0).person;
	logic::police_person_mut(accused).id = api::IdNumber { 22u };
	policeCase.accused = accused;
	policeCase.status = logic::PoliceCaseStatus::Review;

	// act
	std::optional<api::IdNumber> const judged = logic::police_case_judge(
		station,
		id,
		logic::PoliceVerdict::Guilty
	);

	// -- only once
	policeCase.status = logic::PoliceCaseStatus::Queued;
	CHECK_FALSE(
		logic::police_case_judge(station, id, logic::PoliceVerdict::Innocent)
	);

	// assert
	REQUIRE(judged);
	CHECK(judged->value == 22u);
	REQUIRE(station.sentenced.size() == 1u);
	CHECK(station.sentenced[0].first.value == 22u);
	CHECK(station.sentenced[0].second == id);
	CHECK(logic::police_tally().convicted == 1u);
	CHECK(logic::police_tally().acquitted == 0u);
	logic::police_clear();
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
			.caseId = UINT32_MAX,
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
	town.run(csim::calendar_days(8u).ticks);

	// assert
	REQUIRE(!csim::crimes().empty());
	csim::Crime const & crime = csim::crimes()[0];
	bool const happened = (
		crime.status == csim::CrimeStatus::Done
		|| crime.status == csim::CrimeStatus::Interrupted
	);
	REQUIRE(happened);

	// -- the police heard about it
	CHECK(logic::police_tally().reports > 0u);
	api::Place const home = (
		csim::police_place_of(csim::household_home(live[9]))
	);
	logic::PoliceCase const * found = nullptr;
	for (logic::PoliceCase const & each : logic::police_cases()) {
		if (each.place == home) { found = &each; }
	}
	REQUIRE(found);
	logic::PoliceCase const & policeCase = *found;
	CHECK(csim::police_case_crime(policeCase.id) == 0u);

	// -- and went out for it, whether or not anyone was in
	CHECK(!policeCase.leadsDone.empty());
	CHECK(policeCase.notes.size() > 2u);
	CHECK(policeCase.status != logic::PoliceCaseStatus::Queued);

	// -- and the victim is never a suspect
	for (logic::PoliceSuspect const & suspect : policeCase.suspects) {
		CHECK(
			logic::police_people()[suspect.person].id
			!= csim::police_id_of(victim)
		);
	}
	MESSAGE(
		"case status: ",
		std::string { logic::police_case_status_name(policeCase.status) },
		", statements ",
		policeCase.statements.size(),
		", suspects ",
		policeCase.suspects.size()
	);
	for (logic::PoliceCaseNote const & note : policeCase.notes) {
		MESSAGE(csim::calendar_date(note.at).hour, ": ", note.text);
	}
}

TEST_CASE("city hall [admins answer the records line in office hours]") {
	// arrange
	TestPoliceTown town {};
	csim::CityHallCreateInfo const * const hall = csim::city_hall();
	REQUIRE(hall);
	usize admins = 0u;
	for (entt::entity const worker : csim::workplace_workers(hall->workplace)) {
		auto const & job = town.registry.get<csim::CharacterComponentJob>(worker);
		admins += job.role == csim::JobRole::CityAdmin ? 1u : 0u;
	}
	CHECK(admins == 2u);

	// -- someone in town asks who lives at a home, early on a weekday
	town.run(
		csim::calendar_days(1u).ticks + csim::calendar_hours(9u).ticks
	);
	csim::Household const household = csim::households()[3];
	entt::entity const asker = csim::household_members(household)[0];
	u32 const ticket = csim::city_hall_ask(
		csim::CityHallAskInfo {
			.registry = town.registry,
			.asker = asker,
			.group = 77u,
			.query = api::RecordsQuery {
				.kind = api::RecordsQueryKind::Residents,
				.place = csim::police_place_of(csim::household_home(household)),
			},
			.timestamp = { town.tick },
			.worker = 0u,
		}
	);

	// act
	std::vector<api::RecordsAnswer> answers {};
	for (u32 step = 0u; step < 60u && answers.empty(); ++step) {
		town.run(csim::calendar_minutes(1u).ticks);
		answers = csim::city_hall_answers_take(77u);
	}

	// assert
	REQUIRE(answers.size() == 1u);
	CHECK(answers[0].ticket == ticket);
	CHECK(
		answers[0].records.size()
		== csim::household_members(household).size()
	);
	for (api::Record const & record : answers[0].records) {
		REQUIRE(record.home);
		CHECK(record.home->id == csim::household_home(household).id);
		CHECK(record.workplace);
	}
	CHECK(csim::city_hall_answers_take(77u).empty());
}

TEST_CASE("police [what officers and witnesses say out loud]") {
	auto const line = [](csim::CommunicationPoliceKind const kind) {
		csim::CommunicationContent content {
			.kind = csim::CommunicationKind::Police,
			.plan = {},
		};
		content.police.kind = kind;
		return content;
	};
	using Kind = csim::CommunicationPoliceKind;
	CHECK(csim::police_talk_text(line(Kind::Knock)) == "*knock knock* police!");

	// -- the time asked about
	csim::CommunicationContent asked = line(Kind::AskSeen);
	asked.report.timestamp = csim::calendar_timestamp_at(0u, 14u, 30u);
	CHECK(
		csim::police_talk_text(asked) == "did you see anything around 14:30?"
	);

	// -- a description in words, the most telling traits first
	csim::CommunicationContent saw = line(Kind::Saw);
	saw.police.looks.set(csim::CharacterTrait::HairColor, 4u);
	saw.police.looks.set(csim::CharacterTrait::Height, 4u);
	saw.police.looks.set(csim::CharacterTrait::Top, 6u);
	CHECK(
		csim::police_talk_text(saw)
		== "someone tall, with red hair and a blue top"
	);
}
