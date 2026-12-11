#include <render/milestone.hpp>

#include <core/core-enum.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/zone-region.hpp>

#include <optional>
#include <string_view>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns what getting to the stage of a burglary looks like, if anything
static
auto impl_milestone_burglar_text(
	csim::BurglarStage const stage
) -> std::string_view
{
	switch (stage) {
		case csim::BurglarStage::None: return "";
		case csim::BurglarStage::Tailing: return "tailing someone";
		case csim::BurglarStage::Casing: return "planning a break-in";
		case csim::BurglarStage::Set: return "picked when to break in";
		case csim::BurglarStage::Robbing: return "robbing a home";
		case csim::BurglarStage::Leaving: return "leaving a break-in";
	}
	return "";
}

// -----------------------------------------------------------------------------
// -- milestone
// -----------------------------------------------------------------------------

auto csim::render_milestone_state(
	entt::registry const & registry,
	entt::entity const character,
	CalendarTimestamp const now,
	RenderMilestoneState const & before
) -> RenderMilestoneState
{
	RenderMilestoneState state {};

	// -- company
	auto const * const talk = (
		registry.try_get<CharacterComponentConversation>(character)
	);
	if (talk) { state.conversation = talk->conversation; }
	auto const * const follow = (
		registry.try_get<CharacterComponentFollow>(character)
	);
	if (follow) { state.following = follow->target; }

	// -- activity
	auto const * const activity = (
		registry.try_get<CharacterComponentActivity>(character)
	);
	if (activity) { state.activity = activity->kind; }
	auto const * const burglar = (
		registry.try_get<CharacterComponentBurglar>(character)
	);
	if (burglar) { state.burglar = burglar->stage; }

	// -- plan
	auto const * const agenda = (
		registry.try_get<CharacterComponentAgenda>(character)
	);
	std::optional<CharacterAgendaEntry> const entry = (
		agenda ? agenda->agendaAtTimestamp(now) : std::nullopt
	);
	if (!entry) { return state; }
	state.planned = true;
	state.purpose = entry->purpose;
	state.plannedStart = entry->start;

	// -- whether it got there, even if it stepped away since
	bool const same = (
		before.planned
		&& before.purpose == state.purpose
		&& before.plannedStart == state.plannedStart
	);
	bool const there = zone_region_contains(
		entry->region,
		registry.get<CharacterComponentPosition>(character).value
	);
	state.arrived = there || (same && before.arrived);
	return state;
}

auto csim::render_milestone_text(
	RenderMilestoneState const & before,
	RenderMilestoneState const & after
) -> std::string
{
	// -- crime
	if (before.burglar != after.burglar) {
		std::string_view const text = (
			impl_milestone_burglar_text(after.burglar)
		);
		if (!text.empty()) { return std::string { text }; }
	}

	// -- passing out
	bool const passesOut = (
		before.activity != after.activity
		&& after.activity == CharacterActivityKind::PassedOut
	);
	if (passesOut) { return "passed out"; }

	// -- company
	bool const talks = (
		after.conversation.id != 0u
		&& before.conversation.id != after.conversation.id
	);
	if (talks) { return "in a conversation"; }
	bool const follows = (
		after.following != entt::null && before.following != after.following
	);
	if (follows) { return "following someone"; }

	// -- getting somewhere, rather than being there when the plan starts
	bool const arrives = (
		before.planned
		&& after.planned
		&& before.plannedStart == after.plannedStart
		&& !before.arrived
		&& after.arrived
	);
	if (arrives) {
		return "arrived to " + std::string { enum_name(after.purpose) };
	}
	return "";
}
