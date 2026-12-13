#include <app/police-panel.hpp>

#include <app/police-board.hpp>

#include <core/core-enum.hpp>

#include <sim/character-name.hpp>
#include <sim/character-traits.hpp>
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
			info.state.boardOpen = true;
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

	if (!info.state.boardOpen && ImGui::SmallButton("evidence board")) {
		info.state.boardOpen = true;
		info.state.focusBoard = true;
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

// lists what the persona is, trait by trait, with how strongly each stands
static
auto impl_police_persona_table(logic::PolicePersona const & persona) -> void
{
	ImGui::TextDisabled("from %u sightings", persona.sightings);
	ImGuiTableFlags const flags = (
		ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders
		| ImGuiTableFlags_SizingStretchProp
	);
	if (!ImGui::BeginTable("persona", 3, flags)) { return; }
	ImGui::TableSetupColumn("trait");
	ImGui::TableSetupColumn("seen as");
	ImGui::TableSetupColumn(
		"how sure",
		ImGuiTableColumnFlags_WidthFixed,
		ImGui::GetFontSize() * 6.0f
	);
	ImGui::TableHeadersRow();
	f32 most = 0.0f;
	for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
		most = std::max(
			most,
			persona.strength(static_cast<csim::CharacterTrait>(index))
		);
	}
	for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
		auto const trait = static_cast<csim::CharacterTrait>(index);
		u32 const value = persona.value(trait);
		if (value == 0u) { continue; }
		f32 const strength = persona.strength(trait);
		std::string_view const name = csim::enum_name(trait);
		std::string_view const seen = (
			csim::character_trait_value_name(trait, value)
		);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());
		ImGui::TableNextColumn();
		ImGui::Text("%.*s", static_cast<int>(seen.size()), seen.data());
		ImGui::TableNextColumn();
		ImGui::ProgressBar(
			most > 0.0f ? strength / most : 0.0f,
			ImVec2(-1.0f, 0.0f),
			strength > 0.0f ? "" : "split"
		);
	}
	ImGui::EndTable();
}

// lists everyone the case could be about, how they weigh up, and how much
//   was spent on each, to see when officers chase someone who doesn't fit
static
auto impl_police_candidates_table(logic::PoliceCase const & policeCase) -> void
{
	ImGuiTableFlags const flags = (
		ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders
		| ImGuiTableFlags_SizingStretchProp
	);
	if (!ImGui::BeginTable("candidates", 8, flags)) { return; }
	ImGui::TableSetupColumn("person");
	ImGui::TableSetupColumn("match");
	ImGui::TableSetupColumn("fit");
	ImGui::TableSetupColumn("looks known");
	ImGui::TableSetupColumn("named");
	ImGui::TableSetupColumn("alibi");
	ImGui::TableSetupColumn("leads spent");
	ImGui::TableSetupColumn("why");
	ImGui::TableHeadersRow();
	for (logic::PoliceCandidate const & candidate : policeCase.candidates) {
		// spending on someone who doesn't fit is a rabbit hole
		bool const hole = (
			candidate.effort >= 4u && (candidate.ruledOut || candidate.match < 30u)
		);
		ImGui::TableNextRow();
		if (hole) {
			ImGui::TableSetBgColor(
				ImGuiTableBgTarget_RowBg0,
				IM_COL32(110, 40, 40, 160)
			);
		}
		ImGui::TableNextColumn();
		std::string const name = logic::police_person_text(candidate.person);
		ImGui::TextUnformatted(name.c_str());
		ImGui::TableNextColumn();
		if (candidate.ruledOut) {
			ImGui::TextDisabled("ruled out");
		} else {
			ImGui::Text("%u%%", candidate.match);
		}
		ImGui::TableNextColumn();
		ImGui::Text("%u%%", candidate.fit);
		ImGui::TableNextColumn();
		ImGui::Text("%u%%", candidate.coverage);
		ImGui::TableNextColumn();
		ImGui::Text("%u%%", candidate.named);
		ImGui::TableNextColumn();
		ImGui::Text("-%u +%u", candidate.contradicted, candidate.corroborated);
		ImGui::TableNextColumn();
		ImGui::Text("%u", candidate.effort);
		ImGui::TableNextColumn();
		ImGui::TextWrapped("%s", candidate.reason.c_str());
	}
	ImGui::EndTable();
}

