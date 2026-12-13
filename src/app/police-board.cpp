#include <app/police-board.hpp>

#include <sim/character-name.hpp>
#include <sim/crime.hpp>
#include <sim/police.hpp>
#include <sim/world-site.hpp>

#include <imgui.h>
#include <imnodes.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace logic = csim::logic;

// node ids, by kind: people by their resolved index, statements by the first
//   of their group, places in the order the case came across them
static constexpr int skImplBoardPersonBase = 1000000;
static constexpr int skImplBoardStatementBase = 2000000;
static constexpr int skImplBoardPlaceBase = 3000000;

// where each column starts across, and how far apart nodes start out
static constexpr srat::array<f32, 3> skImplBoardColumnX {{
	0.0f, 380.0f, 760.0f,
}};
static constexpr f32 skImplBoardGap = 24.0f;

// how wide the text in a node may run
static constexpr f32 skImplBoardTextWidth = 220.0f;

namespace
{
	struct ImplBoardNode {
		int id;
		logic::PoliceNodeKind kind;
		// the resolved person, for people
		u32 person { logic::skPoliceNone };
		// every statement folded into it, for statements
		std::vector<u32> statements {};
		// for places
		csim::api::Place place { 0u };
		// id checks, records and the like
		bool routine { false };
		bool visible { true };
	};

	struct ImplBoardLink {
		int id;
		int from;
		int to;
		logic::PoliceLinkReason reason;
		i32 weight;
		bool visible { true };
	};

	struct ImplBoard {
		std::vector<ImplBoardNode> nodes {};
		std::vector<ImplBoardLink> links {};

		[[nodiscard]]
		auto node(int const id) -> ImplBoardNode *
		{
			for (ImplBoardNode & each : nodes) {
				if (each.id == id) { return &each; }
			}
			return nullptr;
		}
	};
}

static
auto impl_board_pin_in(int const node) -> int { return node * 2; }

static
auto impl_board_pin_out(int const node) -> int { return node * 2 + 1; }

static
auto impl_board_column(logic::PoliceNodeKind const kind) -> u32
{
	switch (kind) {
		case logic::PoliceNodeKind::Person: return 0u;
		case logic::PoliceNodeKind::Statement: return 1u;
		case logic::PoliceNodeKind::Place: return 2u;
	}
	return 0u;
}

// returns true if the statement is routine, which is hidden unless asked for
static
auto impl_board_routine(logic::PoliceStatementKind const kind) -> bool
{
	return (
		kind == logic::PoliceStatementKind::IdChecked
		|| kind == logic::PoliceStatementKind::NothingSeen
		|| kind == logic::PoliceStatementKind::Records
	);
}

// returns true if the link only says where someone belongs, which doesn't keep
//   anyone on the board on its own
static
auto impl_board_belonging(logic::PoliceLinkReason const reason) -> bool
{
	return (
		reason == logic::PoliceLinkReason::LivesAt
		|| reason == logic::PoliceLinkReason::WorksAt
	);
}

static
auto impl_board_score(
	logic::PoliceCase const & policeCase,
	u32 const person
) -> std::optional<i32>
{
	auto const it = std::ranges::find(
		policeCase.suspects,
		person,
		&logic::PoliceSuspect::person
	);
	if (it == policeCase.suspects.end()) { return std::nullopt; }
	return it->score;
}

static
auto impl_board_place_name(csim::api::Place const place) -> std::string
{
	csim::WorldSite const site = csim::police_site_of(place);
	if (!csim::world_site_valid(site)) { return "somewhere"; }
	return std::string { csim::world_site_name(site) };
}

static
auto impl_board_real_name(
	entt::registry const & registry,
	entt::entity const character
) -> std::string
{
	if (character == entt::null || !registry.valid(character)) {
		return "nobody";
	}
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(character)
	);
	return name ? csim::character_name_text(name->value) : "someone";
}

