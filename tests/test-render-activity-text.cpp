#include <render/activity-text.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-name.hpp>
#include <sim/comms.hpp>

#include <doctest/doctest.h>

#include <string>

// -----------------------------------------------------------------------------
// -- texting
// -----------------------------------------------------------------------------

// returns a character with a name and a phone
static
auto test_texter(
	entt::registry & registry,
	u16 const family
) -> entt::entity
{
	entt::entity const character = registry.create();
	registry.emplace<csim::CharacterComponentName>(
		character,
		csim::CharacterComponentName {
			.value = { .given = 0u, .family = family },
		}
	);
	registry.emplace<csim::CharacterComponentComms>(
		character,
		csim::CharacterComponentComms { .nextCheck = { 0u }, .hours = {} }
	);
	return character;
}

// puts a step on the character's phone
static
auto test_phone_step(
	entt::registry & registry,
	entt::entity const character,
	csim::CharacterPhoneStepKind const kind,
	csim::CommsChannel const channel
) -> void
{
	auto & comms = registry.get<csim::CharacterComponentComms>(character);
	comms.steps.clear();
	comms.steps.emplace_back(
		csim::CharacterPhoneStep {
			.kind = kind,
			.channel = channel,
			.content = {
				.kind = csim::CommunicationKind::SmallTalk,
				.plan = {},
			},
			.replyTo = csim::skCommsMessageSentinel,
		}
	);
}

TEST_CASE("activity text [says who someone is texting]") {
	// arrange
	entt::registry registry;
	entt::entity const sender = test_texter(registry, 0u);
	entt::entity const friendly = test_texter(registry, 1u);
	csim::CommsChannel const direct = csim::comms_channel_create(
		csim::CommsChannelCreateInfo {
			.name = "between them",
			.kind = csim::CommsChannelKind::Direct,
		}
	);
	csim::comms_channel_member_add(direct, sender);
	csim::comms_channel_member_add(direct, friendly);
	csim::CommsChannel const service = csim::comms_channel_create(
		csim::CommsChannelCreateInfo {
			.name = "police tip line",
			.kind = csim::CommsChannelKind::Service,
			.open = true,
		}
	);
	std::string const friendName = csim::character_name_text(
		registry.get<csim::CharacterComponentName>(friendly).value
	);

	// act, assert
	// -- the other one of a direct conversation
	test_phone_step(
		registry,
		sender,
		csim::CharacterPhoneStepKind::Write,
		direct
	);
	CHECK(
		csim::render_character_actions_text(registry, sender)
		== "*texting " + friendName + "*"
	);

	// -- a service by its name, and reading rather than writing
	test_phone_step(
		registry,
		sender,
		csim::CharacterPhoneStepKind::Write,
		service
	);
	CHECK(
		csim::render_character_actions_text(registry, sender)
		== "*texting police tip line*"
	);
	test_phone_step(
		registry,
		sender,
		csim::CharacterPhoneStepKind::Read,
		direct
	);
	CHECK(
		csim::render_character_actions_text(registry, sender)
		== "*reading texts from " + friendName + "*"
	);

	csim::comms_channel_destroy(direct);
	csim::comms_channel_destroy(service);
}
