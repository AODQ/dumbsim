#include <app/app.hpp>

#include <core/core-enum.hpp>
#include <render/cells.hpp>
#include <sim/character.hpp>
#include <sim/executor.hpp>
#include <sim/scenario.hpp>
#include <sim/schedule.hpp>

#include <imgui.h>

#include <entt/entity/registry.hpp>

#include <cfloat>
#include <chrono>
#include <optional>
#include <string_view>
#include <thread>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct csim::App {
	// -- simulation
	entt::registry registry;
	ScenarioDoorway scenario;
	Schedule schedule;
	Executor serial;
	Executor parallel;
	CalendarTimestamp timestamp;

	// -- interface
	RenderCellGrid grid;
	bool paused;
	bool runInParallel;
	i32 ticksPerFrame;
	f32 zoom;
	std::optional<entt::entity> selected;
	f64 lastStepMilliseconds;
	u32 lastStepTicks;
};

static constexpr ImGuiTableFlags skImplAppTableFlags = (
	ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders
);

// replaces the running scenario with a freshly created one
static
auto impl_app_scenario_reset(csim::App & app) -> void
{
	csim::scenario_doorway_destroy(app.registry, app.scenario);
	app.registry.clear();
	app.scenario = csim::scenario_doorway_create(
		app.registry,
		csim::ScenarioDoorwayCreateInfo { .worldSeed = 1u, .crowdSize = 48u }
	);
	app.timestamp = {};
	app.selected.reset();
}

// advances the simulation by a number of ticks
static
auto impl_app_step(csim::App & app, u32 const tickCount) -> void
{
	auto const start = std::chrono::steady_clock::now();
	for (u32 step = 0u; step < tickCount; ++step) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = app.schedule,
				.executor = app.runInParallel ? app.parallel : app.serial,
				.registry = app.registry,
				.timestamp = app.timestamp,
				.runInParallel = app.runInParallel,
			}
		);
		app.timestamp = (
			app.timestamp + csim::CalendarDuration { 1u }
		);
	}
	std::chrono::duration<f64, std::milli> const elapsed = (
		std::chrono::steady_clock::now() - start
	);
	app.lastStepMilliseconds = elapsed.count();
	app.lastStepTicks = tickCount;
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

auto csim::app_create() -> App *
{
	App * const app = new App {};
	app->scenario = scenario_doorway_create(
		app->registry,
		ScenarioDoorwayCreateInfo { .worldSeed = 1u, .crowdSize = 48u }
	);
	app->schedule = schedule_create();
	characters_schedule_add(app->schedule);
	app->serial = executor_create(
		ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 16u }
	);
	app->parallel = executor_create(
		ExecutorCreateInfo {
			.workerCount = u32_max(1u, std::thread::hardware_concurrency()),
			.minChunkSize = 16u,
		}
	);
	app->paused = true;
	app->runInParallel = true;
	app->ticksPerFrame = 1;
	app->zoom = 1.5f;
	return app;
}

auto csim::app_destroy(App * const app) -> void
{
	scenario_doorway_destroy(app->registry, app->scenario);
	executor_destroy(app->parallel);
	executor_destroy(app->serial);
	schedule_destroy(app->schedule);
	delete app;
}

// -----------------------------------------------------------------------------
// -- panels
// -----------------------------------------------------------------------------

static
auto impl_app_panel_controls(csim::App & app) -> void
{
	if (!ImGui::Begin("Controls")) {
		ImGui::End();
		return;
	}

	// -- time
	ImGui::Text(
		"tick %llu",
		static_cast<unsigned long long>(app.timestamp.tick)
	);
	if (ImGui::Button(app.paused ? "Run" : "Pause")) {
		app.paused = !app.paused;
	}
	ImGui::SameLine();
	if (ImGui::Button("+1")) { impl_app_step(app, 1u); }
	ImGui::SameLine();
	if (ImGui::Button("+10")) { impl_app_step(app, 10u); }
	ImGui::SameLine();
	if (ImGui::Button("+60")) { impl_app_step(app, 60u); }
	ImGui::SliderInt(
		"ticks per frame",
		&app.ticksPerFrame,
		1,
		240,
		"%d",
		ImGuiSliderFlags_Logarithmic
	);

	// -- execution
	ImGui::Checkbox("run in parallel", &app.runInParallel);
	csim::Executor const executor = (
		app.runInParallel ? app.parallel : app.serial
	);
	ImGui::Text("workers %u", csim::executor_worker_count(executor));
	ImGui::Text(
		"last step %u ticks in %.3f ms",
		app.lastStepTicks,
		app.lastStepMilliseconds
	);

	// -- state
	ImGui::Text(
		"character hash %016llx",
		static_cast<unsigned long long>(
			csim::characters_state_hash(app.registry)
		)
	);
	if (ImGui::Button("Reset scenario")) { impl_app_scenario_reset(app); }

	ImGui::End();
}

