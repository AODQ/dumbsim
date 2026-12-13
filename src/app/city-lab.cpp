#include <app/city-lab.hpp>

#include <city/city-plan.hpp>
#include <core/core-enum.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <string>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// what the map is colored by
enum struct ImplCityLabLayer : u8 {
	Zones,
	Density,
	Wealth,
	Uses,
};

struct ImplCityLabState {
	ImplCityLabLayer layer { ImplCityLabLayer::Uses };
	bool roads { true };
	bool transit { true };
};

static
auto impl_city_lab_state() -> ImplCityLabState &
{
	static ImplCityLabState sState {};
	return sState;
}

// returns the color of a zone
static
auto impl_city_lab_zone_color(csim::CityZone const zone) -> ImU32
{
	switch (zone) {
		case csim::CityZone::Core: return IM_COL32(140, 70, 170, 255);
		case csim::CityZone::Urban: return IM_COL32(200, 100, 100, 255);
		case csim::CityZone::Commercial: return IM_COL32(215, 170, 80, 255);
		case csim::CityZone::Residential: return IM_COL32(110, 175, 100, 255);
		case csim::CityZone::Rural: return IM_COL32(70, 105, 60, 255);
	}
	return IM_COL32(255, 0, 255, 255);
}

// returns a color running from cold to hot for a field value
static
auto impl_city_lab_heat(u32 const value) -> ImU32
{
	f32 const t = static_cast<f32>(value) / static_cast<f32>(
		csim::skCityFieldMax
	);
	u8 const r = static_cast<u8>(40.0f + 215.0f * t);
	u8 const g = static_cast<u8>(
		60.0f + 120.0f * (1.0f - std::abs(t - 0.5f) * 2.0f)
	);
	u8 const b = static_cast<u8>(200.0f * (1.0f - t) + 30.0f);
	return IM_COL32(r, g, b, 255);
}

// returns the color of what a lot is used for
static
auto impl_city_lab_use_color(csim::CityUse const use) -> ImU32
{
	using csim::CityUse;
	switch (use) {
		case CityUse::House: return IM_COL32(120, 190, 110, 255);
		case CityUse::Apartments: return IM_COL32(210, 110, 100, 255);
		case CityUse::ResidentialTower: return IM_COL32(230, 80, 80, 255);
		case CityUse::Farm: return IM_COL32(150, 120, 70, 255);
		case CityUse::Office:
		case CityUse::OfficeTower:
			return IM_COL32(110, 130, 220, 255);
		case CityUse::ParcelDepot:
		case CityUse::Warehouse:
			return IM_COL32(120, 120, 140, 255);
		case CityUse::Hotel: return IM_COL32(180, 110, 220, 255);
		case CityUse::CornerStore:
		case CityUse::Supermarket:
		case CityUse::StripMall:
		case CityUse::Mall:
			return IM_COL32(240, 190, 60, 255);
		case CityUse::Tavern:
		case CityUse::Cafe:
		case CityUse::Restaurant:
		case CityUse::GamesHall:
			return IM_COL32(240, 120, 40, 255);
		case CityUse::PoliceStation: return IM_COL32(40, 90, 255, 255);
		case CityUse::CityHall: return IM_COL32(200, 160, 255, 255);
		case CityUse::Church: return IM_COL32(250, 250, 210, 255);
		case CityUse::Park:
		case CityUse::SportsField:
			return IM_COL32(40, 150, 60, 255);
		case CityUse::Square: return IM_COL32(200, 200, 200, 255);
		case CityUse::ParkingLot: return IM_COL32(70, 70, 80, 255);
		case CityUse::Vacant:
		case CityUse::ConstructionSite:
			return IM_COL32(140, 110, 90, 255);
	}
	return IM_COL32(255, 0, 255, 255);
}

