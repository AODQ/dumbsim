#include <sim/conversation.hpp>

#include <doctest/doctest.h>

#include <vector>

static
auto test_conversation_create() -> csim::Conversation
{
	return csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = { 10u },
			.firstTurnDue = { 12u },
			.footprint = {
				.zone = {},
				.bounds = { .min = { 3, 4 }, .max = { 6, 7 } },
			},
		}
	);
}

static
auto test_participants(
	csim::Conversation const conversation
) -> std::vector<entt::entity>
{
	srat::slice<entt::entity const> const participants = (
		csim::conversation_participants(conversation)
	);
	return std::vector<entt::entity>(participants.begin(), participants.end());
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

TEST_CASE("conversation [active in creation order until destroyed]") {
	// arrange
	csim::Conversation const a = test_conversation_create();
	csim::Conversation const b = test_conversation_create();

	// check
	srat::slice<csim::Conversation const> active = csim::conversations_active();
	REQUIRE(active.size() >= 2u);
	CHECK(active[active.size() - 2u].id == a.id);
	CHECK(active[active.size() - 1u].id == b.id);

	// act
	csim::conversation_destroy(a);

	// check
	CHECK_FALSE(csim::conversation_valid(a));
	active = csim::conversations_active();
	CHECK(active[active.size() - 1u].id == b.id);
	for (csim::Conversation const conversation : active) {
		CHECK(conversation.id != a.id);
	}

	csim::conversation_destroy(b);
}

TEST_CASE("conversation [starts with its creation and first turn timestamps]") {
	csim::Conversation const conversation = test_conversation_create();
	CHECK(csim::conversation_started(conversation).tick == 10u);
	CHECK(csim::conversation_turn_due(conversation).tick == 12u);
	CHECK(csim::conversation_turn_count(conversation) == 0u);
	csim::ConversationFootprint const footprint = (
		csim::conversation_footprint(conversation)
	);
	CHECK(footprint.bounds.min == i32v2 { 3, 4 });
	CHECK(csim::conversation_center_doubled(conversation) == i32v2 { 9, 11 });
	csim::conversation_destroy(conversation);
}

// -----------------------------------------------------------------------------
// -- participants and turns
// -----------------------------------------------------------------------------

TEST_CASE("conversation [participants in joining order]") {
	// arrange
	csim::Conversation const conversation = test_conversation_create();
	entt::entity const a { 5u };
	entt::entity const b { 2u };
	entt::entity const c { 9u };

	// act
	csim::conversation_enter(conversation, a);
	csim::conversation_enter(conversation, b);
	csim::conversation_enter(conversation, c);
	csim::conversation_exit(conversation, b);

	// check
	CHECK(test_participants(conversation) == std::vector<entt::entity> { a, c });

	csim::conversation_destroy(conversation);
}

TEST_CASE("conversation [turns go round in joining order]") {
	// arrange
	csim::Conversation const conversation = test_conversation_create();
	entt::entity const a { 1u };
	entt::entity const b { 2u };
	entt::entity const c { 3u };
	csim::conversation_enter(conversation, a);
	csim::conversation_enter(conversation, b);
	csim::conversation_enter(conversation, c);

	// check
	std::vector<entt::entity> speakers;
	for (u64 turn = 0u; turn < 4u; ++turn) {
		speakers.emplace_back(csim::conversation_turn_speaker(conversation));
		csim::conversation_turn_advance(conversation, { 20u + turn });
	}
	CHECK(speakers == std::vector<entt::entity> { a, b, c, a });
	CHECK(csim::conversation_turn_count(conversation) == 4u);
	CHECK(csim::conversation_turn_due(conversation).tick == 23u);

	csim::conversation_destroy(conversation);
}

TEST_CASE("conversation [exiting keeps the turn with the same speaker]") {
	// arrange
	csim::Conversation const conversation = test_conversation_create();
	entt::entity const a { 1u };
	entt::entity const b { 2u };
	entt::entity const c { 3u };
	csim::conversation_enter(conversation, a);
	csim::conversation_enter(conversation, b);
	csim::conversation_enter(conversation, c);
	csim::conversation_turn_advance(conversation, { 11u });
	csim::conversation_turn_advance(conversation, { 12u });
	REQUIRE(csim::conversation_turn_speaker(conversation) == c);

	// act
	csim::conversation_exit(conversation, a);

	// check
	CHECK(csim::conversation_turn_speaker(conversation) == c);

	csim::conversation_destroy(conversation);
}

TEST_CASE("conversation [the speaker exiting passes the turn on]") {
	// arrange
	csim::Conversation const conversation = test_conversation_create();
	entt::entity const a { 1u };
	entt::entity const b { 2u };
	csim::conversation_enter(conversation, a);
	csim::conversation_enter(conversation, b);
	csim::conversation_turn_advance(conversation, { 11u });
	REQUIRE(csim::conversation_turn_speaker(conversation) == b);

	// act
	csim::conversation_exit(conversation, b);

	// check
	CHECK(csim::conversation_turn_speaker(conversation) == a);

	// act
	csim::conversation_exit(conversation, a);

	// check
	entt::entity const speaker = csim::conversation_turn_speaker(conversation);
	CHECK(speaker == entt::entity { entt::null });

	csim::conversation_destroy(conversation);
}