static
auto impl_board_thief(logic::PoliceCase const & policeCase) -> entt::entity
{
	u32 const crime = csim::police_case_crime(policeCase.id);
	if (crime >= csim::crimes().size()) { return entt::null; }
	return csim::crimes()[crime].thief;
}

// -----------------------------------------------------------------------------
// -- building the board
// -----------------------------------------------------------------------------

// returns the node a case node stands for on the board, adding it if new
static
auto impl_board_node_of(
	ImplBoard & board,
	logic::PoliceCase const & policeCase,
	std::vector<u64> & places,
	logic::PoliceNode const node
) -> int
{
	switch (node.kind) {
		case logic::PoliceNodeKind::Person: {
			u32 const person = (
				logic::police_person_resolve(static_cast<u32>(node.index))
			);
			int const id = skImplBoardPersonBase + static_cast<int>(person);
			if (!board.node(id)) {
				board.nodes.emplace_back(
					ImplBoardNode {
						.id = id,
						.kind = node.kind,
						.person = person,
					}
				);
			}
			return id;
		}
		case logic::PoliceNodeKind::Statement: {
			// -- routine ones of a kind about the same person fold together
			u32 const index = static_cast<u32>(node.index);
			logic::PoliceStatement const & statement = (
				policeCase.statements[index]
			);
			auto const same = [&](logic::PoliceStatement const & other) {
				auto const who = [](u32 const person) {
					return (
						person == logic::skPoliceNone
						? person
						: logic::police_person_resolve(person)
					);
				};
				return (
					other.kind == statement.kind
					&& who(other.subject) == who(statement.subject)
					&& who(other.source) == who(statement.source)
				);
			};
			bool const routine = impl_board_routine(statement.kind);
			u32 first = index;
			if (routine) {
				for (u32 other = 0u; other < index; ++other) {
					if (same(policeCase.statements[other])) {
						first = other;
						break;
					}
				}
			}
			int const id = skImplBoardStatementBase + static_cast<int>(first);
			ImplBoardNode * const found = board.node(id);
			if (found) {
				if (!std::ranges::contains(found->statements, index)) {
					found->statements.emplace_back(index);
				}
				return id;
			}
			board.nodes.emplace_back(
				ImplBoardNode {
					.id = id,
					.kind = node.kind,
					.statements = { index },
					.routine = routine,
				}
			);
			return id;
		}
		case logic::PoliceNodeKind::Place: {
			auto const it = std::ranges::find(places, node.index);
			usize const at = static_cast<usize>(it - places.begin());
			if (it == places.end()) { places.emplace_back(node.index); }
			int const id = skImplBoardPlaceBase + static_cast<int>(at);
			if (!board.node(id)) {
				board.nodes.emplace_back(
					ImplBoardNode {
						.id = id,
						.kind = node.kind,
						.place = csim::api::Place { node.index },
					}
				);
			}
			return id;
		}
	}
	return 0;
}

// returns the case as a board, people folded into who they turned out to be
static
auto impl_board_build(logic::PoliceCase const & policeCase) -> ImplBoard
{
	ImplBoard board {};
	std::vector<u64> places { policeCase.place.id };
	(void)impl_board_node_of(
		board,
		policeCase,
		places,
		{ logic::PoliceNodeKind::Place, policeCase.place.id }
	);
	for (u32 index = 0u; index < policeCase.statements.size(); ++index) {
		(void)impl_board_node_of(
			board,
			policeCase,
			places,
			{ logic::PoliceNodeKind::Statement, index }
		);
	}
	for (u32 index = 0u; index < policeCase.links.size(); ++index) {
		logic::PoliceLink const & link = policeCase.links[index];
		// -- that something happened at the scene goes without saying
		bool const scene = (
			link.reason == logic::PoliceLinkReason::At
			&& link.to.kind == logic::PoliceNodeKind::Place
			&& link.to.index == policeCase.place.id
		);
		if (scene) { continue; }
		int const from = impl_board_node_of(board, policeCase, places, link.from);
		int const to = impl_board_node_of(board, policeCase, places, link.to);
		if (from == to) { continue; }

		// -- the same link from folded statements counts once, all together
		auto const same = std::ranges::find_if(
			board.links,
			[&](ImplBoardLink const & other) {
				return (
					other.from == from
					&& other.to == to
					&& other.reason == link.reason
				);
			}
		);
		if (same != board.links.end()) {
			same->weight += link.weight;
			continue;
		}
		board.links.emplace_back(
			ImplBoardLink {
				.id = static_cast<int>(index),
				.from = from,
				.to = to,
				.reason = link.reason,
				.weight = link.weight,
			}
		);
	}
	return board;
}

