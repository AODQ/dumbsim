#include <sim/character-activity.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/memory-tie.hpp>

#include <doctest/doctest.h>

TEST_CASE("character intoxication [a hangover follows once sober]") {
	entt::registry registry;
	entt::entity const character = registry.create();
	auto & intoxication = (
		registry.emplace<csim::CharacterComponentIntoxication>(
			character,
			csim::CharacterComponentIntoxication { .level = 400u }
		)
	);
	intoxication.hangover = 500u;
	CHECK_FALSE(csim::character_hungover(registry, character));
	intoxication.level = 0u;
	CHECK(csim::character_hungover(registry, character));
	CHECK(
		csim::character_personality(registry, character).patience
		< csim::character_personality_base(registry, character).patience
	);
}

TEST_CASE("character activity [nobody passed out notices anything]") {
	using Kind = csim::CharacterActivityKind;
	CHECK(csim::character_activity_unconscious(Kind::PassedOut));
	CHECK(csim::character_activity_unconscious(Kind::Sleeping));
	CHECK_FALSE(csim::character_activity_unconscious(Kind::Idle));
}

TEST_CASE("memory tie [passing out costs more than being drunk]") {
	auto const cost = [](csim::MemoryAction const action) {
		return static_cast<i32>(csim::memory_action_effects(action)[0].change);
	};
	CHECK(cost(csim::MemoryAction::PassedOut) < 0);
	CHECK(
		cost(csim::MemoryAction::PassedOut) < cost(csim::MemoryAction::Drunk)
	);
}

TEST_CASE("character memory [remembers what it told others for a while]") {
	// arrange
	csim::CharacterComponentMemory memory {};
	csim::MemoryReport report {};
	report.action = csim::MemoryAction::Drunk;
	report.actorCount = 1u;
	report.timestamp = { 10u };
	csim::MemoryReport other = report;
	other.timestamp = { 20u };
	csim::CalendarDuration const apart = csim::calendar_hours(4u);

	// act
	memory.recordTold(report, { 100u });

	// check
	csim::CalendarTimestamp const told { 100u };
	CHECK(memory.toldWithin(report, apart, told + csim::calendar_hours(3u)));
	CHECK_FALSE(
		memory.toldWithin(report, apart, told + csim::calendar_hours(5u))
	);
	CHECK_FALSE(memory.toldWithin(other, apart, told));
}
