#pragma once

#include <sim/calendar.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <srat/core-array.hpp>

#include <optional>
#include <unordered_map>
#include <vector>

struct ImNodesEditorContext;

// -----------------------------------------------------------------------------
// -- police panels
// -----------------------------------------------------------------------------
// the case list, and the evidence board where the player judges a case

namespace csim
{
	// how the player has a case's board laid out and filtered
	struct AppPoliceBoardState {
		// owns where each node was dragged to
		ImNodesEditorContext * editor { nullptr };
		// nodes already given a place, and where each column goes on from
		std::vector<int> placed {};
		srat::array<f32, 3> columnEnds {{ 0.0f, 0.0f, 0.0f }};
		// nodes the player hid
		std::vector<int> hidden {};
		// the person everything but their own evidence is hidden for, if any
		std::optional<u32> isolated {};
		// shows id checks, records and the like
		bool routine { false };
	};

	struct AppPoliceState {
		// the case the evidence board shows
		std::optional<u32> selectedCase {};
		// shows who really did it, for debugging
		bool revealTruth { false };
		// the evidence board was asked to come to the front
		bool focusBoard { false };
		// each case's board, by case
		std::unordered_map<u32, AppPoliceBoardState> boards {};
	};

	struct AppPolicePanelInfo {
		entt::registry & registry;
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