static
auto impl_app_color(ColorRgba8 const color) -> ImU32
{
	return IM_COL32(color.r, color.g, color.b, color.a);
}

// prints a labelled enum value name
static
auto impl_app_text_enum(char const * const label, auto const value) -> void
{
	std::string_view const name = csim::enum_name(value);
	ImGui::Text("%s %.*s", label, static_cast<int>(name.size()), name.data());
}

static
auto impl_app_panel_world(csim::App & app) -> void
{
	if (!ImGui::Begin("World")) {
		ImGui::End();
		return;
	}
	ImGui::SliderFloat("zoom", &app.zoom, 0.5f, 4.0f, "%.2f");

	// -- compose
	csim::render_cell_grid_compose(
		app.grid,
		csim::RenderCellGridComposeInfo {
			.zone = app.scenario.zone,
			.registry = app.registry,
		}
	);
	csim::RenderCellGrid const & grid = app.grid;

	// -- cells
	ImGui::BeginChild(
		"world-view",
		ImVec2(0.0f, 0.0f),
		ImGuiChildFlags_None,
		ImGuiWindowFlags_HorizontalScrollbar
	);
	f32 const cellSize = ImGui::GetFontSize() * app.zoom;
	ImVec2 const cellExtent { cellSize, cellSize };
	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	ImFont * const font = ImGui::GetFont();
	for (u32 y = 0u; y < grid.dim.y; ++y) {
		for (u32 x = 0u; x < grid.dim.x; ++x) {
			csim::RenderCell const & cell = grid.cells[y * grid.dim.x + x];
			ImVec2 const cellIndex {
				static_cast<f32>(x),
				static_cast<f32>(y),
			};
			ImVec2 const min = origin + cellIndex * cellSize;
			drawList->AddRectFilled(
				min,
				min + cellExtent,
				impl_app_color(cell.background)
			);
			// glyphs are ascii for now
			SRAT_ASSERT(cell.glyph < 0x80u);
			char const text[2] { static_cast<char>(cell.glyph), '\0' };
			ImVec2 const textSize = (
				font->CalcTextSizeA(cellSize, FLT_MAX, 0.0f, text)
			);
			drawList->AddText(
				font,
				cellSize,
				min + (cellExtent - textSize) * 0.5f,
				impl_app_color(cell.foreground),
				text
			);
		}
	}

	// -- selected character and its remaining path
	if (app.selected && app.registry.valid(*app.selected)) {
		auto const & position = (
			app.registry.get<csim::CharacterComponentPosition>(*app.selected)
		);
		auto const & path = (
			app.registry.get<csim::CharacterComponentPath>(*app.selected)
		);
		ImU32 const highlight = IM_COL32(250, 220, 90, 255);
		auto const tileMin = [&](i32v2 const tile) {
			return origin + ImVec2(
				static_cast<f32>(tile.x),
				static_cast<f32>(tile.y)
			) * cellSize;
		};
		if (position.value.zone.id == app.scenario.zone.id) {
			ImVec2 const min = tileMin(position.value.position);
			drawList->AddRect(min, min + cellExtent, highlight, 0.0f, 0, 2.0f);
		}
		for (usize step = path.cursor; step < path.steps.size(); ++step) {
			csim::ZonePosition const & next = path.steps[step];
			if (next.zone.id != app.scenario.zone.id) { continue; }
			ImVec2 const center = tileMin(next.position) + cellExtent * 0.5f;
			drawList->AddCircleFilled(center, cellSize * 0.12f, highlight);
		}
	}

	// -- hover and select
	ImGui::InvisibleButton(
		"world-canvas",
		ImVec2(
			static_cast<f32>(grid.dim.x) * cellSize,
			static_cast<f32>(grid.dim.y) * cellSize
		)
	);
	if (ImGui::IsItemHovered()) {
		ImVec2 const local = (ImGui::GetMousePos() - origin) / cellSize;
		i32v2 const tile {
			static_cast<i32>(local.x),
			static_cast<i32>(local.y),
		};
		csim::Occupant const occupant = (
			csim::zone_occupant(app.scenario.zone, tile)
		);
		if (csim::zone_contains(app.scenario.zone, tile)) {
			csim::Tile const tileData = (
				csim::zone_tile(app.scenario.zone, tile)
			);
			ImGui::BeginTooltip();
			ImGui::Text("tile %d %d", tile.x, tile.y);
			impl_app_text_enum("kind", tileData.kind);
			impl_app_text_enum("material", tileData.material);
			impl_app_text_enum("height", tileData.height);
			if (occupant != csim::skOccupantSentinel) {
				ImGui::Text("occupant %u", occupant.entity);
			}
			ImGui::EndTooltip();
		}
		if (ImGui::IsItemClicked()) {
			app.selected.reset();
			entt::entity const entity { occupant.entity };
			bool const isCharacter = (
				occupant != csim::skOccupantSentinel
				&& app.registry.valid(entity)
				&& app.registry.all_of<csim::CharacterComponentPosition>(entity)
			);
			if (isCharacter) { app.selected = entity; }
		}
	}

	ImGui::EndChild();
	ImGui::End();
}