// works out what shows: routine statements only when asked for, only what
//   touches the isolated person, nothing hidden, and nothing left dangling
static
auto impl_board_filter(
	ImplBoard & board,
	logic::PoliceCase const & policeCase,
	csim::AppPoliceBoardState const & state
) -> void
{
	auto const visible = [&](int const id) {
		ImplBoardNode const * const node = board.node(id);
		return node && node->visible;
	};

	// -- routine, and hidden
	for (ImplBoardNode & node : board.nodes) {
		node.visible = (
			(state.routine || !node.routine)
			&& !std::ranges::contains(state.hidden, node.id)
		);
	}

	// -- only the isolated person, what touches them, and one step on
	if (state.isolated) {
		int const self = (
			skImplBoardPersonBase + static_cast<int>(*state.isolated)
		);
		std::vector<int> keep { self };
		auto const near = [&](int const id) {
			for (ImplBoardLink const & link : board.links) {
				if (link.from == id) { keep.emplace_back(link.to); }
				if (link.to == id) { keep.emplace_back(link.from); }
			}
		};
		near(self);
		std::vector<int> const first = keep;
		for (int const id : first) {
			ImplBoardNode const * const node = board.node(id);
			if (node && node->kind == logic::PoliceNodeKind::Statement) {
				near(id);
			}
		}
		for (ImplBoardNode & node : board.nodes) {
			node.visible = node.visible && std::ranges::contains(keep, node.id);
		}
	}

	// -- statements about nobody still shown, people with nothing to show
	//   for, and places nothing leads to, go too
	for (ImplBoardNode & node : board.nodes) {
		if (!node.visible || node.kind != logic::PoliceNodeKind::Statement) {
			continue;
		}
		bool people = false;
		bool shown = false;
		for (ImplBoardLink const & link : board.links) {
			int const other = (
				link.from == node.id ? link.to
				: link.to == node.id ? link.from
				: 0
			);
			if (other < skImplBoardPersonBase) { continue; }
			if (other >= skImplBoardStatementBase) { continue; }
			people = true;
			shown = shown || visible(other);
		}
		node.visible = !people || shown;
	}
	for (ImplBoardNode & node : board.nodes) {
		if (!node.visible || node.kind == logic::PoliceNodeKind::Statement) {
			continue;
		}
		bool const kept = (
			(
				node.kind == logic::PoliceNodeKind::Person
				&& (
					impl_board_score(policeCase, node.person)
					|| state.isolated == node.person
					|| (
						policeCase.accused != logic::skPoliceNone
						&& logic::police_person_resolve(policeCase.accused)
							== node.person
					)
				)
			)
			|| (
				node.kind == logic::PoliceNodeKind::Place
				&& node.place == policeCase.place
			)
		);
		if (kept) { continue; }
		bool linked = false;
		for (ImplBoardLink const & link : board.links) {
			int const other = (
				link.from == node.id ? link.to
				: link.to == node.id ? link.from
				: 0
			);
			if (other == 0 || !visible(other)) { continue; }
			if (impl_board_belonging(link.reason) && !state.routine) {
				continue;
			}
			linked = true;
		}
		node.visible = linked;
	}
	for (ImplBoardLink & link : board.links) {
		link.visible = visible(link.from) && visible(link.to);
	}
}

// -----------------------------------------------------------------------------
// -- drawing the board
// -----------------------------------------------------------------------------

