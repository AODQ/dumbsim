#include <app/police-panel.hpp>

#include <app/police-board.hpp>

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
	ImGui::BeginChild(
		"board",
		ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.7f),
		ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY
	);
	app_police_board(info, policeCase);
	ImGui::EndChild();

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
