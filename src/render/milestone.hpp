#pragma once

#include <sim/calendar.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-crime.hpp>
#include <sim/conversation.hpp>

#include <entt/entity/registry.hpp>

#include <string>

// -----------------------------------------------------------------------------
// -- milestone
// -----------------------------------------------------------------------------
// moments in a character's day worth stopping to look at

namespace csim
{
	// what a character was up to at some moment
	struct RenderMilestoneState {
		Conversation conversation {};
		// entt::null when not following anyone
		entt::entity following { entt::null };
		CharacterActivityKind activity { CharacterActivityKind::Idle };
		BurglarStage burglar { BurglarStage::None };
		// the agenda entry in progress, if any
		bool planned { false };
		CharacterAgendaPurpose purpose {};
		CalendarTimestamp plannedStart {};
		// got to where it takes place
		bool arrived { false };
	};

	// returns what the character is up to, following its state before
	[[nodiscard]]
	auto render_milestone_state(
		entt::registry const & registry,
		entt::entity const character,
		CalendarTimestamp const now,
		RenderMilestoneState const & before
	) -> RenderMilestoneState;

	// returns what is worth stopping for, empty when nothing is
	[[nodiscard]]
	auto render_milestone_text(
		RenderMilestoneState const & before,
		RenderMilestoneState const & after
	) -> std::string;
}