static
auto impl_board_link_color(logic::PoliceLinkReason const reason) -> ImU32
{
	switch (reason) {
		case logic::PoliceLinkReason::Said: return IM_COL32(150, 150, 150, 200);
		case logic::PoliceLinkReason::About: return IM_COL32(255, 150, 70, 230);
		case logic::PoliceLinkReason::At: return IM_COL32(120, 120, 210, 160);
		case logic::PoliceLinkReason::LivesAt:
		case logic::PoliceLinkReason::WorksAt:
			return IM_COL32(100, 200, 100, 200);
		case logic::PoliceLinkReason::NameMatches:
		case logic::PoliceLinkReason::LooksMatch:
		case logic::PoliceLinkReason::LooksLike:
			return IM_COL32(230, 230, 80, 230);
		case logic::PoliceLinkReason::Contradicts:
			return IM_COL32(255, 70, 70, 240);
		case logic::PoliceLinkReason::Corroborates:
			return IM_COL32(70, 255, 150, 240);
		case logic::PoliceLinkReason::OtherCase:
			return IM_COL32(230, 100, 230, 230);
		case logic::PoliceLinkReason::Count: break;
	}
	return IM_COL32(180, 180, 180, 200);
}

static
auto impl_board_title_color(
	ImplBoardNode const & node,
	logic::PoliceCase const & policeCase
) -> ImU32
{
	switch (node.kind) {
		case logic::PoliceNodeKind::Person: {
			// -- redder the more is held against them
			std::optional<i32> const score = (
				impl_board_score(policeCase, node.person)
			);
			f32 const heat = (
				score ? std::min(static_cast<f32>(*score) / 100.0f, 1.0f) : 0.0f
			);
			return IM_COL32(
				static_cast<int>(70.0f + heat * 150.0f),
				static_cast<int>(80.0f - heat * 40.0f),
				static_cast<int>(100.0f - heat * 60.0f),
				255
			);
		}
		case logic::PoliceNodeKind::Statement:
			return node.routine
				? IM_COL32(70, 70, 70, 255)
				: IM_COL32(110, 90, 50, 255);
		case logic::PoliceNodeKind::Place:
			return IM_COL32(50, 70, 130, 255);
	}
	return IM_COL32(80, 80, 80, 255);
}

namespace
{
	enum struct ImplIcon : u8 {
		Eye,
		Isolate,
	};
}

// draws a small icon button, returns true when clicked
static
auto impl_board_icon(
	char const * const id,
	ImplIcon const icon,
	bool const on,
	char const * const tip
) -> bool
{
	ImVec2 const size { 16.0f, 14.0f };
	bool const clicked = ImGui::InvisibleButton(id, size);
	bool const hovered = ImGui::IsItemHovered();
	ImVec2 const min = ImGui::GetItemRectMin();
	ImVec2 const center { min.x + size.x * 0.5f, min.y + size.y * 0.5f };
	ImU32 const color = (
		on ? IM_COL32(255, 210, 60, 255)
		: hovered ? IM_COL32(255, 255, 255, 255)
		: IM_COL32(190, 190, 190, 255)
	);
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	switch (icon) {
		case ImplIcon::Eye:
			draw->AddEllipse(center, { 6.5f, 3.8f }, color, 0.0f, 0, 1.5f);
			draw->AddCircleFilled(center, 2.0f, color);
			break;
		case ImplIcon::Isolate:
			draw->AddCircle(center, 5.5f, color, 0, 1.5f);
			draw->AddCircleFilled(center, 2.0f, color);
			break;
	}
	if (hovered) { ImGui::SetTooltip("%s", tip); }
	ImGui::SameLine();
	return clicked;
}

