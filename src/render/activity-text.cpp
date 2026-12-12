#include <render/activity-text.hpp>

#include <sim/character-burglary.hpp>
#include <sim/crime-plan.hpp>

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

auto csim::render_character_text(
	entt::registry const & registry,
	entt::entity const character
) -> std::string_view
{
	auto const * const activity = (
		registry.try_get<CharacterComponentActivity>(character)
	);
	if (activity) {
		std::string_view const text = render_activity_text(activity->kind);
		if (!text.empty()) { return text; }
	}
	auto const * const burglar = (
		registry.try_get<CharacterComponentBurglar>(character)
	);
	if (burglar == nullptr) { return ""; }
	if (burglar->stage == BurglarStage::Tailing) { return "*tailing*"; }
	if (burglar->lurking) { return "*casing*"; }
	if (burglar->stage != BurglarStage::Set) { return ""; }

	// -- the step of the plan under way
	CrimePlan const & plan = burglar->plan;
	if (plan.current >= plan.steps.size()) { return ""; }
	switch (plan.steps[plan.current].kind) {
		case CrimePlanStepKind::LookAround: return "*looking around*";
		case CrimePlanStepKind::Peek: return "*peeking in*";
		case CrimePlanStepKind::TryDoor: return "*trying the door*";
		case CrimePlanStepKind::PickLock: return "*picking the lock*";
		default: return "";
	}
}
