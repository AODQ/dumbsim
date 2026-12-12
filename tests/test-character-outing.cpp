#include <scenario/scenario.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-household.hpp>
#include <sim/character-outing.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <set>

// -----------------------------------------------------------------------------
// -- agenda
// -----------------------------------------------------------------------------

static
auto test_entry(
	csim::CharacterAgendaPurpose const purpose,
	u64 const start,
	u64 const end
) -> csim::CharacterAgendaEntry
{
	return csim::CharacterAgendaEntry {
		.purpose = purpose,
		.region = {},
		.start = { start },
		.end = { end },
	};
}

TEST_CASE("character agenda [casual plans make room, firm ones don't]") {
	// arrange
	csim::CharacterComponentAgenda agenda;
	using Purpose = csim::CharacterAgendaPurpose;
	REQUIRE(agenda.add(test_entry(Purpose::Visit, 0u, 50u)));
	REQUIRE(agenda.add(test_entry(Purpose::Eat, 60u, 80u)));
	REQUIRE(agenda.add(test_entry(Purpose::Work, 100u, 200u)));

	// check
	CHECK_FALSE(agenda.overlapsFirm({ 40u }, { 90u }));
	CHECK(agenda.overlapsFirm({ 40u }, { 101u }));

	// act
	agenda.clearCasual({ 40u }, { 90u });

	// check
	// -- the one under way ends early, the one after is gone
	REQUIRE(agenda.entries().size() == 2u);
	CHECK(agenda.entries()[0].purpose == Purpose::Visit);
	CHECK(agenda.entries()[0].end.tick == 40u);
	CHECK(agenda.entries()[1].purpose == Purpose::Work);
}

// -----------------------------------------------------------------------------
// -- town
// -----------------------------------------------------------------------------

struct TestOuting {
	entt::registry registry;
	csim::Schedule schedule;
	csim::Scenario scenario;
	csim::Executor executor;
};

static
auto test_outing_create(TestOuting & town) -> void
{
	town.schedule = csim::schedule_create();
	town.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = town.registry,
			.schedule = town.schedule,
			.worldSeed = 1u,
		}
	);
	town.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		)
	);
}

static
auto test_outing_destroy(TestOuting & town) -> void
{
	csim::executor_destroy(town.executor);
	csim::scenario_destroy(town.scenario);
	csim::schedule_destroy(town.schedule);
}

TEST_CASE("character outing [the town goes out, eats and meets]") {
	// arrange
	TestOuting town;
	test_outing_create(town);
	entt::registry const & registry = town.registry;

	// act
	// -- what is seen over the first day
	bool ateOut = false;
	bool met = false;
	bool strolled = false;
	usize mostOut = 0u;
	for (u64 tick = 0u; tick < csim::skCalendarTicksPerDay; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = town.schedule,
				.executor = town.executor,
				.registry = town.registry,
				.timestamp = { tick },
			}
		);
		if (tick % 20u != 0u) { continue; }
		usize out = 0u;
		for (
			entt::entity const character
			: csim::scenario_characters(town.scenario)
		) {
			// -- at a venue
			std::optional<csim::Venue> const venue = (
				csim::venue_at(
					registry.get<csim::CharacterComponentPosition>(character).value
				)
			);
			out += venue ? 1u : 0u;
			bool const eating = (
				registry.get<csim::CharacterComponentActivity>(character).kind
				== csim::CharacterActivityKind::Eating
			);
			ateOut = ateOut || (venue && eating);

			// -- on the agenda
			auto const & agenda = (
				registry.get<csim::CharacterComponentAgenda>(character)
			);
			std::optional<csim::CharacterAgendaEntry> const entry = (
				agenda.agendaAtTimestamp({ tick })
			);
			if (!entry) { continue; }
			met = met || (
				entry->purpose == csim::CharacterAgendaPurpose::Meet
				&& venue
				&& csim::venue_info(*venue).region == entry->region
			);
			strolled = (
				strolled
				|| entry->purpose == csim::CharacterAgendaPurpose::Stroll
			);
		}
		mostOut = std::max(mostOut, out);
	}

	// check
	CHECK(ateOut);
	CHECK(met);
	CHECK(strolled);
	CHECK(mostOut >= 40u);

	test_outing_destroy(town);
}

TEST_CASE("character outing [work starts at many times of day]") {
	// arrange
	TestOuting town;
	test_outing_create(town);

	// check
	std::set<u64> starts {};
	for (
		entt::entity const character
		: csim::scenario_characters(town.scenario)
	) {
		auto const & job = (
			town.registry.get<csim::CharacterComponentJob>(character)
		);
		bool const office = (
			csim::workplace_kind(job.workplace) == csim::WorkplaceKind::Office
		);
		if (!office) { continue; }
		csim::CalendarDuration const start = job.shift.start;
		starts.emplace(start.ticks);
		bool const day = (
			start >= csim::calendar_hours(5u) && start <= csim::calendar_hours(11u)
		);
		CHECK((day || start == csim::calendar_hours(21u)));
	}
	CHECK(starts.size() >= 10u);

	test_outing_destroy(town);
}

TEST_CASE("character outing [no going out with nowhere to go]") {
	// arrange
	// -- the plaza has no venues
	TestOuting plaza;
	plaza.schedule = csim::schedule_create();
	plaza.scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::Plaza,
			.registry = plaza.registry,
			.schedule = plaza.schedule,
			.worldSeed = 1u,
		}
	);

	// check
	for (u64 tick = 0u; tick < 500u; ++tick) {
		std::optional<csim::CommunicationPlan> const plan = (
			csim::character_outing_invite_pick(
				csim::CharacterOutingInvitePickInfo {
					.registry = plaza.registry,
					.speaker = csim::scenario_characters(plaza.scenario)[0],
					.participantCount = 2u,
					.timestamp = { tick },
					.worldSeed = 1u,
				}
			)
		);
		CHECK_FALSE(plan.has_value());
	}
	csim::scenario_destroy(plaza.scenario);
	csim::schedule_destroy(plaza.schedule);
}