// returns a person's lines, as the police know them, with the truth if asked
static
auto impl_board_person_lines(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	ImplBoardNode const & node
) -> std::vector<std::string>
{
	std::vector<std::string> lines {};
	logic::PolicePerson const & person = logic::police_people()[node.person];
	std::optional<i32> const score = impl_board_score(policeCase, node.person);
	if (score) { lines.emplace_back(std::format("suspected: {}", *score)); }
	bool const accused = (
		policeCase.accused != logic::skPoliceNone
		&& logic::police_person_resolve(policeCase.accused) == node.person
	);
	if (accused) { lines.emplace_back("the case is made against them"); }
	entt::entity const entity = (
		person.id ? csim::police_entity_of(*person.id) : entt::null
	);
	std::string tags {};
	if (person.id) { tags += "id seen  "; }
	if (person.officer) { tags += "officer  "; }
	if (person.home && *person.home == policeCase.place) {
		tags += "lives there  ";
	}
	bool const held = entity != entt::null && std::ranges::any_of(
		csim::police_custody(),
		[&](csim::PoliceCustody const & custody) {
			return custody.entity == entity;
		}
	);
	if (held) { tags += "held  "; }
	if (!tags.empty()) { lines.emplace_back(tags); }
	if (person.looks.count() > 0u && !person.name) {
		lines.emplace_back(
			std::format("{} things known of their looks", person.looks.count())
		);
	}
	if (info.state.revealTruth && entity != entt::null) {
		if (entity == impl_board_thief(policeCase)) {
			lines.emplace_back("really did it");
		} else {
			std::string const real = impl_board_real_name(info.registry, entity);
			if (real != logic::police_person_text(node.person)) {
				lines.emplace_back(std::format("really {}", real));
			}
		}
	}
	return lines;
}

// returns a statement's lines: who said it, about whom, where and when
static
auto impl_board_statement_lines(
	logic::PoliceCase const & policeCase,
	ImplBoardNode const & node
) -> std::vector<std::string>
{
	std::vector<std::string> lines {};
	logic::PoliceStatement const & statement = (
		policeCase.statements[node.statements[0]]
	);
	if (statement.source != logic::skPoliceNone) {
		lines.emplace_back(
			std::format("from {}", logic::police_person_text(statement.source))
		);
	}
	if (statement.subject != logic::skPoliceNone) {
		lines.emplace_back(
			std::format("about {}", logic::police_person_text(statement.subject))
		);
	}
	if (statement.place) {
		lines.emplace_back(
			std::format("at {}", impl_board_place_name(*statement.place))
		);
	}
	csim::CalendarDate const date = csim::calendar_date(statement.at);
	lines.emplace_back(
		std::format(
			"{:02}:{:02}, believed {}%",
			date.hour,
			date.minute,
			statement.credibility
		)
	);
	return lines;
}