// writes what is on the lot
static
auto impl_city_lab_lot_tooltip(
	csim::CityPlan const plan,
	u32 const index
) -> void
{
	csim::CityLot const & lot = csim::city_plan_lots(plan)[index];
	csim::CityPlacement const & placement = (
		csim::city_plan_placements(plan)[index]
	);
	csim::CityBuilding const & building = csim::city_plan_buildings(plan)[index];
	std::string const address = csim::city_plan_address_text(plan, index);
	std::string const use { csim::enum_name(placement.use) };
	std::string const zone { csim::enum_name(lot.zone) };
	i32v2 const frame = csim::city_lot_frame(lot);
	ImGui::BeginTooltip();
	ImGui::Text("%s", address.c_str());
	ImGui::Text("%s (%s)", placement.name.c_str(), use.c_str());
	if (placement.groundUse) {
		ImGui::Text("below: %s", placement.groundName.c_str());
	}
	ImGui::Text("zone %s, %d by %d tiles", zone.c_str(), frame.x, frame.y);
	ImGui::Text("density %u, wealth %u", lot.density, lot.wealth);
	ImGui::Text(
		"%zu sites, %zu floors, %u living there",
		building.sites.size(),
		building.floors.size(),
		csim::city_building_residents(building)
	);
	ImGui::EndTooltip();
}

