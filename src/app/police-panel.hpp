#pragma once

#include <sim/calendar.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <imgui.h>

#include <srat/core-array.hpp>

#include <optional>
#include <unordered_map>
#include <vector>


// -----------------------------------------------------------------------------
// -- police panels
// -----------------------------------------------------------------------------
// the case list, and the evidence board where the player judges a case

namespace csim
{
	// how the player has a case's board laid out and filtered
	struct AppPoliceBoardState {
		// where each node's top left corner is, in board units, by node
		std::unordered_map<int, ImVec2> positions {};
		// lays every node out in columns again on the next frame
		bool relayout { true };
		ImVec2 pan { 24.0f, 24.0f };
		f32 zoom { 1.0f };
		// faded, still drawn faintly, and closed, not drawn at all
		std::vector<int> faded {};
		std::vector<int> closed {};
		// the suspect the board is about, a person of the case, if any
		std::optional<u32> suspect {};
		bool suspectChosen { false };
		// shows id checks, records and the like
		bool routine { false };
		// the node being dragged, the edge whose reason is shown, if any
		int dragging { 0 };
		int shownLink { -1 };
		// the node and the timeline slice under the mouse last frame, each
		//   lit up in the other
		int hoveredNode { 0 };
		std::optional<i64> hoveredSlice {};
		// asked for: a node to bring into the middle of the board, and a slice
		//   of the timeline to scroll to
		int centreOn { 0 };
		std::optional<i64> scrollToSlice {};
		// the node last clicked, whose radio lines are lit up, and whether to
		//   scroll the radio to them
		int selectedNode { 0 };
		bool showOnRadio { false };
		// the slice whose list is open, and the slice last gone to
		std::optional<i64> openSlice {};
		std::optional<i64> focusSlice {};
		ImVec2 canvasSize { 0.0f, 0.0f };
		// the timeline's zoom, as how wide an hour is drawn, nothing until
		//   it is first fitted to the case, and how far it is dragged along
		std::optional<f32> timelineHour {};
		f32 timelinePan { 0.0f };
	};

	struct AppPoliceState {
		// the case the evidence board shows
		std::optional<u32> selectedCase {};
		// shows who really did it, for debugging
		bool revealTruth { false };
		// the evidence board was asked to come to the front
		bool focusBoard { false };
		// the evidence board window is open
		bool boardOpen { true };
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