// draws one node, with its eye, and an isolate button for people
static
auto impl_board_node_draw(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	csim::AppPoliceBoardState & state,
	ImplBoardNode const & node
) -> void
{
	ImU32 const title = impl_board_title_color(node, policeCase);
	ImNodes::PushColorStyle(ImNodesCol_TitleBar, title);
	ImNodes::PushColorStyle(ImNodesCol_TitleBarHovered, title);
	ImNodes::PushColorStyle(ImNodesCol_TitleBarSelected, title);
	ImNodes::BeginNode(node.id);
	ImGui::PushID(node.id);

	// -- the title, after its buttons
	ImNodes::BeginNodeTitleBar();
	char const * const hideTip = "hide this, and what only it leads to";
	if (impl_board_icon("hide", ImplIcon::Eye, false, hideTip)) {
		state.hidden.emplace_back(node.id);
	}
	if (node.kind == logic::PoliceNodeKind::Person) {
		bool const isolated = state.isolated == node.person;
		char const * const tip = (
			isolated
			? "show everything again"
			: "show only what touches this person"
		);
		if (impl_board_icon("isolate", ImplIcon::Isolate, isolated, tip)) {
			state.isolated = (
				isolated ? std::nullopt : std::optional { node.person }
			);
		}
	}
	std::string text {};
	switch (node.kind) {
		case logic::PoliceNodeKind::Person:
			text = logic::police_person_text(node.person);
			break;
		case logic::PoliceNodeKind::Statement: {
			text = logic::police_statement_kind_name(
				policeCase.statements[node.statements[0]].kind
			);
			if (node.statements.size() > 1u) {
				text += std::format(" x{}", node.statements.size());
			}
			break;
		}
		case logic::PoliceNodeKind::Place:
			text = impl_board_place_name(node.place);
			if (node.place == policeCase.place) { text += " (scene)"; }
			break;
	}
	ImGui::TextUnformatted(text.c_str());
	ImNodes::EndNodeTitleBar();

	// -- what is known of it, between a pin in and a pin out
	std::vector<std::string> const lines = (
		node.kind == logic::PoliceNodeKind::Person
		? impl_board_person_lines(info, policeCase, node)
		: node.kind == logic::PoliceNodeKind::Statement
			? impl_board_statement_lines(policeCase, node)
			: std::vector<std::string> {}
	);
	ImNodes::BeginInputAttribute(impl_board_pin_in(node.id));
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + skImplBoardTextWidth);
	if (lines.empty()) {
		ImGui::Dummy(ImVec2(0.0f, 0.0f));
	} else {
		ImGui::TextUnformatted(lines[0].c_str());
	}
	ImGui::PopTextWrapPos();
	ImNodes::EndInputAttribute();
	ImNodes::BeginOutputAttribute(impl_board_pin_out(node.id));
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + skImplBoardTextWidth);
	for (usize index = 1u; index < lines.size(); ++index) {
		ImGui::TextDisabled("%s", lines[index].c_str());
	}
	if (lines.size() <= 1u) { ImGui::Dummy(ImVec2(0.0f, 0.0f)); }
	ImGui::PopTextWrapPos();
	ImNodes::EndOutputAttribute();

	ImGui::PopID();
	ImNodes::EndNode();
	ImNodes::PopColorStyle();
	ImNodes::PopColorStyle();
	ImNodes::PopColorStyle();
}

// puts nodes new to the board at the bottom of their column, people by how
//   much is held against them
static
auto impl_board_place_new(
	csim::AppPoliceBoardState & state,
	logic::PoliceCase const & policeCase,
	std::vector<ImplBoardNode> const & nodes
) -> void
{
	std::vector<ImplBoardNode const *> fresh {};
	for (ImplBoardNode const & node : nodes) {
		if (!node.visible || std::ranges::contains(state.placed, node.id)) {
			continue;
		}
		fresh.emplace_back(&node);
	}
	std::ranges::stable_sort(
		fresh,
		[&](ImplBoardNode const * const a, ImplBoardNode const * const b) {
			if (a->kind != b->kind) { return a->kind < b->kind; }
			if (a->kind != logic::PoliceNodeKind::Person) { return a->id < b->id; }
			return (
				impl_board_score(policeCase, a->person).value_or(0)
				> impl_board_score(policeCase, b->person).value_or(0)
			);
		}
	);
	for (ImplBoardNode const * const node : fresh) {
		u32 const column = impl_board_column(node->kind);
		ImNodes::SetNodeGridSpacePos(
			node->id,
			ImVec2(skImplBoardColumnX[column], state.columnEnds[column])
		);
		state.placed.emplace_back(node->id);
		// a guess until drawn, put right on the next frame
		state.columnEnds[column] += 90.0f + skImplBoardGap;
	}
}

// moves each column's end below the nodes in it, now they have been drawn
static
auto impl_board_columns_measure(
	csim::AppPoliceBoardState & state,
	std::vector<ImplBoardNode> const & nodes
) -> void
{
	srat::array<f32, 3> ends {{ 0.0f, 0.0f, 0.0f }};
	for (ImplBoardNode const & node : nodes) {
		if (!node.visible) { continue; }
		u32 const column = impl_board_column(node.kind);
		ImVec2 const at = ImNodes::GetNodeGridSpacePos(node.id);
		ImVec2 const size = ImNodes::GetNodeDimensions(node.id);
		bool const inColumn = std::abs(at.x - skImplBoardColumnX[column]) < 1.0f;
		if (!inColumn) { continue; }
		ends[column] = std::max(ends[column], at.y + size.y + skImplBoardGap);
	}
	for (u32 column = 0u; column < 3u; ++column) {
		state.columnEnds[column] = (
			std::max(state.columnEnds[column], ends[column])
		);
	}
}

