#include <scenario/scenario.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/faith.hpp>
#include <sim/household.hpp>
#include <sim/match.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <set>

// the first day of rest after the start of the game
static constexpr u64 skTestRestDay = csim::skCalendarDaysPerWeek;

// -----------------------------------------------------------------------------
// -- matches
// -----------------------------------------------------------------------------

TEST_CASE("match [everyone plays once a week, someone else each time]") {
	// arrange
	csim::matches_clear();
	csim::match_field_add({});
	csim::match_field_add({});
	for (u32 index = 0u; index < 6u; ++index) {
		(void)csim::team_create("team");
	}

	// check
	std::set<std::pair<u64, u64>> pairs {};
	for (u64 week = 0u; week < 5u; ++week) {
		std::vector<csim::Match> const matches = (
			csim::matches_on_day(
				skTestRestDay + week * csim::skCalendarDaysPerWeek
			)
		);
		REQUIRE(matches.size() == 3u);
		std::set<u64> playing {};
		for (csim::Match const & match : matches) {
			playing.emplace(match.home.id);
			playing.emplace(match.away.id);
			auto const [low, high] = std::minmax(match.home.id, match.away.id);
			pairs.emplace(low, high);
		}
		CHECK(playing.size() == 6u);

		// -- two at a time, on the two fields
		CHECK(matches[0].start == matches[1].start);
		CHECK(matches[2].start >= matches[0].end);
	}
	CHECK(pairs.size() == 15u);


	// -- and a few play on every evening in between
	for (u64 day = 1u; day < csim::skCalendarDaysPerWeek; ++day) {
		std::vector<csim::Match> const evening = csim::matches_on_day(day);
		CHECK(evening.size() == 2u);
		CHECK(csim::calendar_date(evening[0].start).hour >= 18u);
	}

	csim::matches_clear();
	CHECK(csim::teams().empty());
}

// -----------------------------------------------------------------------------
// -- town
// -----------------------------------------------------------------------------

struct TestRestDay {
	entt::registry registry;
	csim::Schedule schedule;
	csim::Scenario scenario;
	csim::Executor executor;
};

static
auto test_rest_day_create(TestRestDay & town) -> void
{
	town.schedule = csim::schedule_create();
	town.scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = town.registry,
				.schedule = town.schedule,
				.worldSeed = 1u,
			}
		)
	);
	town.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		)
	);
}

static
auto test_rest_day_destroy(TestRestDay & town) -> void
{
	csim::executor_destroy(town.executor);
	csim::scenario_destroy(town.scenario);
	csim::schedule_destroy(town.schedule);
}

TEST_CASE("faith [shared by the household, and felt about the others]") {
	// arrange
	TestRestDay town;
	test_rest_day_create(town);

	// check
	std::set<csim::Faith> faiths {};
	for (csim::Household const household : csim::households()) {
		std::set<csim::Faith> own {};
		for (entt::entity const member : csim::household_members(household)) {
			csim::Faith const faith = (
				town.registry.get<csim::CharacterComponentFaith>(member).faith
			);
			own.emplace(faith);
			if (faith == csim::Faith::None) { continue; }
			auto const & memory = (
				town.registry.get<csim::CharacterComponentMemory>(member)
			);
			CHECK(memory.liking(faith) > 0);
			csim::Faith const other = (
				faith == csim::Faith::Hearth
				? csim::Faith::Tide
				: csim::Faith::Hearth
			);
			CHECK(memory.liking(other) <= 0);
		}
		CHECK(own.size() == 1u);
		faiths.insert(own.begin(), own.end());
	}
	CHECK(faiths.size() == 4u);

	test_rest_day_destroy(town);
}

TEST_CASE("match [the town worships, plays and watches on the rest day]") {
	// arrange
	TestRestDay town;
	test_rest_day_create(town);
	entt::registry const & registry = town.registry;
	csim::Match const match = csim::matches_on_day(skTestRestDay)[0];

	// act
	// -- a whole day, the last of the week
	usize worshipping = 0u;
	usize playing = 0u;
	usize watching = 0u;
	csim::CalendarTimestamp const start = csim::calendar_day_start(skTestRestDay);
	csim::CalendarTimestamp const end = match.end + csim::calendar_minutes(1u);
	for (
		csim::CalendarTimestamp now = csim::calendar_day_start(skTestRestDay - 1u);
		now <= end;
		now = now + csim::CalendarDuration { 1u }
	) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = town.schedule,
				.executor = town.executor,
				.registry = town.registry,
				.timestamp = now,
			}
		);
		if (now < start || now.tick % 60u != 30u) { continue; }

		// -- where everyone who is meant to be somewhere is
		usize inChurch = 0u;
		usize onPitch = 0u;
		usize inStands = 0u;
		for (
			entt::entity const character
			: csim::scenario_characters(town.scenario)
		) {
			std::optional<csim::CharacterAgendaEntry> const entry = (
				registry.get<csim::CharacterComponentAgenda>(character)
				.agendaAtTimestamp(now)
			);
			bool const there = (
				entry
				&& csim::zone_region_contains(
					entry->region,
					registry.get<csim::CharacterComponentPosition>(character).value
				)
			);
			if (!there) { continue; }
			using Purpose = csim::CharacterAgendaPurpose;
			inChurch += entry->purpose == Purpose::Worship ? 1u : 0u;
			onPitch += entry->purpose == Purpose::Play ? 1u : 0u;
			inStands += entry->purpose == Purpose::Watch ? 1u : 0u;
		}
		worshipping = std::max(worshipping, inChurch);
		playing = std::max(playing, onPitch);
		watching = std::max(watching, inStands);
	}

	// check
	CHECK(worshipping >= 20u);
	CHECK(playing >= csim::skTeamPlayers);
	CHECK(watching >= 10u);

	test_rest_day_destroy(town);
}
