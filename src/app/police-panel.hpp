#pragma once

#include <sim/calendar.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- police panels
// -----------------------------------------------------------------------------
// the case list, and the evidence board where the player judges a case

namespace csim
{
	struct AppPoliceState {
		// the case the evidence board shows
		std::optional<u32> selectedCase {};
		// shows who really did it, for debugging
		bool revealTruth { false };
		// the evidence board was asked to come to the front
		bool focusBoard { false };
	};

	struct AppPolicePanelInfo {
		entt::registry const & registry;
		CalendarTimestamp now;
		AppPoliceState & state;
		// set to whoever was clicked on
		std::optional<entt::entity> & select;
	};

	// lists cases waiting for a verdict, being worked, and retired
	auto app_panel_cases(AppPolicePanelInfo const & info) -> void;

	// shows the selected case's people, statements and places, and lets the
	//   player decide it
	auto app_panel_evidence(AppPolicePanelInfo const & info) -> void;
}