// returns where a node's pin sits on screen, half way down its side
static
auto impl_board_pin_screen(int const node, bool const out) -> ImVec2
{
	ImVec2 const at = ImNodes::GetNodeScreenSpacePos(node);
	ImVec2 const size = ImNodes::GetNodeDimensions(node);
	return { out ? at.x + size.x : at.x, at.y + size.y * 0.5f };
}

// the toolbar over the board: what shows, and putting things back
static
auto impl_board_toolbar(
	csim::AppPoliceBoardState & state,
	ImplBoard const & board,
	logic::PoliceCase const & policeCase
) -> void
{
	ImGui::Checkbox("routine", &state.routine);
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("id checks, records, nobody seen, who lives there");
	}
	ImGui::SameLine();
	if (state.isolated) {
		std::string const label = std::format(
			"isolating {}, show all",
			logic::police_person_text(*state.isolated)
		);
		if (ImGui::SmallButton(label.c_str())) { state.isolated.reset(); }
		ImGui::SameLine();
	}
	std::string const hidden = std::format("hidden ({})", state.hidden.size());
	ImGui::BeginDisabled(state.hidden.empty());
	if (ImGui::SmallButton(hidden.c_str())) { ImGui::OpenPopup("hidden"); }
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::SmallButton("lay out again")) {
		state.placed.clear();
		state.columnEnds = {{ 0.0f, 0.0f, 0.0f }};
	}
	ImGui::SameLine();
	usize shown = 0u;
	for (ImplBoardNode const & node : board.nodes) {
		shown += node.visible ? 1u : 0u;
	}
	ImGui::TextDisabled(
		"%zu of %zu shown, double click a person to select them",
		shown,
		board.nodes.size()
	);

	// -- whatever was hidden, to show again
	if (!ImGui::BeginPopup("hidden")) { return; }
	if (ImGui::Selectable("show everything")) { state.hidden.clear(); }
	ImGui::Separator();
	for (usize index = 0u; index < state.hidden.size(); ++index) {
		int const id = state.hidden[index];
		ImplBoardNode const * const node = (
			const_cast<ImplBoard &>(board).node(id)
		);
		std::string label = std::format("node {}", id);
		if (node && node->kind == logic::PoliceNodeKind::Person) {
			label = logic::police_person_text(node->person);
		} else if (node && node->kind == logic::PoliceNodeKind::Place) {
			label = impl_board_place_name(node->place);
		} else if (node) {
			label = logic::police_statement_kind_name(
				policeCase.statements[node->statements[0]].kind
			);
		}
		ImGui::PushID(id);
		if (ImGui::Selectable(label.c_str())) {
			state.hidden.erase(
				state.hidden.begin() + static_cast<std::ptrdiff_t>(index)
			);
			ImGui::PopID();
			break;
		}
		ImGui::PopID();
	}
	ImGui::EndPopup();
}

// -----------------------------------------------------------------------------
// -- police board
// -----------------------------------------------------------------------------