auto csim::app_panel_evidence(AppPolicePanelInfo const & info) -> void
{
	if (info.state.focusBoard) {
		ImGui::SetNextWindowFocus();
		info.state.focusBoard = false;
	}
	if (!info.state.boardOpen) { return; }
	if (!ImGui::Begin("Evidence board", &info.state.boardOpen)) {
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

	AppPoliceBoardState & board = info.state.boards[policeCase.id];
	std::optional<u32> const primary = app_police_primary(policeCase);
	if (!board.suspectChosen && board.suspect != primary) {
		board.suspect = primary;
		board.relayout = true;
	}

	// -- the case
	if (ImGui::CollapsingHeader("case info", ImGuiTreeNodeFlags_DefaultOpen)) {
		std::string const place = (
			app_police_place_label(info.registry, policeCase.place)
		);
		char const * const action = (
			policeCase.action == MemoryAction::BreakIn ? "break-in" : "theft"
		);
		ImGui::Text("type: %s at %s", action, place.c_str());
		std::string const happened = impl_police_time_text(policeCase.happened);
		ImGui::Text("happened: %s", happened.c_str());
		ImGui::Text("location: %s", place.c_str());
		ImGui::Text(
			"original report: %s",
			impl_police_time_text(policeCase.reported).c_str()
		);
		ImGui::Text("status:");
		ImGui::SameLine();
		ImGui::TextColored(
			impl_police_status_color(policeCase.status),
			"%s",
			logic::police_case_status_name(policeCase.status)
		);
		if (info.state.revealTruth) {
			entt::entity const thief = impl_police_truth(policeCase);
			std::string const real = (
				impl_police_real_name(info.registry, thief)
			);
			ImVec4 const pink { 1.0f, 0.5f, 1.0f, 1.0f };
			ImGui::TextColored(pink, "really: %s", real.c_str());
			if (thief != entt::null && info.registry.valid(thief)) {
				ImGui::SameLine();
				if (ImGui::SmallButton("select")) { info.select = thief; }
			}
		}
	}

	// -- the suspect the board is about, and the verdict on them, folded
	//   away to give the board more room
	if (ImGui::CollapsingHeader("suspect", ImGuiTreeNodeFlags_DefaultOpen)) {
		ImVec4 const red { 1.0f, 0.4f, 0.4f, 1.0f };
		auto const named = [&](u32 const person) {
			std::string text = logic::police_person_text(person);
			if (person == primary) { text += " (police primary suspect)"; }
			return text;
		};
		std::string const preview = (
			board.suspect ? named(*board.suspect) : std::string { "nobody" }
		);
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20.0f);
		if (ImGui::BeginCombo("##suspect", preview.c_str())) {
			std::vector<u32> people {};
			if (policeCase.personaPerson != logic::skPoliceNone) {
				people.emplace_back(policeCase.personaPerson);
			}
			if (primary) { people.emplace_back(*primary); }
			for (logic::PoliceSuspect const & suspect : policeCase.suspects) {
				if (!std::ranges::contains(people, suspect.person)) {
					people.emplace_back(suspect.person);
				}
			}
			for (u32 const person : people) {
				ImGui::PushID(static_cast<int>(person));
				bool const chosen = board.suspect == person;
				if (person == primary) { ImGui::PushStyleColor(ImGuiCol_Text, red); }
				if (ImGui::Selectable(named(person).c_str(), chosen)) {
					board.suspect = person;
					board.suspectChosen = true;
					board.relayout = true;
				}
				if (person == primary) { ImGui::PopStyleColor(); }
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		bool const persona = (
			board.suspect && *board.suspect == policeCase.personaPerson
		);
		if (
			policeCase.status == logic::PoliceCaseStatus::Review
			&& board.suspect
			&& !persona
		) {
			PoliceBridgeInfo const bridge {
				.registry = info.registry,
				.timestamp = info.now,
				.worldSeed = 0u,
				.worker = 0u,
			};
			ImGui::SameLine();
			if (ImGui::Button("guilty")) {
				police_judge(
					bridge,
					policeCase.id,
					logic::PoliceVerdict::Guilty,
					board.suspect
				);
			}
			ImGui::SameLine();
			if (ImGui::Button("innocent")) {
				police_judge(
					bridge,
					policeCase.id,
					logic::PoliceVerdict::Innocent,
					board.suspect
				);
			}
		}

		// -- why they are suspected, or who was seen
		logic::PoliceCandidate const * const candidate = (
			board.suspect && !persona
			? logic::police_case_candidate(policeCase, *board.suspect)
			: nullptr
		);
		if (candidate) {
			ImGui::TextWrapped(
				"%s: %s",
				candidate->ruledOut
					? "ruled out"
					: std::format("{}% match", candidate->match).c_str(),
				candidate->reason.c_str()
			);
		}
		if (persona) {
			impl_police_persona_table(policeCase.persona);
		}
	}

	// -- the board, and what it shows, folded away like the rest
	if (ImGui::CollapsingHeader("board", ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::Checkbox("routine", &board.routine);
		ImGui::SameLine();
		std::string const closed = std::format("closed ({})", board.closed.size());
		ImGui::BeginDisabled(board.closed.empty());
		if (ImGui::SmallButton(closed.c_str())) { ImGui::OpenPopup("closed"); }
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::SmallButton("lay out again")) { board.relayout = true; }
		if (ImGui::BeginPopup("closed")) {
			if (ImGui::Selectable("open all")) { board.closed.clear(); }
			ImGui::Separator();
			for (usize index = 0u; index < board.closed.size(); ++index) {
				int const node = board.closed[index];
				ImGui::PushID(node);
				std::string const label = (
					app_police_board_label(info, policeCase, node)
				);
				if (ImGui::Selectable(label.c_str())) {
					board.closed.erase(
						board.closed.begin() + static_cast<std::ptrdiff_t>(index)
					);
					ImGui::PopID();
					break;
				}
				ImGui::PopID();
			}
			ImGui::EndPopup();
		}
		app_police_board(
			info,
			policeCase,
			ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.6f)
		);
		app_police_timeline(info, policeCase);
	}

	// -- what is left to do, and what was said
	// -- the radio lines said when the clicked node's statements were taken
	std::vector<u32> const statements = (
		app_police_board_statements(info, policeCase, board.selectedNode)
	);
	auto const said = [&](logic::PoliceCaseNote const & note) {
		return std::ranges::any_of(
			statements,
			[&](u32 const index) {
				logic::PoliceStatement const & statement = (
					policeCase.statements[index]
				);
				return (
					note.at == statement.taken && note.officer == statement.officer
				);
			}
		);
	};
	bool const jump = board.showOnRadio && !statements.empty();
	if (ImGui::BeginTabBar("details")) {
		ImGuiTabItemFlags const radioFlags = (
			jump ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None
		);
		if (ImGui::BeginTabItem("radio", nullptr, radioFlags)) {
			ImGui::BeginChild("notes");
			bool jumped = false;
			for (usize index = 0u; index < policeCase.notes.size(); ++index) {
				logic::PoliceCaseNote const & note = policeCase.notes[index];
				CalendarDate const date = calendar_date(note.at);
				std::string const who = (
					note.officer
					? impl_police_real_name(
						info.registry,
						police_entity_of(*note.officer)
					)
					: std::string { "station" }
				);
				std::string const text = std::format(
					"{:02}:{:02}  {}: {}",
					date.hour,
					date.minute,
					who,
					note.text
				);
				bool const lit = said(note);
				ImGui::PushID(static_cast<int>(index));
				ImGui::Selectable("##note", lit);
				ImGui::SameLine(0.0f, 0.0f);
				ImGui::SetCursorPosX(ImGui::GetStyle().ItemSpacing.x);
				ImGui::TextWrapped("%s", text.c_str());
				ImGui::PopID();
				if (lit && jump && !jumped) {
					ImGui::SetScrollHereY(0.3f);
					jumped = true;
				}
			}
			bool const bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
			if (bottom && !jump) { ImGui::SetScrollHereY(1.0f); }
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
		std::string const candidatesLabel = std::format(
			"candidates ({})###candidates",
			policeCase.candidates.size()
		);
		if (ImGui::BeginTabItem(candidatesLabel.c_str())) {
			impl_police_candidates_table(policeCase);
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	board.showOnRadio = false;
	ImGui::End();
}
