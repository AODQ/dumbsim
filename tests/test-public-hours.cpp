#include <scenario/scenario.hpp>
#include <sim/calendar.hpp>
#include <sim/character-communication.hpp>
#include <sim/comms.hpp>
#include <sim/executor.hpp>
#include <sim/public-hours.hpp>
#include <sim/schedule.hpp>
#include <sim/workplace.hpp>

#include <doctest/doctest.h>

#include <entt/entity/registry.hpp>

TEST_CASE("public hours [open on the days and times posted]") {
	// arrange
	// open from 20:00 for 8 hours, on the weekdays of the first two days
	u32 const first = csim::calendar_date(csim::calendar_day_start(0u)).weekday;
	u32 const second = csim::calendar_date(csim::calendar_day_start(1u)).weekday;
	csim::PublicHours const hours {
		.site = { 1u },
		.weekdays = static_cast<u8>((1u << first) | (1u << second)),
		.start = csim::calendar_hours(20u),
		.length = csim::calendar_hours(8u),
	};
	csim::CalendarTimestamp const day0 = csim::calendar_day_start(0u);

	// check
	CHECK(csim::public_hours_open(hours, day0 + csim::calendar_hours(21u)));
	CHECK_FALSE(
		csim::public_hours_open(hours, day0 + csim::calendar_hours(19u))
	);
	// still open past midnight, from the day before
	CHECK(
		csim::public_hours_open(
			hours,
			csim::calendar_day_start(1u) + csim::calendar_hours(3u)
		)
	);
	// the day after the last open one is shut by evening
	CHECK_FALSE(
		csim::public_hours_open(
			hours,
			csim::calendar_day_start(2u) + csim::calendar_hours(21u)
		)
	);
}

TEST_CASE("public hours [stores and taverns post them and characters read]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 16u }
		)
	);
	usize posting = 0u;
	for (csim::Workplace const workplace : csim::workplaces()) {
		bool const posts = csim::public_hours_of_site(
			csim::workplace_site(workplace)
		).has_value();
		posting += posts ? 1u : 0u;
	}

	// act
	csim::CalendarTimestamp const start = (
		csim::calendar_day_start(0u) + csim::calendar_hours(10u)
	);
	for (u64 tick = 0u; tick < 120u; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = start + csim::CalendarDuration { tick },
			}
		);
	}

	// check
	usize most = 0u;
	for (
		auto const [character, comms]
		: registry.view<csim::CharacterComponentComms const>().each()
	) {
		most = std::max(most, comms.hours.size());
	}
	CHECK(posting > 0u);
	CHECK(most == posting);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
