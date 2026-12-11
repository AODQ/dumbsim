#include <render/activity-text.hpp>

auto csim::render_activity_text(
	CharacterActivityKind const kind
) -> std::string_view
{
	switch (kind) {
		case CharacterActivityKind::Idle: return "";
		case CharacterActivityKind::Eating: return "*eating*";
		case CharacterActivityKind::Shopping: return "*shopping*";
		case CharacterActivityKind::Working: return "*working*";
		case CharacterActivityKind::Robbing: return "*robbing*";
		case CharacterActivityKind::PassedOut: return "*passed out*";
		case CharacterActivityKind::Sleeping: return "*sleeping*";
	}
	return "";
}
