#include <scenario/scenario.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-transit.hpp>
#include <sim/character.hpp>
#include <sim/executor.hpp>
#include <sim/venue.hpp>

#include <doctest/doctest.h>

#include <map>
#include <set>

TEST_CASE("character agenda [an interrupted entry is taken up again]") {
	csim::CharacterComponentAgenda agenda {};
	CHECK(
		agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Work,
				.region = {},
				.start = { 100u },
				.end = { 200u },
			}
		)
	);

	// -- leaves a gap
	agenda.interruptEntryInProgress({ 120u }, { 150u });
	CHECK(agenda.agendaAtTimestamp({ 119u }) == std::nullopt);
	CHECK(agenda.agendaAtTimestamp({ 149u }) == std::nullopt);
	REQUIRE(agenda.agendaAtTimestamp({ 150u }));
	CHECK(
		agenda.agendaAtTimestamp({ 150u })->end
		== csim::CalendarTimestamp { 200u }
	);

	// -- nothing is left of it past its end
	agenda.interruptEntryInProgress({ 160u }, { 250u });
	CHECK(agenda.entries().empty());
}

TEST_CASE("character transit [a few people walk anyway]") {
	// arrange
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "walks",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 8u, 8u },
			.fill = {},
		}
	);
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "walks",
			.zone = zone,
			.bounds = { { 1, 1 }, { 4, 4 } },
		}
	);

	// act
	u32 walks = 0u;
	for (u32 index = 0u; index < 4000u; ++index) {
		bool const walked = csim::character_transit_walks(
			static_cast<entt::entity>(index),
			region,
			{ 10u }
		);
		walks += walked ? 1u : 0u;
	}

	// check
	CHECK(walks > 120u);
	CHECK(walks < 280u);

	csim::zone_region_destroy(region);
	csim::zone_destroy(zone);
}

TEST_CASE("character errand [people stop by places and go out for lunch]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		)
	);
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);

	// act
	// -- a work day
	std::set<entt::entity> stopped {};
	std::set<entt::entity> worked {};
	std::map<entt::entity, u32> lunched {};
	std::set<entt::entity> ate {};
	std::set<entt::entity> returned {};
	// after a day of rest
	u64 const day = csim::skCalendarTicksPerDay;
	for (u64 tick = 0u; tick < day * 2u; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);
		if (tick < day) { continue; }
		for (entt::entity const character : csim::scenario_characters(scenario)) {
			auto const & activity = (
				registry.get<csim::CharacterComponentActivity>(character)
			);
			if (activity.kind == csim::CharacterActivityKind::Working) {
				worked.emplace(character);
				if (lunched.contains(character)) { returned.emplace(character); }
			}
			std::optional<csim::CharacterAgendaEntry> const entry = (
				registry.get<csim::CharacterComponentAgenda>(character)
				.agendaAtTimestamp({ tick })
			);
			bool const there = entry && csim::zone_region_contains(
				entry->region,
				registry.get<csim::CharacterComponentPosition>(character).value
			);
			if (!there) { continue; }
			if (entry->purpose == csim::CharacterAgendaPurpose::Errand) {
				stopped.emplace(character);
			}
			if (entry->purpose == csim::CharacterAgendaPurpose::Lunch) {
				lunched.emplace(
					character,
					static_cast<u32>(tick % day / csim::skCalendarTicksPerHour)
				);
				if (activity.kind == csim::CharacterActivityKind::Eating) {
					ate.emplace(character);
				}
			}
		}
	}

	// check
	MESSAGE(
		"worked ", worked.size(), ", lunched ", lunched.size(), ", ate ",
		ate.size(), ", returned ", returned.size(), ", stopped ", stopped.size()
	);
	CHECK(stopped.size() > 20u);
	CHECK(lunched.size() * 100u > worked.size() * 25u);
	CHECK(lunched.size() * 100u < worked.size() * 65u);
	CHECK(returned.size() * 10u > lunched.size() * 8u);
	CHECK(!ate.empty());

	// -- at all sorts of hours
	std::set<u32> hours {};
	for (auto const & [character, hour] : lunched) { hours.emplace(hour); }
	CHECK(hours.size() >= 4u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
