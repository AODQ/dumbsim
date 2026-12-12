#include <render/activity-text.hpp>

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
		text += render_action_text(kind);
	}
	return text;
}
