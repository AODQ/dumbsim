#pragma once

#include <app/police-panel.hpp>

#include <police/police.hpp>

// -----------------------------------------------------------------------------
// -- police board
// -----------------------------------------------------------------------------
// the evidence board of a case as a node graph: people, what was said and
//   places, linked by why they belong together. Anything can be hidden with
//   its eye, and a person isolated to see only what touches them

namespace csim
{
	// draws the case's board, filling what is left of the window
	auto app_police_board(
		AppPolicePanelInfo const & info,
		logic::PoliceCase const & policeCase
	) -> void;

	// frees every board, and the node graph library with them
	auto app_police_boards_destroy(AppPoliceState & state) -> void;
}