// draws the plan on the map, returns the world tile clicked, if any
static
auto impl_city_lab_map(csim::CityPlan const plan) -> std::optional<i32v2>
{
	ImplCityLabState const & state = impl_city_lab_state();
	csim::CityPlanCreateInfo const & info = csim::city_plan_info(plan);
	csim::CityFields const & fields = csim::city_plan_fields(plan);

	// -- fit the map to the panel
	ImVec2 const avail = ImGui::GetContentRegionAvail();
	f32 const scale = std::max(
		0.05f,
		std::min(
			avail.x / static_cast<f32>(info.dim.x),
			std::max(avail.y, 200.0f) / static_cast<f32>(info.dim.y)
		)
	);
	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImVec2 const size {
		static_cast<f32>(info.dim.x) * scale,
		static_cast<f32>(info.dim.y) * scale,
	};
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	auto const at = [&](i32v2 const tile) {
		return ImVec2 {
			origin.x + static_cast<f32>(tile.x) * scale,
			origin.y + static_cast<f32>(tile.y) * scale,
		};
	};
	auto const box = [&](
		i32bbox2 const bounds,
		ImU32 const color,
		bool const filled
	) {
		ImVec2 const min = at(bounds.min);
		ImVec2 const max = at(bounds.max + i32v2 { 1, 1 });
		if (filled) {
			draw->AddRectFilled(min, max, color);
		} else {
			draw->AddRect(min, max, color);
		}
	};

	// -- the fields, cell by cell
	if (state.layer != ImplCityLabLayer::Uses) {
		for (u32 y = 0u; y < fields.cells.y; ++y) {
			for (u32 x = 0u; x < fields.cells.x; ++x) {
				usize const index = static_cast<usize>(y) * fields.cells.x + x;
				u32 const density = fields.density[index];
				ImU32 const color = [&]() {
					switch (state.layer) {
						case ImplCityLabLayer::Zones:
							return impl_city_lab_zone_color(
								csim::city_zone_of_density(density)
							);
						case ImplCityLabLayer::Density: return impl_city_lab_heat(
							density
						);
						case ImplCityLabLayer::Wealth: return impl_city_lab_heat(
							fields.wealth[index]
						);
						case ImplCityLabLayer::Uses: break;
					}
					return IM_COL32(0, 0, 0, 255);
				}();
				i32v2 const corner {
					static_cast<i32>(x) * csim::skCityFieldCell,
					static_cast<i32>(y) * csim::skCityFieldCell,
				};
				box(
					{
						corner,
						corner + i32v2 {
							csim::skCityFieldCell - 1,
							csim::skCityFieldCell - 1
						}
					},
					color,
					true
				);
			}
		}
	} else {
		draw->AddRectFilled(origin, origin + size, IM_COL32(50, 80, 45, 255));
		srat::slice<csim::CityLot const> const lots = csim::city_plan_lots(plan);
		srat::slice<csim::CityPlacement const> const placements = (
			csim::city_plan_placements(plan)
		);
		for (usize index = 0u; index < lots.size(); ++index) {
			box(
				lots[index].bounds,
				impl_city_lab_use_color(placements[index].use),
				true
			);
		}
	}

	// -- roads and tram lines over it
	if (state.roads) {
		for (csim::CityRoad const & road : csim::city_plan_roads(plan).roads) {
			if (!road.laid) { continue; }
			box(road.paving, IM_COL32(30, 30, 35, 255), true);
		}
	}
	if (state.transit) {
		for (csim::CityTransitLine const & line : csim::city_plan_transit(plan)) {
			bool const above = line.kind == csim::CityTransitKind::Suspended;
			ImU32 const color = above ? IM_COL32(80, 200, 255, 255) : IM_COL32(
				255,
				120,
				200,
				255
			);
			for (i32 const station : line.stations) {
				i32v2 const tile = (
					line.down
					? line.origin + i32v2 { 6, station }
					: line.origin + i32v2 { station, 6 }
				);
				draw->AddCircleFilled(at(tile), above ? 3.0f : 2.0f, color);
			}
		}
	}

	// -- hover a lot to see it, click to go there
	ImGui::InvisibleButton(
		"city-lab-map",
		ImVec2 { std::max(size.x, 1.0f), std::max(size.y, 1.0f) }
	);
	if (!ImGui::IsItemHovered()) { return std::nullopt; }
	ImVec2 const mouse = ImGui::GetMousePos();
	i32v2 const tile {
		static_cast<i32>((mouse.x - origin.x) / scale),
		static_cast<i32>((mouse.y - origin.y) / scale),
	};
	std::optional<u32> const lot = csim::city_plan_lot_at(plan, tile);
	if (lot) { impl_city_lab_lot_tooltip(plan, *lot); }
	if (ImGui::IsItemClicked()) { return tile; }
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- city lab
// -----------------------------------------------------------------------------

auto csim::app_city_lab_panel(Scenario const scenario) -> std::optional<i32v2>
{
	if (!ImGui::Begin("City lab")) {
		ImGui::End();
		return std::nullopt;
	}
	std::optional<CityPlan> const plan = scenario_city_plan(scenario);
	if (!plan) {
		ImGui::TextUnformatted("this scenario was built by hand");
		ImGui::End();
		return std::nullopt;
	}

	// -- what the town is made of
	CityPlanCreateInfo const & info = city_plan_info(*plan);
	srat::slice<CityBuilding const> const buildings = city_plan_buildings(*plan);
	u32 people = 0u;
	std::array<u32, 32> uses {};
	for (CityBuilding const & building : buildings) {
		people += city_building_residents(building);
		uses[static_cast<usize>(building.use)] += 1u;
	}
	ImGui::Text(
		"seed %llu, %u by %u tiles, %zu lots, %u people",
		static_cast<unsigned long long>(info.seed),
		info.dim.x,
		info.dim.y,
		buildings.size(),
		people
	);

	// -- what the map shows
	ImplCityLabState & state = impl_city_lab_state();
	ImGui::TextUnformatted("layer");
	srat::array<ImplCityLabLayer, 4> const layers {{
		ImplCityLabLayer::Uses,
		ImplCityLabLayer::Zones,
		ImplCityLabLayer::Density,
		ImplCityLabLayer::Wealth,
	}};
	for (ImplCityLabLayer const layer : layers) {
		std::string const name { enum_name(layer) };
		ImGui::SameLine();
		if (ImGui::RadioButton(name.c_str(), state.layer == layer)) {
			state.layer = layer;
		}
	}
	ImGui::Checkbox("roads", &state.roads);
	ImGui::SameLine();
	ImGui::Checkbox("stations", &state.transit);

	// -- counts of each use, folded away
	if (ImGui::CollapsingHeader("buildings")) {
		for (
			usize index = 0u; index <= static_cast<usize>(
				CityUse::ConstructionSite
			); ++index
		) {
			if (uses[index] == 0u) { continue; }
			std::string const name { enum_name(static_cast<CityUse>(index)) };
			ImGui::Text("%-18s %u", name.c_str(), uses[index]);
		}
	}
	if (ImGui::CollapsingHeader("transit")) {
		for (CityTransitLine const & line : city_plan_transit(*plan)) {
			ImGui::Text(
				"%s, %zu stations",
				line.name.c_str(),
				line.stations.size()
			);
		}
	}

	std::optional<i32v2> const clicked = impl_city_lab_map(*plan);
	ImGui::End();
	return clicked;
}