static
auto impl_app_panel_systems(csim::App & app) -> void
{
	if (!ImGui::Begin("Systems")) {
		ImGui::End();
		return;
	}

	if (ImGui::BeginTable("systems", 4, skImplAppTableFlags)) {
		ImGui::TableSetupColumn("#");
		ImGui::TableSetupColumn("system");
		ImGui::TableSetupColumn("sections");
		ImGui::TableSetupColumn("waits for");
		ImGui::TableHeadersRow();

		u32 const count = csim::schedule_system_count(app.schedule);
		for (u32 index = 0u; index < count; ++index) {
			ImGui::TableNextRow();

			// -- index and name
			ImGui::TableNextColumn();
			ImGui::Text("%u", index);
			ImGui::TableNextColumn();
			std::string_view const name = (
				csim::schedule_system_name(app.schedule, index)
			);
			ImGui::TextUnformatted(name.data(), name.data() + name.size());

			// -- sections, as the first letter of their access and their type
			ImGui::TableNextColumn();
			for (
				csim::ScheduleSection const & section
				: csim::schedule_system_sections(app.schedule, index)
			) {
				std::string_view const access = csim::enum_name(section.access);
				ImGui::Text(
					"%c %.*s",
					access.front(),
					static_cast<int>(section.name.size()),
					section.name.data()
				);
			}

			// -- dependencies
			ImGui::TableNextColumn();
			for (
				u32 const dependency
				: csim::schedule_system_dependencies(app.schedule, index)
			) {
				ImGui::Text("%u", dependency);
			}
		}
		ImGui::EndTable();
	}

	ImGui::End();
}

static
auto impl_app_panel_character(csim::App & app) -> void
{
	if (!ImGui::Begin("Character")) {
		ImGui::End();
		return;
	}
	if (!app.selected || !app.registry.valid(*app.selected)) {
		ImGui::TextDisabled("click a character in the world to inspect it");
		ImGui::End();
		return;
	}

	entt::entity const character = *app.selected;
	entt::registry const & registry = app.registry;
	auto const & position = (
		registry.get<csim::CharacterComponentPosition>(character)
	);
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	auto const & movement = (
		registry.get<csim::CharacterComponentMovement>(character)
	);
	auto const & intent = (
		registry.get<csim::CharacterComponentIntent>(character)
	);

	// -- identity and position
	ImGui::Text("entity %u", entt::to_integral(character));
	ImGui::Text(
		"position %d %d level %d",
		position.value.position.x,
		position.value.position.y,
		csim::zone_level(position.value.zone)
	);

	// -- path
	ImGui::SeparatorText("path");
	ImGui::Text("step %u of %zu", path.cursor, path.steps.size());

	// -- movement
	ImGui::SeparatorText("movement");
	ImGui::Text("speed %u", movement.speed);
	ImGui::Text("progress %u", movement.progress);
	ImGui::Text("blocked ticks %u", movement.blockedTicks);
	ImGui::Text("ready %s", intent.ready ? "yes" : "no");

	ImGui::End();
}

// -----------------------------------------------------------------------------
// -- frame
// -----------------------------------------------------------------------------

auto csim::app_frame(App & app) -> void
{
	if (!app.paused) {
		impl_app_step(app, static_cast<u32>(app.ticksPerFrame));
	}
	impl_app_panel_controls(app);
	impl_app_panel_world(app);
	impl_app_panel_systems(app);
	impl_app_panel_character(app);
}
