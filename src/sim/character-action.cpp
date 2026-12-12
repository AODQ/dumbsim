#include <sim/character-action.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-communication.hpp>
#include <sim/crime-plan.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns the action of an activity, none while idle
static
auto impl_action_of_activity(
	csim::CharacterActivityKind const kind
) -> std::optional<csim::CharacterActionKind>
{
	switch (kind) {
		case csim::CharacterActivityKind::Idle: return std::nullopt;
		case csim::CharacterActivityKind::Eating:
			return csim::CharacterActionKind::Eating;
		case csim::CharacterActivityKind::Shopping:
			return csim::CharacterActionKind::Shopping;
		case csim::CharacterActivityKind::Working:
			return csim::CharacterActionKind::Working;
		case csim::CharacterActivityKind::Sleeping:
			return csim::CharacterActionKind::Sleeping;
		case csim::CharacterActivityKind::PassedOut:
			return csim::CharacterActionKind::PassedOut;
		case csim::CharacterActivityKind::Robbing:
			return csim::CharacterActionKind::Robbing;
	}
	return std::nullopt;
}

// returns the action of the crime the character is up to, if any
static
auto impl_action_of_crime(
	entt::registry const & registry,
	entt::entity const character
) -> std::optional<csim::CharacterActionKind>
{
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(character)
	);
	if (burglar == nullptr) { return std::nullopt; }
	if (burglar->stage == csim::BurglarStage::Tailing) {
		return csim::CharacterActionKind::Tailing;
	}
	if (burglar->lurking) { return csim::CharacterActionKind::Casing; }
	if (burglar->stage != csim::BurglarStage::Set) { return std::nullopt; }

	// -- the step of the plan under way
	csim::CrimePlan const & plan = burglar->plan;
	if (plan.current >= plan.steps.size()) { return std::nullopt; }
	switch (plan.steps[plan.current].kind) {
		case csim::CrimePlanStepKind::LookAround:
			return csim::CharacterActionKind::LookingAround;
		case csim::CrimePlanStepKind::Peek:
			return csim::CharacterActionKind::Peeking;
		case csim::CrimePlanStepKind::TryDoor:
			return csim::CharacterActionKind::TryingDoor;
		case csim::CrimePlanStepKind::PickLock:
			return csim::CharacterActionKind::PickingLock;
		default: return std::nullopt;
	}
}

// -----------------------------------------------------------------------------
// -- character action
// -----------------------------------------------------------------------------

auto csim::character_actions(
	entt::registry const & registry,
	entt::entity const character
) -> CharacterActions
{
	CharacterActions actions {};
	auto const add = [&actions](CharacterActionKind const kind) {
		SRAT_ASSERT(actions.count < skCharacterActionsMax);
		actions.kinds[actions.count] = kind;
		actions.count += 1u;
	};

	// -- the main thing it is doing
	auto const * const activity = (
		registry.try_get<CharacterComponentActivity>(character)
	);
	std::optional<CharacterActionKind> const main = (
		activity
		? impl_action_of_activity(activity->kind)
		: std::nullopt
	);
	std::optional<CharacterActionKind> const crime = (
		main ? std::nullopt : impl_action_of_crime(registry, character)
	);
	if (main) { add(*main); }
	if (crime) { add(*crime); }

	// -- and on top of it
	if (character_phone_busy(registry, character)) {
		add(CharacterActionKind::Texting);
	}
	return actions;
}
