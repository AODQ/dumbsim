#include <sim/memory-event.hpp>

#include <doctest/doctest.h>

static
auto test_event_create(u64 const tick) -> csim::MemoryEvent
{
	return csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = csim::MemoryAction::Argument,
			.actorCount = 2u,
			.actors = { entt::entity { 1u }, entt::entity { 2u }, entt::null },
			.place = {},
			.timestamp = { tick },
		}
	);
}

TEST_CASE("memory event [listed in order until destroyed]") {
	// arrange
	csim::memory_events_clear();
	csim::MemoryEvent const first = test_event_create(5u);
	csim::MemoryEvent const second = test_event_create(8u);

	// check
	REQUIRE(csim::memory_events().size() == 2u);
	CHECK(csim::memory_events()[0] == first);
	CHECK(csim::memory_events()[1] == second);
	CHECK(csim::memory_event_info(second).timestamp.tick == 8u);
	CHECK(csim::memory_event_info(second).actors[1] == entt::entity { 2u });

	// act
	csim::memory_event_destroy(first);

	// check
	CHECK_FALSE(csim::memory_event_valid(first));
	REQUIRE(csim::memory_events().size() == 1u);
	CHECK(csim::memory_events()[0] == second);

	csim::memory_events_clear();
	CHECK(csim::memory_events().empty());
	CHECK_FALSE(csim::memory_event_valid(second));
}

TEST_CASE("memory action [violence stands out more than talk]") {
	auto const notability = csim::memory_action_notability;
	CHECK(
		notability(csim::MemoryAction::Argument)
		> notability(csim::MemoryAction::Conversation)
	);
	CHECK(
		notability(csim::MemoryAction::Stab)
		> notability(csim::MemoryAction::Argument)
	);
}
