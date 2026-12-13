#include <render/activity-text.hpp>

#include <sim/character-communication.hpp>
#include <sim/character-name.hpp>
#include <sim/comms.hpp>

#include <format>

// returns who or what the channel reaches, as seen from the character
static
auto impl_activity_channel_text(
	entt::registry const & registry,
	entt::entity const character,
	csim::CommsChannel const channel
) -> std::string
{
	if (!csim::comms_channel_valid(channel)) { return "nobody"; }
	switch (csim::comms_channel_kind(channel)) {
		case csim::CommsChannelKind::Home: return "family";
		case csim::CommsChannelKind::Direct:
			// -- whoever else is in it
			for (
				entt::entity const member
				: csim::comms_channel_members(channel)
			) {
				if (member == character || !registry.valid(member)) { continue; }
				auto const * const name = (
					registry.try_get<csim::CharacterComponentName>(member)
				);
				if (name) { return csim::character_name_text(name->value); }
			}
			return "someone";
		case csim::CommsChannelKind::Service:
		case csim::CommsChannelKind::Radio:
			break;
	}
	return std::string { csim::comms_channel_name(channel) };
}

// returns what the character is doing on its phone, and with whom
static
auto impl_activity_phone_text(
	entt::registry const & registry,
	entt::entity const character
) -> std::string
{
	auto const * const comms = (
		registry.try_get<csim::CharacterComponentComms>(character)
	);
	if (!comms || comms->steps.empty()) { return "*texting*"; }
	csim::CharacterPhoneStep const & step = comms->steps[0];
	std::string const who = (
		impl_activity_channel_text(registry, character, step.channel)
	);
	return std::format(
		"*{} {}*",
		step.kind == csim::CharacterPhoneStepKind::Write
		? "texting"
		: "reading texts from",
		who
	);
}

auto csim::render_action_text(
	CharacterActionKind const kind
) -> std::string_view
{
	switch (kind) {
		case CharacterActionKind::Eating: return "*eating*";
		case CharacterActionKind::Shopping: return "*shopping*";
		case CharacterActionKind::Working: return "*working*";
		case CharacterActionKind::Sleeping: return "*sleeping*";
		case CharacterActionKind::PassedOut: return "*passed out*";
		case CharacterActionKind::Robbing: return "*robbing*";
		case CharacterActionKind::Tailing: return "*tailing*";
		case CharacterActionKind::Casing: return "*casing*";
		case CharacterActionKind::LookingAround: return "*looking around*";
		case CharacterActionKind::Peeking: return "*peeking in*";
		case CharacterActionKind::TryingDoor: return "*trying the door*";
		case CharacterActionKind::PickingLock: return "*picking the lock*";
		case CharacterActionKind::Texting: return "*texting*";
	}
	return "";
}

auto csim::render_character_actions_text(
	entt::registry const & registry,
	entt::entity const character
) -> std::string
{
	CharacterActions const actions = character_actions(registry, character);
	std::string text {};
	for (CharacterActionKind const kind : actions.items()) {
		if (!text.empty()) { text += '\n'; }
		if (kind == CharacterActionKind::Texting) {
			text += impl_activity_phone_text(registry, character);
			continue;
		}
		text += render_action_text(kind);
	}
	return text;
}
