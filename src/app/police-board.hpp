#pragma once

#include <app/police-panel.hpp>

#include <api/police.hpp>
#include <police/police.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- police board
// -----------------------------------------------------------------------------
// the evidence board of a case: people, what was said and places, drawn as
//   boxes with straight lines between them, about the suspect picked, and a
//   timeline of it under it

namespace csim
{
	// draws the case's board, the size given
	auto app_police_board(
		AppPolicePanelInfo const & info,
		logic::PoliceCase const & policeCase,
		ImVec2 const size
	) -> void;

	// draws the case's timeline, filling the width
	auto app_police_timeline(
		AppPolicePanelInfo const & info,
		logic::PoliceCase const & policeCase
	) -> void;

	// returns what a node of the board is called, for lists of them
	[[nodiscard]]
	auto app_police_board_label(
		AppPolicePanelInfo const & info,
		logic::PoliceCase const & policeCase,
		int const node
	) -> std::string;

	// returns the statements a node of the board stands for, none unless it
	//   is a statement
	[[nodiscard]]
	auto app_police_board_statements(
		AppPolicePanelInfo const & info,
		logic::PoliceCase const & policeCase,
		int const node
	) -> std::vector<u32>;

	// returns the person the police make the case against, or suspect most
	[[nodiscard]]
	auto app_police_primary(
		logic::PoliceCase const & policeCase
	) -> std::optional<u32>;

	// returns what a place is called, by its address or whose home it is
	[[nodiscard]]
	auto app_police_place_label(
		entt::registry const & registry,
		api::Place const place
	) -> std::string;

	// forgets every board
	auto app_police_boards_destroy(AppPoliceState & state) -> void;
}
