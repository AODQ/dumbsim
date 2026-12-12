#include <app/police-panel.hpp>

#include <sim/character-name.hpp>
#include <sim/character-police.hpp>
#include <sim/crime.hpp>
#include <sim/police.hpp>
#include <sim/world-site.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace logic = csim::logic;

static constexpr ImGuiTableFlags skImplPoliceTableFlags = (
	ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders
);

static
auto impl_police_time_text(csim::CalendarTimestamp const time) -> std::string
{
	csim::CalendarDate const date = csim::calendar_date(time);
	return std::format(
		"day {} {:02}:{:02}",
		csim::calendar_day_index(time),
		date.hour,
		date.minute
	);
}

static
auto impl_police_site_text(csim::WorldSite const site) -> std::string
{
	if (!csim::world_site_valid(site)) { return "somewhere"; }
	return std::string { csim::world_site_name(site) };
}

static
auto impl_police_site_text(csim::api::Place const place) -> std::string
{
	return impl_police_site_text(csim::police_site_of(place));
}

// returns the real name of the character
static
auto impl_police_real_name(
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
	if (!name) { return "someone"; }
	return csim::character_name_text(name->value);
}

// returns who really did the case's crime, or entt::null when unknown
static
auto impl_police_truth(logic::PoliceCase const & policeCase) -> entt::entity
{
	u32 const crime = csim::police_case_crime(policeCase.id);
	if (crime >= csim::crimes().size()) { return entt::null; }
	return csim::crimes()[crime].thief;
}

// returns what police logic has the officer doing, if anything
static
auto impl_police_officer(
	entt::entity const officer
) -> logic::PoliceOfficer const *
{
	for (
		logic::PoliceOfficer const & each
		: logic::police_officers()
	) {
		if (csim::police_entity_of(each.id) == officer) { return &each; }
	}
	return nullptr;
}

// returns who the case points at most, as text
static
auto impl_police_top_text(logic::PoliceCase const & policeCase) -> std::string
{
	if (policeCase.accused != logic::skPoliceNone) {
		return logic::police_person_text(policeCase.accused);
	}
	if (policeCase.suspects.empty()) { return "-"; }
	return std::format(
		"{} ({})",
		logic::police_person_text(policeCase.suspects[0].person),
		policeCase.suspects[0].score
	);
}

static
auto impl_police_status_color(logic::PoliceCaseStatus const status) -> ImVec4
{
	switch (status) {
		case logic::PoliceCaseStatus::Queued: return { 0.7f, 0.7f, 0.7f, 1.0f };
		case logic::PoliceCaseStatus::Active: return { 0.4f, 0.7f, 1.0f, 1.0f };
		case logic::PoliceCaseStatus::Review: return { 1.0f, 0.8f, 0.2f, 1.0f };
		case logic::PoliceCaseStatus::Guilty: return { 1.0f, 0.4f, 0.4f, 1.0f };
		case logic::PoliceCaseStatus::Innocent: return { 0.5f, 0.9f, 0.5f, 1.0f };
		case logic::PoliceCaseStatus::Cold: return { 0.5f, 0.6f, 0.8f, 1.0f };
	}
	return { 1.0f, 1.0f, 1.0f, 1.0f };
}

// lists the cases the filter lets through, as a table
static
auto impl_police_case_table(
	csim::AppPolicePanelInfo const & info,
	char const * const id,
	bool (* const shown)(logic::PoliceCaseStatus)
) -> void
{
	if (!ImGui::BeginTable(id, 6, skImplPoliceTableFlags)) { return; }
	ImGui::TableSetupColumn("case");
	ImGui::TableSetupColumn("status");
	ImGui::TableSetupColumn("where");
	ImGui::TableSetupColumn("reported");
	ImGui::TableSetupColumn("points to");
	ImGui::TableSetupColumn(info.state.revealTruth ? "really" : "");
	ImGui::TableHeadersRow();
	srat::slice<logic::PoliceCase const> const cases = logic::police_cases();
	for (usize index = cases.size(); index-- > 0u;) {
		logic::PoliceCase const & policeCase = cases[index];
		if (!shown(policeCase.status)) { continue; }
		ImGui::PushID(static_cast<int>(policeCase.id));
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		std::string const label = std::format(
			"#{}{}",
			policeCase.id,
			policeCase.live ? " (call)" : ""
		);
		bool const selected = info.state.selectedCase == policeCase.id;
		if (ImGui::Selectable(label.c_str(), selected)) {
			info.state.selectedCase = policeCase.id;
			info.state.focusBoard = true;
		}
		ImGui::TableNextColumn();
		ImGui::TextColored(
			impl_police_status_color(policeCase.status),
			"%s",
			logic::police_case_status_name(policeCase.status)
		);
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(impl_police_site_text(policeCase.place).c_str());
		ImGui::TableNextColumn();
		std::string const reported = impl_police_time_text(policeCase.reported);
		ImGui::TextUnformatted(reported.c_str());
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(impl_police_top_text(policeCase).c_str());
		ImGui::TableNextColumn();
		if (info.state.revealTruth) {
			ImGui::TextUnformatted(
				impl_police_real_name(
					info.registry,
					impl_police_truth(policeCase)
				).c_str()
			);
		}
		ImGui::PopID();
	}
	ImGui::EndTable();
}