auto csim::app_police_board(
	AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> void
{
	// -- the library, and this case's board
	if (!ImNodes::GetCurrentContext()) {
		ImNodes::CreateContext();
	}
	AppPoliceBoardState & state = info.state.boards[policeCase.id];
	if (!state.editor) { state.editor = ImNodes::EditorContextCreate(); }
	ImNodes::EditorContextSet(state.editor);

	// -- what there is, and what shows
	ImplBoard board = impl_board_build(policeCase);
	impl_board_filter(board, policeCase, state);
	impl_board_toolbar(state, board, policeCase);

	// -- the graph, links drawn with fewer segments than usual, as there are
	//   plenty of them
	ImNodes::PushStyleVar(ImNodesStyleVar_LinkLineSegmentsPerLength, 0.03f);
	ImNodes::BeginNodeEditor();
	impl_board_place_new(state, policeCase, board.nodes);
	for (ImplBoardNode const & node : board.nodes) {
		if (node.visible) { impl_board_node_draw(info, policeCase, state, node); }
	}
	for (ImplBoardLink const & link : board.links) {
		if (!link.visible) { continue; }
		ImU32 const color = impl_board_link_color(link.reason);
		ImNodes::PushColorStyle(ImNodesCol_Link, color);
		ImU32 const lit = IM_COL32(255, 255, 255, 255);
		ImNodes::PushColorStyle(ImNodesCol_LinkHovered, lit);
		ImNodes::PushColorStyle(ImNodesCol_LinkSelected, lit);
		f32 const thickness = (
			2.0f + std::min(std::abs(static_cast<f32>(link.weight)) / 12.0f, 4.0f)
		);
		ImNodes::PushStyleVar(ImNodesStyleVar_LinkThickness, thickness);
		ImNodes::Link(
			link.id,
			impl_board_pin_out(link.from),
			impl_board_pin_in(link.to)
		);
		ImNodes::PopStyleVar();
		ImNodes::PopColorStyle();
		ImNodes::PopColorStyle();
		ImNodes::PopColorStyle();
	}
	ImNodes::MiniMap(0.2f, ImNodesMiniMapLocation_BottomRight);
	ImNodes::EndNodeEditor();
	ImNodes::PopStyleVar();
	impl_board_columns_measure(state, board.nodes);

	// -- how much each link counts, on the links that count
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	ImVec2 const clipMin = ImGui::GetItemRectMin();
	ImVec2 const clipMax = ImGui::GetItemRectMax();
	draw->PushClipRect(clipMin, clipMax, true);
	for (ImplBoardLink const & link : board.links) {
		if (!link.visible || link.weight == 0) { continue; }
		ImVec2 const a = impl_board_pin_screen(link.from, true);
		ImVec2 const b = impl_board_pin_screen(link.to, false);
		std::string const label = std::format("{:+}", link.weight);
		ImVec2 const size = ImGui::CalcTextSize(label.c_str());
		ImVec2 const middle {
			(a.x + b.x - size.x) * 0.5f,
			(a.y + b.y - size.y) * 0.5f,
		};
		draw->AddRectFilled(
			middle - ImVec2(3.0f, 1.0f),
			middle + size + ImVec2(3.0f, 1.0f),
			IM_COL32(20, 20, 20, 220),
			3.0f
		);
		draw->AddText(middle, impl_board_link_color(link.reason), label.c_str());
	}
	draw->PopClipRect();

	// -- why a link is there, on hover
	int hovered = 0;
	if (ImNodes::IsLinkHovered(&hovered)) {
		auto const it = (
			std::ranges::find(board.links, hovered, &ImplBoardLink::id)
		);
		if (it != board.links.end()) {
			ImGui::SetTooltip(
				"%s%s",
				logic::police_link_reason_name(it->reason),
				it->weight == 0 ? "" : std::format(", {:+}", it->weight).c_str()
			);
		}
	}

	// -- and selecting whoever a person is, on a double click
	int node = 0;
	bool const picks = (
		ImNodes::IsNodeHovered(&node)
		&& ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
		&& node >= skImplBoardPersonBase
		&& node < skImplBoardStatementBase
	);
	if (picks) {
		logic::PolicePerson const & person = (
			logic::police_people()[static_cast<u32>(node - skImplBoardPersonBase)]
		);
		if (person.id) { info.select = police_entity_of(*person.id); }
	}
}

auto csim::app_police_boards_destroy(AppPoliceState & state) -> void
{
	for (auto & [id, board] : state.boards) {
		if (board.editor) { ImNodes::EditorContextFree(board.editor); }
		board.editor = nullptr;
	}
	state.boards.clear();
	if (ImNodes::GetCurrentContext()) { ImNodes::DestroyContext(); }
}