static
auto impl_police_count(bool (* const shown)(logic::PoliceCaseStatus)) -> usize
{
	return static_cast<usize>(
		std::ranges::count_if(
			logic::police_cases(),
			[&](logic::PoliceCase const & policeCase) {
				return shown(policeCase.status);
			}
		)
	);
}

static
auto impl_police_review(logic::PoliceCaseStatus const status) -> bool
{
	return status == logic::PoliceCaseStatus::Review;
}

static
auto impl_police_working(logic::PoliceCaseStatus const status) -> bool
{
	return (
		status == logic::PoliceCaseStatus::Queued
		|| status == logic::PoliceCaseStatus::Active
	);
}

static
auto impl_police_retired(logic::PoliceCaseStatus const status) -> bool
{
	return logic::police_case_retired(status);
}

// -----------------------------------------------------------------------------
// -- case list
// -----------------------------------------------------------------------------

auto csim::app_panel_cases(AppPolicePanelInfo const & info) -> void
{
	if (!ImGui::Begin("Cases")) {
		ImGui::End();
		return;
	}
	if (!police_station()) {
		ImGui::TextDisabled("no police station in this scenario");
		ImGui::End();
		return;
	}

	// -- how it is going
	logic::PoliceTally const & tally = logic::police_tally();
	ImGui::Text(
		"%u reports, %u cases, %u arrests, %u cold",
		tally.reports,
		tally.cases,
		tally.arrests,
		tally.cold
	);
	ImGui::Text(
		"verdicts: %u guilty, %u innocent",
		tally.convicted,
		tally.acquitted
	);
	ImGui::Checkbox("reveal the truth", &info.state.revealTruth);
	if (info.state.revealTruth) {
		ImGui::SameLine();
		ImGui::TextDisabled(
			"(%u of the guilty did it, %u let go who did)",
			police_truth_tally().convictedRightly,
			police_truth_tally().acquittedWrongly
		);
	}

	// -- each group of cases
	std::string const review = std::format(
		"awaiting your verdict ({})###review",
		impl_police_count(impl_police_review)
	);
	ImGui::SetNextItemOpen(true, ImGuiCond_Once);
	if (ImGui::CollapsingHeader(review.c_str())) {
		impl_police_case_table(info, "review", impl_police_review);
	}
	std::string const working = std::format(
		"being worked ({})###working",
		impl_police_count(impl_police_working)
	);
	ImGui::SetNextItemOpen(true, ImGuiCond_Once);
	if (ImGui::CollapsingHeader(working.c_str())) {
		impl_police_case_table(info, "working", impl_police_working);
	}
	std::string const retired = std::format(
		"retired ({})###retired",
		impl_police_count(impl_police_retired)
	);
	if (ImGui::CollapsingHeader(retired.c_str())) {
		impl_police_case_table(info, "retired", impl_police_retired);
	}

	// -- officers
	if (ImGui::CollapsingHeader("officers")) {
		if (ImGui::BeginTable("officers", 4, skImplPoliceTableFlags)) {
			ImGui::TableSetupColumn("pair");
			ImGui::TableSetupColumn("field");
			ImGui::TableSetupColumn("desk");
			ImGui::TableSetupColumn("case");
			ImGui::TableHeadersRow();
			srat::slice<PolicePair const> const pairs = police_pairs();
			for (usize index = 0u; index < pairs.size(); ++index) {
				PolicePair const & pair = pairs[index];
				ImGui::PushID(static_cast<int>(index));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::Text("%zu", index + 1u);
				for (entt::entity const officer : { pair.field, pair.desk }) {
					ImGui::TableNextColumn();
					ImGui::PushID(static_cast<int>(entt::to_integral(officer)));
					std::string const name = (
						impl_police_real_name(info.registry, officer)
					);
					if (ImGui::SmallButton(name.c_str())) { info.select = officer; }
					logic::PoliceOfficer const * const component = (
						impl_police_officer(officer)
					);
					if (component) {
						ImGui::SameLine();
						ImGui::TextDisabled(
							"%s",
							component->lead
							? logic::police_lead_kind_name(component->lead->kind)
							: component->stage == logic::PoliceOfficerStage::Off
								? "off"
								: "free"
						);
					}
					ImGui::PopID();
				}
				ImGui::TableNextColumn();
				u32 const caseId = (
					index < logic::police_pair_cases().size()
					? logic::police_pair_cases()[index]
					: logic::skPoliceNone
				);
				if (caseId == logic::skPoliceNone) {
					ImGui::TextDisabled("-");
				} else {
					ImGui::Text("#%u", caseId);
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
	}

	// -- who is held
	std::string const heldLabel = std::format(
		"in custody ({})###custody",
		police_custody().size()
	);
	if (ImGui::CollapsingHeader(heldLabel.c_str())) {
		for (PoliceCustody const & custody : police_custody()) {
			ImGui::PushID(static_cast<int>(entt::to_integral(custody.entity)));
			std::string const name = (
				impl_police_real_name(info.registry, custody.entity)
			);
			if (ImGui::SmallButton(name.c_str())) {
				info.select = custody.entity;
			}
			ImGui::SameLine();
			std::string const until = (
				custody.until
				? std::format("until {}", impl_police_time_text(*custody.until))
				: std::string { "until the verdict" }
			);
			ImGui::Text(
				"case #%u, %s%s",
				custody.caseId,
				until.c_str(),
				custody.held ? "" : " (on the way)"
			);
			ImGui::PopID();
		}
	}
	ImGui::End();
}

// -----------------------------------------------------------------------------
// -- evidence board
// -----------------------------------------------------------------------------

namespace
{
	struct ImplBoardNode {
		logic::PoliceNode node;
		std::string text;
		// where it was drawn, filled in once it is
		ImVec2 min { 0.0f, 0.0f };
		ImVec2 max { 0.0f, 0.0f };
		u32 column { 0u };
	};
}

static
auto impl_police_link_color(
	logic::PoliceLinkReason const reason,
	f32 const alpha
) -> ImU32
{
	ImVec4 color { 0.7f, 0.7f, 0.7f, alpha };
	switch (reason) {
		case logic::PoliceLinkReason::Said:
			color = { 0.6f, 0.6f, 0.6f, alpha };
			break;
		case logic::PoliceLinkReason::About:
			color = { 1.0f, 0.6f, 0.3f, alpha };
			break;
		case logic::PoliceLinkReason::At:
			color = { 0.5f, 0.5f, 0.8f, alpha };
			break;
		case logic::PoliceLinkReason::LivesAt:
		case logic::PoliceLinkReason::WorksAt:
			color = { 0.4f, 0.8f, 0.4f, alpha };
			break;
		case logic::PoliceLinkReason::NameMatches:
		case logic::PoliceLinkReason::LooksMatch:
		case logic::PoliceLinkReason::LooksLike:
			color = { 0.9f, 0.9f, 0.3f, alpha };
			break;
		case logic::PoliceLinkReason::Contradicts:
			color = { 1.0f, 0.3f, 0.3f, alpha };
			break;
		case logic::PoliceLinkReason::Corroborates:
			color = { 0.3f, 1.0f, 0.6f, alpha };
			break;
		case logic::PoliceLinkReason::OtherCase:
			color = { 0.9f, 0.4f, 0.9f, alpha };
			break;
		case logic::PoliceLinkReason::Count: break;
	}
	return ImGui::ColorConvertFloat4ToU32(color);
}

// returns a statement as a line of text
static
auto impl_police_statement_text(
	logic::PoliceCase const & policeCase,
	u32 const index
) -> std::string
{
	logic::PoliceStatement const & statement = policeCase.statements[index];
	std::string text = std::format(
		"{}: {}",
		index,
		logic::police_statement_kind_name(statement.kind)
	);
	if (statement.subject != logic::skPoliceNone) {
		text += std::format(" {}", logic::police_person_text(statement.subject));
	}
	if (statement.place) {
		text += std::format(" at {}", impl_police_site_text(*statement.place));
	}
	csim::CalendarDate const date = csim::calendar_date(statement.at);
	text += std::format(
		", {:02}:{:02}, {}%",
		date.hour,
		date.minute,
		statement.credibility
	);
	return text;
}

// returns a person as a line of text, with what the board holds against them
static
auto impl_police_person_text(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	u32 const index
) -> std::string
{
	u32 const resolved = logic::police_person_resolve(index);
	logic::PolicePerson const & person = logic::police_people()[resolved];
	std::string text = logic::police_person_text(index);
	if (resolved != index) {
		text = std::format(
			"#{} = {}",
			index,
			logic::police_person_text(resolved)
		);
	}
	auto const it = std::ranges::find(
		policeCase.suspects,
		resolved,
		&logic::PoliceSuspect::person
	);
	if (it != policeCase.suspects.end()) {
		text += std::format(" [{}]", it->score);
	}
	entt::entity const entity = (
		person.id ? csim::police_entity_of(*person.id) : entt::null
	);
	if (person.id) { text += " (id)"; }
	if (person.officer) { text += " (officer)"; }
	bool const held = entity != entt::null && std::ranges::any_of(
		csim::police_custody(),
		[&](csim::PoliceCustody const & custody) {
			return custody.entity == entity;
		}
	);
	if (held) { text += " (held)"; }
	if (info.state.revealTruth && entity != entt::null) {
		std::string const real = impl_police_real_name(info.registry, entity);
		if (entity == impl_police_truth(policeCase)) {
			text += " <- did it";
		} else if (real != logic::police_person_text(resolved)) {
			text += std::format(" <- really {}", real);
		}
	}
	return text;
}

// collects every node the case's links touch, people, statements and places
static
auto impl_police_board_nodes(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> std::vector<ImplBoardNode>
{
	std::vector<ImplBoardNode> nodes {};
	auto const add = [&](logic::PoliceNode const node) {
		bool const known = std::ranges::any_of(
			nodes,
			[&](ImplBoardNode const & other) { return other.node == node; }
		);
		if (known) { return; }
		ImplBoardNode board { .node = node, .text = {} };
		switch (node.kind) {
			case logic::PoliceNodeKind::Person:
				board.column = 0u;
				board.text = impl_police_person_text(
					info,
					policeCase,
					static_cast<u32>(node.index)
				);
				break;
			case logic::PoliceNodeKind::Statement:
				board.column = 1u;
				board.text = impl_police_statement_text(
					policeCase,
					static_cast<u32>(node.index)
				);
				break;
			case logic::PoliceNodeKind::Place:
				board.column = 2u;
				board.text = impl_police_site_text(
					csim::WorldSite { node.index }
				);
				if (node.index == policeCase.place.id) {
					board.text += " (scene)";
				}
				break;
		}
		nodes.emplace_back(std::move(board));
	};
	for (u32 index = 0u; index < policeCase.statements.size(); ++index) {
		add({ logic::PoliceNodeKind::Statement, index });
	}
	add({ logic::PoliceNodeKind::Place, policeCase.place.id });
	for (logic::PoliceLink const & link : policeCase.links) {
		add(link.from);
		add(link.to);
	}

	// -- people by how much is held against them, then in order
	std::ranges::stable_sort(
		nodes,
		[&](ImplBoardNode const & a, ImplBoardNode const & b) {
			if (a.node.kind != b.node.kind) {
				return a.node.kind < b.node.kind;
			}
			if (a.node.kind != logic::PoliceNodeKind::Person) {
				return a.node.index < b.node.index;
			}
			auto const score = [&](u64 const person) {
				u32 const resolved = logic::police_person_resolve(
					static_cast<u32>(person)
				);
				auto const it = std::ranges::find(
					policeCase.suspects,
					resolved,
					&logic::PoliceSuspect::person
				);
				return it == policeCase.suspects.end() ? 0 : it->score;
			};
			return score(a.node.index) > score(b.node.index);
		}
	);
	return nodes;
}

// draws the board, three columns with lines between linked nodes
static
auto impl_police_board(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> void
{
	std::vector<ImplBoardNode> nodes = impl_police_board_nodes(info, policeCase);
	ImGui::BeginChild(
		"board",
		ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.6f),
		ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY
	);
	std::optional<logic::PoliceNode> hovered {};
	if (ImGui::BeginTable("columns", 3, ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn("people");
		ImGui::TableSetupColumn("statements");
		ImGui::TableSetupColumn("places");
		ImGui::TableHeadersRow();
		ImGui::TableNextRow();
		for (u32 column = 0u; column < 3u; ++column) {
			ImGui::TableNextColumn();
			for (ImplBoardNode & node : nodes) {
				if (node.column != column) { continue; }
				ImGui::PushID(static_cast<int>(&node - nodes.data()));
				ImGui::Dummy(ImVec2(0.0f, 4.0f));
				ImGui::Selectable(node.text.c_str());
				node.min = ImGui::GetItemRectMin();
				node.max = ImGui::GetItemRectMax();
				if (ImGui::IsItemHovered()) { hovered = node.node; }
				bool const person = (
					node.node.kind == logic::PoliceNodeKind::Person
				);
				if (person && ImGui::IsItemClicked()) {
					std::optional<csim::api::IdNumber> const id = (
						logic::police_people()[
							logic::police_person_resolve(
								static_cast<u32>(node.node.index)
							)
						].id
					);
					if (id) { info.select = csim::police_entity_of(*id); }
				}
				ImGui::PopID();
			}
		}
		ImGui::EndTable();
	}

	// -- a line for every link, the hovered node's stand out
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	auto const find = [&](
		logic::PoliceNode const node
	) -> ImplBoardNode const * {
		auto const it = std::ranges::find_if(
			nodes,
			[&](ImplBoardNode const & other) { return other.node == node; }
		);
		return it == nodes.end() ? nullptr : &*it;
	};
	for (logic::PoliceLink const & link : policeCase.links) {
		ImplBoardNode const * const from = find(link.from);
		ImplBoardNode const * const to = find(link.to);
		if (!from || !to) { continue; }
		bool const lit = (
			hovered && (link.from == *hovered || link.to == *hovered)
		);
		f32 const alpha = hovered ? (lit ? 1.0f : 0.15f) : 0.6f;
		ImU32 const color = impl_police_link_color(link.reason, alpha);
		f32 const thick = lit ? 2.5f : 1.0f;
		f32 const fromY = (from->min.y + from->max.y) * 0.5f;
		f32 const toY = (to->min.y + to->max.y) * 0.5f;
		ImVec2 a {};
		ImVec2 b {};
		if (from->column == to->column) {
			// -- side by side, a loop out to the left
			a = { from->min.x, fromY };
			b = { to->min.x, toY };
			f32 const bulge = 30.0f + std::abs(toY - fromY) * 0.2f;
			draw->AddBezierCubic(
				a,
				{ a.x - bulge, a.y },
				{ b.x - bulge, b.y },
				b,
				color,
				thick
			);
		} else {
			bool const rightward = from->column < to->column;
			ImplBoardNode const * const left = rightward ? from : to;
			ImplBoardNode const * const right = rightward ? to : from;
			f32 const leftY = rightward ? fromY : toY;
			f32 const rightY = rightward ? toY : fromY;
			a = {
				left->min.x + ImGui::CalcTextSize(left->text.c_str()).x + 4.0f,
				leftY,
			};
			b = { right->min.x - 2.0f, rightY };
			draw->AddLine(a, b, color, thick);
		}

		// -- why, and how much it counts, on the hovered node's links
		if (!lit) { continue; }
		std::string const label = (
			link.weight == 0
			? std::string { logic::police_link_reason_name(link.reason) }
			: std::format(
				"{} {:+}",
				logic::police_link_reason_name(link.reason),
				link.weight
			)
		);
		ImVec2 const middle { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f - 14.0f };
		ImVec2 const size = ImGui::CalcTextSize(label.c_str());
		draw->AddRectFilled(
			middle,
			{ middle.x + size.x + 4.0f, middle.y + size.y },
			IM_COL32(20, 20, 20, 220)
		);
		draw->AddText({ middle.x + 2.0f, middle.y }, color, label.c_str());
	}
	ImGui::EndChild();
}

auto csim::app_panel_evidence(AppPolicePanelInfo const & info) -> void
{
	if (info.state.focusBoard) {
		ImGui::SetNextWindowFocus();
		info.state.focusBoard = false;
	}
	if (!ImGui::Begin("Evidence board")) {
		ImGui::End();
		return;
	}
	std::optional<u32> const selected = info.state.selectedCase;
	if (!selected || *selected >= logic::police_cases().size()) {
		ImGui::TextDisabled("pick a case in the cases panel");
		ImGui::End();
		return;
	}
	logic::PoliceCase const & policeCase = logic::police_cases()[*selected];

	// -- the case at a glance
	ImGui::Text(
		"case #%u, %s at %s",
		policeCase.id,
		policeCase.action == MemoryAction::BreakIn ? "break-in" : "theft",
		impl_police_site_text(policeCase.place).c_str()
	);
	ImGui::SameLine();
	ImGui::TextColored(
		impl_police_status_color(policeCase.status),
		"%s",
		logic::police_case_status_name(policeCase.status)
	);
	ImGui::TextDisabled(
		"happened %s, reported %s%s",
		impl_police_time_text(policeCase.happened).c_str(),
		impl_police_time_text(policeCase.reported).c_str(),
		policeCase.live ? ", called in as it happened" : ""
	);

	// -- the verdict, for the player to give
	if (policeCase.status == logic::PoliceCaseStatus::Review) {
		ImGui::SeparatorText("verdict");
		ImGui::Text(
			"the police say %s did it",
			logic::police_person_text(policeCase.accused).c_str()
		);
		PoliceBridgeInfo const bridge {
			.registry = info.registry,
			.timestamp = info.now,
			.worldSeed = 0u,
			.worker = 0u,
		};
		if (ImGui::Button("guilty")) {
			police_judge(bridge, policeCase.id, logic::PoliceVerdict::Guilty);
		}
		ImGui::SameLine();
		if (ImGui::Button("innocent")) {
			police_judge(bridge, policeCase.id, logic::PoliceVerdict::Innocent);
		}
		ImGui::SameLine();
		ImGui::TextDisabled(
			"guilty means %llu days in the cell",
			static_cast<unsigned long long>(
				logic::skPoliceSentence.ticks / skCalendarTicksPerDay
			)
		);
	} else if (policeCase.accused != logic::skPoliceNone) {
		ImGui::Text(
			"made against %s",
			logic::police_person_text(policeCase.accused).c_str()
		);
	}
	if (info.state.revealTruth) {
		entt::entity const thief = impl_police_truth(policeCase);
		std::string const real = impl_police_real_name(info.registry, thief);
		ImGui::TextColored(
			ImVec4(1.0f, 0.5f, 1.0f, 1.0f),
			"really: %s",
			real.c_str()
		);
		if (thief != entt::null && info.registry.valid(thief)) {
			ImGui::SameLine();
			if (ImGui::SmallButton("select")) { info.select = thief; }
		}
	}

	// -- the board
	ImGui::SeparatorText("board");
	ImGui::TextDisabled(
		"hover anything to see its links, click a person to select them"
	);
	impl_police_board(info, policeCase);

	// -- what is left to do, and what was said
	if (ImGui::BeginTabBar("details")) {
		if (ImGui::BeginTabItem("radio")) {
			ImGui::BeginChild("notes");
			for (logic::PoliceCaseNote const & note : policeCase.notes) {
				CalendarDate const date = calendar_date(note.at);
				std::string const who = (
					note.officer
					? impl_police_real_name(
						info.registry,
						police_entity_of(*note.officer)
					)
					: std::string { "station" }
				);
				ImGui::TextDisabled("%02u:%02u", date.hour, date.minute);
				ImGui::SameLine();
				ImGui::TextWrapped("%s: %s", who.c_str(), note.text.c_str());
			}
			if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
				ImGui::SetScrollHereY(1.0f);
			}
			ImGui::EndChild();
			ImGui::EndTabItem();
		}
		std::string const leadsLabel = std::format(
			"leads ({} left, {} done)###leads",
			policeCase.leads.size(),
			policeCase.leadsDone.size()
		);
		if (ImGui::BeginTabItem(leadsLabel.c_str())) {
			auto const row = [](logic::PoliceLead const & lead, bool const done) {
				std::string text = logic::police_lead_kind_name(lead.kind);
				if (lead.person != logic::skPoliceNone) {
					text += " " + logic::police_person_text(lead.person);
				}
				if (lead.subject != logic::skPoliceNone) {
					text += " about " + logic::police_person_text(lead.subject);
				}
				if (lead.tries > 0u) {
					text += std::format(" (tried {})", lead.tries);
				}
				if (done) {
					ImGui::TextDisabled("%s", text.c_str());
				} else {
					ImGui::BulletText("%s", text.c_str());
				}
			};
			for (logic::PoliceLead const & lead : policeCase.leads) {
				row(lead, false);
			}
			for (logic::PoliceLead const & lead : policeCase.leadsDone) {
				row(lead, true);
			}
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
}
