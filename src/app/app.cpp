#include <app/app.hpp>
#include <app/city-lab.hpp>
#include <app/play.hpp>

#include <core/core-enum.hpp>
#include <render/cells.hpp>
#include <render/characters.hpp>
#include <render/activity-text.hpp>
#include <render/lore-text.hpp>
#include <render/memory-text.hpp>
#include <render/milestone.hpp>
#include <render/speech-text.hpp>
#include <render/transit.hpp>
#include <render/vehicle.hpp>
#include <app/stats.hpp>
#include <shim/character-idle-region.hpp>
#include <sim/bond.hpp>
#include <sim/character-delivery.hpp>
#include <sim/address.hpp>
#include <sim/delivery.hpp>
#include <sim/parcel.hpp>
#include <sim/calendar.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-argument.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-contacts.hpp>
#include <sim/lore.hpp>
#include <sim/person.hpp>
#include <sim/character-name.hpp>
#include <sim/character-household.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character-routine.hpp>
#include <sim/household.hpp>
#include <sim/workplace.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-communication.hpp>
#include <sim/delivery.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-memory.hpp>
#include <sim/conversation-space.hpp>
#include <sim/conversation.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/executor.hpp>
#include <sim/memory-event.hpp>
#include <sim/venue.hpp>
#include <sim/character-casing.hpp>
#include <sim/character-crime.hpp>
#include <sim/crime-log.hpp>
#include <sim/crime-plan.hpp>
#include <sim/house.hpp>
#include <sim/house-belief.hpp>
#include <sim/character-cult.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-stalk.hpp>
#include <sim/character-watch.hpp>
#include <sim/character-transit.hpp>
#include <sim/computer.hpp>
#include <sim/crosswalk.hpp>
#include <sim/footage.hpp>
#include <sim/transit.hpp>
#include <scenario/scenario.hpp>
#include <sim/schedule.hpp>
#include <sim/police.hpp>
#include <sim/city-hall.hpp>
#include <sim/character-police.hpp>
#include <app/police-board.hpp>
#include <app/police-panel.hpp>
#include <sim/speech.hpp>

#include <imgui.h>

#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct csim::App {
	// -- simulation
	entt::registry registry;
	Scenario scenario;
	Schedule schedule;
	// the scenario being built, a little each frame, while there is one
	ScenarioBuild * scenarioBuild = nullptr;
	// frames spent building it
	u64 scenarioBuildFrames = 0u;
	Executor serial;
	Executor parallel;
	CalendarTimestamp timestamp;

	// -- interface
	// owned by the caller, unset when there is nothing to draw with
	Viewport * viewport;
	// version of the zones the viewport's scene was built from
	u64 viewportZonesVersion;
	bool viewportZonesSet;
	u32 viewportDumpFrames;
	RenderCellGrid grid;
	// level the grid was last composed for, unset when it must be again
	std::optional<i32> gridLevel;
	std::vector<RenderCharacter> characters;
	// angle each character's arrow is turned to, in radians
	std::unordered_map<entt::entity, f32> arrowAngles;
	// how far through the last tick the world view shows, from 0 to 1
	f32 tickFraction;
	bool paused;
	bool runInParallel;
	// index into skImplAppSpeeds
	usize speedIndex;
	// ticks owed by real time passing, not yet run
	f64 tickDebt;
	std::chrono::steady_clock::time_point lastFrame;
	// time this frame spent running ticks
	f64 frameTickMilliseconds;
	// time frames spend on everything but running ticks, recent worst
	f64 frameOtherMilliseconds;
	// time a tick takes, recent worst
	f64 frameTickCost;
	f32 zoom;
	// level of the floor the world view shows
	i32 viewLevel;
	// middle of the world view, in cells, or unset to start mid map
	std::optional<ImVec2> cameraCenter;
	// character to center the world view on once
	std::optional<entt::entity> cameraGoTo;
	// place to center the world view on once
	std::optional<ZonePosition> cameraGoToPlace;
	// character the world view keeps centered on
	std::optional<entt::entity> cameraLock;

	// -- computers
	struct {
		// the computer whose panel is open
		std::optional<csim::Computer> open;
		// its panel was asked to come to the front
		bool focus = false;
		// the camera whose footage is open, and its panel asked to the front
		std::optional<csim::Camera> camera;
		bool cameraFocus = false;
		// the moment shown, following the latest while live
		u64 at = 0u;
		bool live = true;
		bool playing = false;
		// index into the play speeds, and ticks played but not shown yet
		usize speed = 0u;
		f64 carry = 0.0;
		// the track picked out in the views
		std::optional<u32> highlight;
		// the world view shows what the camera saw, rather than the world
		bool lockView = true;
		// shows who really stood behind each track
		bool revealTruth = false;
	} computers;
	// whether the play view has been put on the shared camera yet
	bool cameraSynced;
	// what the world view's camera was when the play view last matched it
	ImVec2 cameraSyncCenter;
	i32 cameraSyncLevel;
	// time of day to forward to, chosen in the clock panel
	u32 forwardHour;
	u32 forwardMinute;
	// when forwarding, the timestamp being run to as fast as possible
	std::optional<CalendarTimestamp> forwardTarget;
	// when forwarding to a character's next milestone, whose it is
	std::optional<entt::entity> forwardCharacter;
	RenderMilestoneState forwardMilestone;
	// when forwarding to the next step of a crime
	bool forwardCrime;
	// any step, or anyone's, when unset
	std::optional<CrimeStep> forwardCrimeStep;
	std::optional<entt::entity> forwardCrimeWho;
	// entries in the crime log already there
	usize forwardCrimeSeen;
	bool crimesSelectedOnly;
	// which kinds of crime the crimes panel shows, by CrimeKind
	srat::array<bool, 3> crimesShowKind {{ true, true, true }};
	// what the last one turned out to be
	std::string forwardResult;
	std::optional<entt::entity> selected;
	f64 lastStepMilliseconds;
	u32 lastStepTicks;
	bool speechSelectedOnly;
	// zero when no channel is selected
	CommsChannel selectedChannel;
	// which kinds of channel the comms panel lists
	bool commsShowHomes = true;
	bool commsShowServices = true;
	bool commsShowDirect = true;
	bool commsShowRadio = true;
	// zero when no event is selected
	MemoryEvent selectedEvent;

	// -- police
	AppPoliceState police {};

	// -- lore
	// years of history to play out when a scenario next starts
	int historyYears = 0;
	// share of homes lived in, from the next restart
	int populationPercent = 100;
	// what the chronicle shows
	struct {
		std::array<char, 64> search = {};
		bool romanceOnly = false;
		bool secretsOnly = false;
		bool seeded = true;
		bool selectedOnly = false;
	} lore;

	// ticks people spent on each tile, row-major, by zone id
	std::unordered_map<u64, std::vector<u32>> heat;

	// -- what the world view draws over the tiles
	struct {
		bool regions = false;
		bool conversations = true;
		bool facing = true;
		bool activities = true;
		bool speech = true;
		bool selectedPath = true;
		bool selectedSight = true;
		bool selectedAgenda = true;
		bool selectedKnown = false;
		bool selectedEvent = true;
		bool heat = false;
		bool transit = false;
		bool crosswalks = false;
		bool networks = false;
		bool selectedTrip = true;
		bool selectedFeelings = false;
		bool selectedHearing = false;
		bool selectedSenses = false;
		bool stalking = false;
		bool watching = false;
	} layers;

	// -- perf, smoothed over recent frames
	// milliseconds per tick of each system, in schedule order
	std::vector<f64> perfSystemMilliseconds;
	f64 perfTicksPerSecond;
	// ticks run since the last perf update
	u32 perfFrameTicks;
	// memory the process holds now, and the most it ever held, in bytes, read
	//   now and then, zero when it can't be told
	u64 perfMemory = 0u;
	u64 perfMemoryPeak = 0u;
	u32 perfMemoryFrames = 0u;
};

// weight of the latest frame in smoothed perf numbers
static constexpr f64 skImplAppPerfSmoothing = 0.05;

static constexpr ImGuiTableFlags skImplAppTableFlags = (
	ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders
);

// simulation speeds, in ticks per real second
static constexpr srat::array<u32, 9> skImplAppSpeeds {{
	1u, 2u, 4u, 8u, 30u, 60u, 300u, 1200u, 3600u,
}};

// most ticks run in a single frame, so a slow frame can't snowball
static constexpr f64 skImplAppTicksPerFrameMax = 600.0;

// real time a frame may take to keep 60 frames per second, and how much of it
//   is left spare for what can't be measured, such as the gpu
static constexpr f64 skImplAppFrameMilliseconds = 1000.0 / 60.0;
static constexpr f64 skImplAppFrameSpareMilliseconds = 4.0;

// how much of a recent worst time is kept each frame
static constexpr f64 skImplAppFrameWorstDecay = 0.95;

// the game starts at five in the morning
static constexpr csim::CalendarDuration skImplAppStart = (
	csim::calendar_hours(5u)
);

// begins building the scenario, a little each frame, along with a schedule of
//   its systems
static
auto impl_app_scenario_start(
	csim::App & app,
	csim::ScenarioKind const kind
) -> void
{
	app.schedule = csim::schedule_create();
	app.scenarioBuild = csim::scenario_build_begin(
		csim::ScenarioCreateInfo {
			.kind = kind,
			.registry = app.registry,
			.schedule = app.schedule,
			.worldSeed = 1u,
			.historyYears = static_cast<u32>(app.historyYears),
			.populationPercent = static_cast<u32>(app.populationPercent),
		}
	);
	app.scenarioBuildFrames = 0u;
}

// once the scenario is built, starts the game in it
static
auto impl_app_scenario_built(csim::App & app) -> void
{
	app.scenario = csim::scenario_build_end(app.scenarioBuild);
	app.scenarioBuild = nullptr;
	app.timestamp = csim::CalendarTimestamp {} + skImplAppStart;
	csim::stats_clear();
	app.selected.reset();
	app.selectedEvent = {};
	app.cameraGoToPlace.reset();
	app.arrowAngles.clear();
	app.heat.clear();
	app.gridLevel.reset();
	app.viewLevel = csim::zone_level(csim::scenario_zone(app.scenario));
	app.cameraCenter.reset();
	app.cameraGoTo.reset();
	app.cameraLock.reset();
	app.cameraSynced = false;
	app.forwardTarget.reset();
	app.forwardCharacter.reset();
	app.forwardResult.clear();
	app.paused = true;
	app.tickDebt = 0.0;
	app.perfSystemMilliseconds.assign(
		csim::schedule_system_count(app.schedule),
		0.0
	);
	app.perfTicksPerSecond = 0.0;
	app.perfFrameTicks = 0u;
}

// folds the time spent since the last frame into the smoothed perf numbers
// frames between reading how much memory the process holds
static constexpr u32 skImplAppMemoryFrames = 30u;

// returns a line of /proc/self/status, such as VmRSS, in bytes, or zero where
//   there is no such file
static
auto impl_app_memory_read(std::string_view const key) -> u64
{
	std::ifstream status { "/proc/self/status" };
	std::string line {};
	while (std::getline(status, line)) {
		if (!line.starts_with(key) || line.size() <= key.size()) { continue; }
		if (line[key.size()] != ':') { continue; }
		// given in kilobytes
		return std::strtoull(line.c_str() + key.size() + 1u, nullptr, 10) * 1024u;
	}
	return 0u;
}

static
auto impl_app_perf_update(csim::App & app, f64 const frameSeconds) -> void
{
	// -- memory, now and then
	if (app.perfMemoryFrames == 0u) {
		app.perfMemory = impl_app_memory_read("VmRSS");
		app.perfMemoryPeak = std::max(
			impl_app_memory_read("VmHWM"),
			app.perfMemory
		);
	}
	app.perfMemoryFrames = (app.perfMemoryFrames + 1u) % skImplAppMemoryFrames;

	// -- per system
	u32 const count = csim::schedule_system_count(app.schedule);
	for (u32 index = 0u; index < count; ++index) {
		csim::ScheduleSystemTime const time = (
			csim::schedule_system_time(app.schedule, index)
		);
		if (time.runCount == 0u) { continue; }
		f64 const milliseconds = (
			static_cast<f64>(time.nanoseconds)
			/ static_cast<f64>(time.runCount)
			/ 1'000'000.0
		);
		f64 & smoothed = app.perfSystemMilliseconds[index];
		smoothed += (milliseconds - smoothed) * skImplAppPerfSmoothing;
	}
	csim::schedule_time_reset(app.schedule);

	// -- ticks actually run per real second
	if (frameSeconds <= 0.0) { return; }
	f64 const ticksPerSecond = (
		static_cast<f64>(app.perfFrameTicks) / frameSeconds
	);
	app.perfTicksPerSecond += (
		(ticksPerSecond - app.perfTicksPerSecond) * skImplAppPerfSmoothing
	);
	app.perfFrameTicks = 0u;
}

static
auto impl_app_scenario_stop(csim::App & app) -> void
{
	if (app.scenarioBuild) {
		csim::scenario_build_cancel(app.scenarioBuild);
		app.scenarioBuild = nullptr;
	} else {
		csim::scenario_destroy(app.scenario);
	}
	csim::schedule_destroy(app.schedule);
	app.registry.clear();

	// -- the old town's cases are gone, and their boards with them
	csim::app_police_boards_destroy(app.police);
	app.police.selectedCase.reset();
}

// counts where everyone is
static
auto impl_app_heat_update(csim::App & app) -> void
{
	auto const view = (
		app.registry.view<csim::CharacterComponentPosition const>()
	);
	for (auto const [character, position] : view.each()) {
		csim::Zone const zone = position.value.zone;
		u32v2 const dim = csim::zone_dim(zone);
		std::vector<u32> & counts = app.heat[zone.id];
		if (counts.empty()) { counts.resize(dim.x * dim.y, 0u); }
		i32v2 const tile = position.value.position;
		u32 const index = (
			static_cast<u32>(tile.y) * dim.x + static_cast<u32>(tile.x)
		);
		counts[index] += 1u;
	}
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
		impl_app_heat_update(app);
		if (app.timestamp.tick % csim::skStatsInterval == 0u) {
			csim::stats_sample(
				csim::StatsSampleInfo {
					.registry = app.registry,
					.timestamp = app.timestamp,
				}
			);
		}
	}
	std::chrono::duration<f64, std::milli> const elapsed = (
		std::chrono::steady_clock::now() - start
	);
	app.lastStepMilliseconds = elapsed.count();
	app.frameTickMilliseconds += elapsed.count();
	app.lastStepTicks = tickCount;
	app.tickFraction = 1.0f;
	app.perfFrameTicks += tickCount;
}

// stops forwarding, to anything
static
auto impl_app_forward_stop(csim::App & app) -> void
{
	app.forwardTarget.reset();
	app.forwardCharacter.reset();
	app.forwardCrime = false;
}

// longest to forward for without a milestone, or anything of a crime
static constexpr csim::CalendarDuration skImplAppMilestoneLongest = (
	csim::calendar_days(1u)
);
static constexpr csim::CalendarDuration skImplAppCrimeLongest = (
	csim::calendar_days(10u)
);

// returns what a step of a crime is called
static
auto impl_app_crime_step_label(csim::CrimeStep const step) -> char const *
{
	switch (step) {
		case csim::CrimeStep::Tailing: return "tails";
		case csim::CrimeStep::LostThem: return "lost";
		case csim::CrimeStep::LearnedAddress: return "found the home of";
		case csim::CrimeStep::WatchingHouse: return "watches the house of";
		case csim::CrimeStep::LearnedSomething: return "learned about";
		case csim::CrimeStep::PeekedIn: return "peeked in on";
		case csim::CrimeStep::AskedAround: return "asked about";
		case csim::CrimeStep::PickedTime: return "picked when to rob";
		case csim::CrimeStep::TriedDoor: return "tried the door of";
		case csim::CrimeStep::PickedLock: return "picked the lock of";
		case csim::CrimeStep::Stole: return "stole from a store, after";
		case csim::CrimeStep::Panicked: return "panicked, after";
		case csim::CrimeStep::BackedOff: return "backed off from";
		case csim::CrimeStep::BrokeIn: return "broke in on";
		case csim::CrimeStep::GotAway: return "got away from";
		case csim::CrimeStep::GaveUp: return "gave up on";
		case csim::CrimeStep::SeenActingOddly: return "was found odd by";
		case csim::CrimeStep::Caught: return "was caught by";
		case csim::CrimeStep::Discovered: return "was robbed by";
		case csim::CrimeStep::Accused: return "accuses";
	}
	return "";
}

// forwards to the next step of a crime, or any when unset
static
auto impl_app_forward_crime(
	csim::App & app,
	std::optional<csim::CrimeStep> const step
) -> void
{
	impl_app_forward_stop(app);
	app.forwardTarget = app.timestamp + skImplAppCrimeLongest;
	app.forwardCrime = true;
	app.forwardCrimeStep = step;
	app.forwardCrimeWho = (
		app.crimesSelectedOnly ? app.selected : std::nullopt
	);
	app.forwardCrimeSeen = csim::crime_log().size();
	app.forwardResult.clear();
	app.paused = true;
}

// stops forwarding once there is a step of a crime like it
static
auto impl_app_forward_crime_update(csim::App & app) -> void
{
	if (!app.forwardCrime) { return; }
	srat::slice<csim::CrimeLogEntry const> const log = csim::crime_log();
	for (usize index = app.forwardCrimeSeen; index < log.size(); ++index) {
		csim::CrimeLogEntry const & entry = log[index];
		bool const fits = (
			(!app.forwardCrimeStep || entry.step == *app.forwardCrimeStep)
			&& (!app.forwardCrimeWho || entry.who == *app.forwardCrimeWho)
		);
		if (!fits) { continue; }
		impl_app_forward_stop(app);
		app.selected = entry.who;
		app.cameraGoTo = entry.who;
		return;
	}
	app.forwardCrimeSeen = log.size();
}

// forwards to the character's next milestone
static
auto impl_app_forward_milestone(
	csim::App & app,
	entt::entity const character
) -> void
{
	app.forwardTarget = app.timestamp + skImplAppMilestoneLongest;
	app.forwardCharacter = character;
	app.forwardMilestone = csim::render_milestone_state(
		app.registry,
		character,
		app.timestamp,
		{}
	);
	app.forwardResult.clear();
	app.paused = true;
}

// stops forwarding once the character being forwarded for has a milestone
static
auto impl_app_forward_milestone_update(csim::App & app) -> void
{
	if (!app.forwardCharacter) { return; }
	if (!app.registry.valid(*app.forwardCharacter)) {
		impl_app_forward_stop(app);
		return;
	}
	csim::RenderMilestoneState const state = csim::render_milestone_state(
		app.registry,
		*app.forwardCharacter,
		app.timestamp,
		app.forwardMilestone
	);
	std::string const text = (
		csim::render_milestone_text(app.forwardMilestone, state)
	);
	app.forwardMilestone = state;
	if (text.empty()) { return; }
	app.forwardResult = text;
	impl_app_forward_stop(app);
}

// runs up to a number of ticks, stopping early to keep the frame rate, or at
//   the milestone being forwarded to
// always runs at least one, returns how many were run
static
auto impl_app_step_budgeted(csim::App & app, u64 const tickCount) -> u32
{
	f64 const budget = (
		skImplAppFrameMilliseconds
		- skImplAppFrameSpareMilliseconds
		- app.frameOtherMilliseconds
	);
	f64 worst = 0.0;
	u32 ran = 0u;
	while (ran < tickCount) {
		// -- stop unless another tick is likely to fit
		f64 const likely = std::max(worst, app.frameTickCost);
		bool const fits = app.frameTickMilliseconds + likely <= budget;
		if (ran > 0u && !fits) { break; }

		// -- run it
		impl_app_step(app, 1u);
		worst = std::max(worst, app.lastStepMilliseconds);
		ran += 1u;

		// -- stop at whatever it is forwarding to
		bool const forwarding = app.forwardTarget.has_value();
		impl_app_forward_milestone_update(app);
		impl_app_forward_crime_update(app);
		if (forwarding && !app.forwardTarget) { break; }
	}

	// -- remember how long ticks take
	app.frameTickCost = (
		std::max(
			worst,
			app.frameTickCost * skImplAppFrameWorstDecay
		)
	);
	app.lastStepMilliseconds = app.frameTickMilliseconds;
	app.lastStepTicks = ran;
	return ran;
}

// -----------------------------------------------------------------------------
// -- loading
// -----------------------------------------------------------------------------

// share of the screen the loading window covers
static constexpr f32 skImplAppLoadingCover = 0.92f;

// the spinner: its size, its dots, and frames for a full turn
static constexpr f32 skImplAppSpinnerRadius = 28.0f;
static constexpr u32 skImplAppSpinnerDots = 12u;
static constexpr u32 skImplAppSpinnerFrames = 60u;

// draws a ring of dots, the brightest one turning a step each frame, so it
//   stops when frames do
static
auto impl_app_spinner(u64 const frame) -> void
{
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	ImVec2 const cursor = ImGui::GetCursorScreenPos();
	f32 const width = ImGui::GetContentRegionAvail().x;
	ImVec2 const center {
		cursor.x + width * 0.5f,
		cursor.y + skImplAppSpinnerRadius,
	};
	f32 const turn = (
		static_cast<f32>(frame % skImplAppSpinnerFrames)
		/ static_cast<f32>(skImplAppSpinnerFrames)
	);
	f32 const step = 1.0f / static_cast<f32>(skImplAppSpinnerDots);
	for (u32 dot = 0u; dot < skImplAppSpinnerDots; ++dot) {
		f32 const place = static_cast<f32>(dot) * step;
		f32 const angle = place * 2.0f * std::numbers::pi_v<f32>;
		// brightest at the head, fading behind it
		f32 const behind = std::fmod(turn - place + 1.0f, 1.0f);
		f32 const light = 1.0f - behind;
		draw->AddCircleFilled(
			ImVec2 {
				center.x + std::cos(angle) * skImplAppSpinnerRadius,
				center.y + std::sin(angle) * skImplAppSpinnerRadius,
			},
			2.0f + 3.0f * light,
			IM_COL32(220, 220, 230, static_cast<u8>(40.0f + 215.0f * light))
		);
	}
	ImGui::Dummy(ImVec2 { width, skImplAppSpinnerRadius * 2.0f });
}

// builds as much of the scenario as fits in a frame, and shows how far along
//   it is over most of the screen
static
auto impl_app_scenario_build(csim::App & app) -> void
{
	// -- as much as a frame allows
	bool const done = csim::scenario_build_step(
		*app.scenarioBuild,
		skImplAppFrameMilliseconds - skImplAppFrameSpareMilliseconds
	);
	app.scenarioBuildFrames += 1u;
	if (done) {
		impl_app_scenario_built(app);
		return;
	}

	// -- a bare window over most of the screen
	csim::ScenarioBuildProgress const progress = (
		csim::scenario_build_progress(*app.scenarioBuild)
	);
	ImGuiViewport const * const screen = ImGui::GetMainViewport();
	ImGui::SetNextWindowViewport(screen->ID);
	ImGui::SetNextWindowPos(
		ImVec2 {
			screen->WorkPos.x + screen->WorkSize.x * 0.5f,
			screen->WorkPos.y + screen->WorkSize.y * 0.5f,
		},
		ImGuiCond_Always,
		ImVec2 { 0.5f, 0.5f }
	);
	ImGui::SetNextWindowSize(
		ImVec2 {
			screen->WorkSize.x * skImplAppLoadingCover,
			screen->WorkSize.y * skImplAppLoadingCover,
		},
		ImGuiCond_Always
	);
	ImGuiWindowFlags const flags = (
		ImGuiWindowFlags_NoDecoration
		| ImGuiWindowFlags_NoMove
		| ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoDocking
		| ImGuiWindowFlags_NoNav
	);
	ImGui::SetNextWindowFocus();
	if (ImGui::Begin("##loading", nullptr, flags)) {
		// -- in the middle: the spinner, the bar, and what is being built
		f32 const line = ImGui::GetTextLineHeightWithSpacing();
		f32 const height = skImplAppSpinnerRadius * 2.0f + line * 4.0f;
		ImGui::SetCursorPosY(
			std::max((ImGui::GetWindowHeight() - height) * 0.5f, 0.0f)
		);
		impl_app_spinner(app.scenarioBuildFrames);
		ImGui::Dummy(ImVec2 { 0.0f, line });
		f32 const width = ImGui::GetContentRegionAvail().x;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + width * 0.15f);
		ImGui::ProgressBar(progress.fraction, ImVec2 { width * 0.7f, 0.0f });
		std::string const text = std::format(
			"{}  -  frame {}",
			progress.stage,
			app.scenarioBuildFrames
		);
		f32 const textWidth = ImGui::CalcTextSize(text.c_str()).x;
		ImGui::SetCursorPosX(
			ImGui::GetCursorPosX() + std::max((width - textWidth) * 0.5f, 0.0f)
		);
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::End();
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

auto csim::app_create() -> App *
{
	App * const app = new App {};
	// a still through a cctv camera needs a town with cameras in it
	bool const cctv = std::getenv("CSIM_VIEWPORT_CCTV") != nullptr;
	impl_app_scenario_start(
		*app,
		cctv ? ScenarioKind::SmallTown : ScenarioKind::Plaza
	);
	app->serial = (
		executor_create(
			ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 16u }
		)
	);
	app->parallel = executor_create(
		ExecutorCreateInfo {
			.workerCount = u32_max(1u, std::thread::hardware_concurrency()),
			.minChunkSize = 16u,
		}
	);
	app->paused = true;
	app->runInParallel = true;
	app->speedIndex = 0u;
	app->tickDebt = 0.0;
	app->lastFrame = std::chrono::steady_clock::now();
	app->zoom = 1.0f;
	return app;
}

auto csim::app_destroy(App * const app) -> void
{
	impl_app_scenario_stop(*app);
	executor_destroy(app->parallel);
	executor_destroy(app->serial);
	delete app;
}

// -----------------------------------------------------------------------------
// -- panels
// -----------------------------------------------------------------------------

// returns the next timestamp after `now` at the hour and minute
static
auto impl_app_forward_target(
	csim::CalendarTimestamp const now,
	u32 const hour,
	u32 const minute
) -> csim::CalendarTimestamp
{
	u64 const dayStart = now.tick - now.tick % csim::skCalendarTicksPerDay;
	csim::CalendarTimestamp const today {
		dayStart
		+ hour * csim::skCalendarTicksPerHour
		+ minute * csim::skCalendarTicksPerMinute
	};
	if (today > now) { return today; }
	return today + csim::calendar_days(1u);
}

// lets a number be picked from [0, count) in a drop down
static
auto impl_app_combo_number(
	char const * const id,
	u32 & value,
	u32 const count
) -> void
{
	char preview[16];
	std::snprintf(preview, sizeof(preview), "%02u", value);
	ImGui::SetNextItemWidth(60.0f);
	if (!ImGui::BeginCombo(id, preview)) { return; }
	for (u32 option = 0u; option < count; ++option) {
		char label[16];
		std::snprintf(label, sizeof(label), "%02u", option);
		if (ImGui::Selectable(label, option == value)) { value = option; }
	}
	ImGui::EndCombo();
}

static
auto impl_app_panel_clock(csim::App & app) -> void
{
	if (!ImGui::Begin("Clock")) {
		ImGui::End();
		return;
	}

	// -- time of day
	csim::CalendarDate const date = csim::calendar_date(app.timestamp);
	ImGui::Text("%02u:%02u:%02u", date.hour, date.minute, date.second);

	// -- date, counted from one
	ImGui::Text(
		"day %u of month %u, year %llu",
		date.day + 1u,
		date.month + 1u,
		static_cast<unsigned long long>(date.year + 1u)
	);
	ImGui::TextUnformatted(csim::calendar_weekday_name(date.weekday));
	ImGui::TextDisabled(
		"tick %llu",
		static_cast<unsigned long long>(app.timestamp.tick)
	);

	// -- forward to a time of day
	ImGui::Separator();
	ImGui::TextUnformatted("hour");
	ImGui::SameLine(80.0f);
	ImGui::TextUnformatted("minute");
	impl_app_combo_number(
		"##forward-hour",
		app.forwardHour,
		static_cast<u32>(csim::skCalendarHoursPerDay)
	);
	ImGui::SameLine(80.0f);
	impl_app_combo_number(
		"##forward-minute",
		app.forwardMinute,
		static_cast<u32>(csim::skCalendarMinutesPerHour)
	);

	// -- start, or show progress and allow cancelling
	if (!app.forwardTarget) {
		if (ImGui::Button("forward")) {
			app.forwardTarget = (
				impl_app_forward_target(
					app.timestamp,
					app.forwardHour,
					app.forwardMinute
				)
			);
		}
		ImGui::End();
		return;
	}
	u64 const remaining = (*app.forwardTarget - app.timestamp).ticks;
	ImGui::Text(
		"forwarding, %llu ticks left",
		static_cast<unsigned long long>(remaining)
	);
	if (ImGui::Button("cancel")) { impl_app_forward_stop(app); }

	ImGui::End();
}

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


	// -- jumps ahead without anything happening in between
	ImGui::SameLine();
	if (ImGui::Button("skip a day")) {
		app.timestamp = app.timestamp + csim::calendar_days(1u);
		impl_app_forward_stop(app);
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("only sets the clock, nothing happens in between");
	}

	// -- speed
	ImGui::TextUnformatted("speed");
	std::string const speedName = (
		std::to_string(skImplAppSpeeds[app.speedIndex]) + "x"
	);
	if (ImGui::BeginCombo("##speed", speedName.c_str())) {
		for (usize index = 0u; index < skImplAppSpeeds.size(); ++index) {
			std::string const name = std::to_string(skImplAppSpeeds[index]) + "x";
			if (ImGui::Selectable(name.c_str(), index == app.speedIndex)) {
				app.speedIndex = index;
			}
		}
		ImGui::EndCombo();
	}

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
	// -- scenario
	// enum names aren't null terminated, so they are copied into strings
	ImGui::TextUnformatted("scenario");
	csim::ScenarioKind const current = csim::scenario_kind(app.scenario);
	std::string const currentName { csim::enum_name(current) };
	std::optional<csim::ScenarioKind> next;
	if (ImGui::BeginCombo("##scenario", currentName.c_str())) {
		srat::array<csim::ScenarioKind, 9> const kinds {{
			csim::ScenarioKind::Doorway,
			csim::ScenarioKind::Eavesdrop,
			csim::ScenarioKind::Plaza,
			csim::ScenarioKind::SmallTown,
			csim::ScenarioKind::MediumTown,
			csim::ScenarioKind::LargeTown,
			csim::ScenarioKind::HugeTown,
			csim::ScenarioKind::City,
			csim::ScenarioKind::Metropolis,
		}};
		for (csim::ScenarioKind const kind : kinds) {
			std::string const name { csim::enum_name(kind) };
			if (ImGui::Selectable(name.c_str(), kind == current)) {
				next = kind;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SliderInt("history years", &app.historyYears, 0, 20);
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip(
			"years of social history played out before the world begins,"
			" from the next restart\n0 makes everything up as it is"
		);
	}
	ImGui::SliderInt(
		"population count", &app.populationPercent, 1, 100, "%d%%",
		ImGuiSliderFlags_AlwaysClamp
	);
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip(
			"share of homes in the towns and cities that anyone lives in,"
			" from the next restart\nthe rest stand empty"
		);
	}
	if (ImGui::Button("Restart scenario")) { next = current; }
	if (next) {
		impl_app_scenario_stop(app);
		impl_app_scenario_start(app, *next);
	}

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

// returns true if the zone is on the floor being viewed
static
auto impl_app_view_shows(
	csim::App const & app,
	csim::Zone const zone
) -> bool
{
	return csim::zone_level(zone) == app.viewLevel;
}

// returns the cell of the world view the position is drawn in
static
auto impl_app_view_cell(
	csim::App const & app,
	csim::ZonePosition const & position
) -> i32v2
{
	i32v2 const world = (
		csim::zone_local_to_world(position.zone, position.position)
	);
	return world - app.grid.worldOrigin;
}

// returns where the character is drawn in the world view, in cells, if it is
//   on the floor being viewed
static
auto impl_app_view_character(
	csim::App const & app,
	entt::entity const character
) -> std::optional<ImVec2>
{
	csim::RenderCharacterPlace const place = (
		csim::render_character_place(
			app.registry,
			character,
			app.tickFraction
		)
	);
	if (!impl_app_view_shows(app, place.zone)) { return std::nullopt; }
	return ImVec2(
		place.world.x - static_cast<f32>(app.grid.worldOrigin.x),
		place.world.y - static_cast<f32>(app.grid.worldOrigin.y)
	);
}

// returns the character drawn at the point in the world view, in cells
static
auto impl_app_view_pick_character(
	csim::App const & app,
	ImVec2 const point
) -> std::optional<entt::entity>
{
	for (csim::RenderCharacter const & character : app.characters) {
		f32 const x = point.x - character.cell.x;
		f32 const y = point.y - character.cell.y;
		bool const inside = x >= 0.0f && x < 1.0f && y >= 0.0f && y < 1.0f;
		if (inside) { return character.entity; }
	}
	return std::nullopt;
}

// returns the position seen in a cell of the world view, which is on a lower
//   floor where the viewed one has nothing
static
auto impl_app_view_pick(
	csim::App const & app,
	i32v2 const cell
) -> std::optional<csim::ZonePosition>
{
	i32v2 const world = cell + app.grid.worldOrigin;
	std::optional<csim::ZonePosition> picked {};
	for (csim::Zone const zone : csim::scenario_zones(app.scenario)) {
		// -- check if visible in the cell
		i32 const level = csim::zone_level(zone);
		if (level > app.viewLevel) { continue; }
		i32v2 const position = csim::zone_world_to_local(zone, world);
		if (!csim::zone_contains(zone, position)) { continue; }
		csim::Tile const tile = csim::zone_tile(zone, position);
		if (tile.kind == csim::TileKind::Gap) { continue; }

		// -- keep the highest
		if (picked && level < csim::zone_level(picked->zone)) { continue; }
		picked = csim::ZonePosition { .zone = zone, .position = position };
	}
	return picked;
}

// longest line that can still be on screen
static constexpr u64 skImplAppSpeechLongestTicks = 120u;

// returns a line as text, with where and when for an invitation
static
auto impl_app_speech_plain_text(
	csim::CommunicationContent const & content
) -> std::string
{
	csim::CommunicationPlan const & plan = content.plan;
	bool const invitation = (
		(
			content.kind == csim::CommunicationKind::Gathering
			|| content.kind == csim::CommunicationKind::Invitation
		)
		&& csim::zone_region_valid(plan.region)
	);
	if (!invitation) {
		return std::string { csim::render_speech_text(content.kind) };
	}
	csim::CalendarDate const start = csim::calendar_date(plan.start);
	return std::format(
		"{} at {:02}:{:02}?",
		csim::zone_region_name(plan.region),
		start.hour,
		start.minute
	);
}

// returns what a line says
static
auto impl_app_speech_line_text(
	csim::CommunicationContent const & content
) -> std::string
{
	if (content.kind == csim::CommunicationKind::Gossip) {
		return csim::render_memory_report_text(content.report);
	}
	if (content.kind == csim::CommunicationKind::Opinion) {
		return csim::render_memory_opinion_text(
			content.report,
			content.opinion
		);
	}
	bool const question = (
		content.kind == csim::CommunicationKind::Question
		|| content.kind == csim::CommunicationKind::Answer
		|| content.kind == csim::CommunicationKind::Account
	);
	if (question) { return csim::render_memory_question_text(content); }
	if (content.kind == csim::CommunicationKind::Police) {
		return csim::police_talk_text(content);
	}
	return impl_app_speech_plain_text(content);
}

// drawn bubbles, how drunk it takes for each, and ticks one takes to rise
static constexpr u32 skImplAppBubbleDrunk = 15u;
static constexpr f32 skImplAppBubbleRise = 6.0f;

// draws bubbles rising from the heads of anyone who had too much to drink
static
auto impl_app_world_bubbles_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	f32 const time = (
		static_cast<f32>(app.timestamp.tick % 1000u) + app.tickFraction
	) / skImplAppBubbleRise;
	auto const view = (
		app.registry.view<csim::CharacterComponentIntoxication const>()
	);
	for (auto const [character, intoxication] : view.each()) {
		u32 const count = intoxication.level / 10u / skImplAppBubbleDrunk;
		if (count == 0u) { continue; }
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, character)
		);
		if (!cell) { continue; }
		for (u32 bubble = 0u; bubble < count; ++bubble) {
			// -- each a little later than the one before
			f32 const offset = static_cast<f32>(bubble) / static_cast<f32>(count);
			f32 const phase = time + offset;
			f32 const rise = phase - std::floor(phase);
			f32 const sway = std::sin(phase * 5.0f) * 0.15f;
			f32 const side = (bubble % 2u == 0u) ? 0.15f : -0.15f;
			ImVec2 const at = origin + ImVec2(
				cell->x + 0.5f + side + sway,
				cell->y - rise * 0.9f
			) * cellSize;
			u32 const alpha = static_cast<u32>((1.0f - rise) * 220.0f);
			drawList->AddCircle(
				at,
				cellSize * (0.06f + 0.08f * rise),
				IM_COL32(255, 210, 120, alpha)
			);
		}
	}
}

// draws each speaker's latest recent line as small text above its head
static
auto impl_app_world_speech_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	ImFont * const font = ImGui::GetFont();
	f32 const textSize = cellSize * 0.6f;
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	std::vector<entt::entity> drawn;

	// -- lines still being said
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > skImplAppSpeechLongestTicks) { break; }
		if (age > action.duration.ticks) { continue; }

		// -- nothing but pleasantries
		bool const noise = (
			action.content.kind == csim::CommunicationKind::Greet
			|| action.content.kind == csim::CommunicationKind::MakeWay
		);
		if (noise) { continue; }
		if (std::ranges::contains(drawn, action.speaker)) { continue; }
		drawn.emplace_back(action.speaker);

		// -- follow the speaker
		if (!app.registry.valid(action.speaker)) { continue; }
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, action.speaker)
		);
		if (!cell) { continue; }

		// -- text centred above the speaker's tile
		std::string const text = impl_app_speech_line_text(action.content);
		ImVec2 const size = (
			font->CalcTextSizeA(
				textSize,
				FLT_MAX,
				0.0f,
				text.data(),
				text.data() + text.size()
			)
		);
		ImVec2 const anchor = (
			origin
			+ ImVec2(cell->x + 0.5f, cell->y) * cellSize
		);
		ImVec2 const padding { 2.0f, 1.0f };
		ImVec2 const min = anchor - ImVec2(size.x * 0.5f, size.y) - padding;
		drawList->AddRectFilled(
			min,
			min + size + padding * 2.0f,
			IM_COL32(0, 0, 0, 200),
			3.0f
		);
		drawList->AddText(
			font,
			textSize,
			min + padding,
			IM_COL32(255, 255, 255, 255),
			text.data(),
			text.data() + text.size()
		);
	}
}

// returns the color a region is outlined in, by the kind of site it is part
//   of, grey when it belongs to no site
static
auto impl_app_region_color(csim::ZoneRegion const region) -> ImU32
{
	std::optional<csim::WorldSite> const site = (
		csim::world_site_of_region(region)
	);
	if (!site) { return IM_COL32(200, 200, 200, 160); }
	switch (csim::world_site_kind(*site)) {
		case csim::WorldSiteKind::Store: return IM_COL32(255, 160, 60, 220);
		case csim::WorldSiteKind::Meeting: return IM_COL32(200, 120, 255, 220);
		case csim::WorldSiteKind::Vehicle: return IM_COL32(255, 220, 80, 220);
		case csim::WorldSiteKind::Workplace:
			return IM_COL32(110, 170, 255, 220);
		case csim::WorldSiteKind::Home: return IM_COL32(120, 220, 140, 160);
	}
	return IM_COL32(200, 200, 200, 160);
}

// draws an outline and the name of every region, colored by its site
static
auto impl_app_world_regions_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	ImFont * const font = ImGui::GetFont();
	f32 const textSize = std::max(cellSize * 0.6f, 9.0f);
	for (
		csim::ZoneRegion const region
		: csim::scenario_zone_regions(app.scenario)
	) {
		csim::Zone const zone = csim::zone_region_zone(region);
		if (!impl_app_view_shows(app, zone)) { continue; }

		// -- outline over the region's tiles
		i32bbox2 const bounds = csim::zone_region_bounds(region);
		i32v2 const cellMin = impl_app_view_cell(app, { zone, bounds.min });
		i32v2 const cellMax = impl_app_view_cell(app, { zone, bounds.max });
		ImVec2 const min = origin + ImVec2(
			static_cast<f32>(cellMin.x),
			static_cast<f32>(cellMin.y)
		) * cellSize;
		ImVec2 const max = origin + ImVec2(
			static_cast<f32>(cellMax.x + 1),
			static_cast<f32>(cellMax.y + 1)
		) * cellSize;
		ImU32 const color = impl_app_region_color(region);
		drawList->AddRect(min, max, color, 0.0f, 0, 1.5f);

		// -- name in the top left corner
		std::string_view const name = csim::zone_region_name(region);
		drawList->AddText(
			font,
			textSize,
			min + ImVec2(2.0f, 1.0f),
			color,
			name.data(),
			name.data() + name.size()
		);
	}
}

// returns the color a line is shown in, by how well it was made out
static
auto impl_app_clarity_color(
	csim::CharacterHearingClarity const clarity
) -> ImVec4
{
	switch (clarity) {
		case csim::CharacterHearingClarity::Clear:
			return ImVec4(0.5f, 1.0f, 0.6f, 1.0f);
		case csim::CharacterHearingClarity::Partial:
			return ImVec4(1.0f, 0.85f, 0.4f, 1.0f);
		case csim::CharacterHearingClarity::Muffled:
			return ImVec4(0.55f, 0.55f, 0.6f, 1.0f);
	}
	return ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
}

// draws text centred above a point, on a dark background
static
auto impl_app_text_above(
	ImDrawList * const drawList,
	ImVec2 const anchor,
	f32 const textSize,
	std::string const & text,
	ImU32 const color
) -> void
{
	ImFont * const font = ImGui::GetFont();
	ImVec2 const size = font->CalcTextSizeA(
		textSize,
		FLT_MAX,
		0.0f,
		text.data(),
		text.data() + text.size()
	);
	ImVec2 const padding { 2.0f, 1.0f };
	ImVec2 const min = anchor - ImVec2(size.x * 0.5f, size.y) - padding;
	drawList->AddRectFilled(
		min,
		min + size + padding * 2.0f,
		IM_COL32(0, 0, 0, 210),
		3.0f
	);
	drawList->AddText(
		font,
		textSize,
		min + padding,
		color,
		text.data(),
		text.data() + text.size()
	);
}

// returns what the selected character makes of something said to it or others
static
auto impl_app_heard_text(
	entt::entity const listener,
	csim::CharacterHearingEntry const & entry
) -> std::string
{
	csim::SpeechAction const & action = csim::speech_log()[entry.speech];
	switch (entry.clarity) {
		case csim::CharacterHearingClarity::Clear:
			return impl_app_speech_line_text(action.content);
		case csim::CharacterHearingClarity::Partial:
			return "~ " + impl_app_speech_line_text(
				csim::character_hearing_distort(
					action.content,
					listener,
					entry.speech
				)
			);
		case csim::CharacterHearingClarity::Muffled:
			return "garble garble garble";
	}
	return {};
}

// someone who is after someone else
struct ImplAppStalking {
	entt::entity stalker;
	entt::entity target;
	// for a cult, rather than for the fun of it
	bool cult;
	// walking after them right now, or waiting where they might turn up
	bool following;
	bool lurking;
	csim::CalendarTimestamp since;
};

// returns everyone who is after someone else
static
auto impl_app_stalking(
	csim::App const & app
) -> std::vector<ImplAppStalking>
{
	std::vector<ImplAppStalking> all {};
	auto const add = [&](
		entt::entity const character,
		entt::entity const target,
		bool const cult,
		csim::CalendarTimestamp const since
	) {
		if (!app.registry.valid(target)) { return; }
		auto const * const agenda = (
			app.registry.try_get<csim::CharacterComponentAgenda>(character)
		);
		std::optional<csim::CharacterAgendaEntry> const entry = (
			agenda ? agenda->agendaAtTimestamp(app.timestamp) : std::nullopt
		);
		all.emplace_back(
			ImplAppStalking {
				.stalker = character,
				.target = target,
				.cult = cult,
				.following = csim::character_following(app.registry, character),
				.lurking = (
					entry
					&& entry->purpose == csim::CharacterAgendaPurpose::Follow
				),
				.since = since,
			}
		);
	};

	// -- for a cult
	auto const members = (
		app.registry.view<csim::CharacterComponentCult const>()
	);
	for (auto const [character, member] : members.each()) {
		if (member.cult.id == 0u) { continue; }
		add(character, member.target, true, member.targetSince);
	}

	// -- or for the fun of it
	auto const stalkers = (
		app.registry.view<csim::CharacterComponentStalker const>()
	);
	for (auto const [character, stalker] : stalkers.each()) {
		add(character, stalker.target, false, stalker.since);
	}
	return all;
}

// draws a line from everyone who is after someone else to whoever that is
static
auto impl_app_world_stalking_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	for (ImplAppStalking const & stalking : impl_app_stalking(app)) {
		std::optional<ImVec2> const from = (
			impl_app_view_character(app, stalking.stalker)
		);
		std::optional<ImVec2> const to = (
			impl_app_view_character(app, stalking.target)
		);
		if (!from || !to) { continue; }

		// -- bright while at it, with a circle around the target
		bool const active = stalking.following || stalking.lurking;
		i32 const alpha = active ? 230 : 70;
		ImU32 const color = (
			stalking.cult
			? IM_COL32(255, 90, 90, alpha)
			: IM_COL32(210, 120, 255, alpha)
		);
		ImVec2 const half { 0.5f, 0.5f };
		ImVec2 const target = origin + (*to + half) * cellSize;
		drawList->AddLine(
			origin + (*from + half) * cellSize,
			target,
			color,
			active ? 2.5f : 1.0f
		);
		drawList->AddCircle(target, cellSize * 0.7f, color, 0, 2.0f);
	}
}

// draws a line from everyone watching someone to whoever that is, with how
//   many watch them and how much each has made out
static
auto impl_app_world_watching_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	f32 const textSize = std::max(cellSize * 0.45f, 10.0f);
	ImVec2 const half { 0.5f, 0.5f };
	ImU32 const color = IM_COL32(90, 220, 255, 190);
	std::unordered_map<entt::entity, u32> watchers {};
	auto const view = app.registry.view<csim::CharacterComponentWatch const>();
	for (auto const [character, watch] : view.each()) {
		if (!app.registry.valid(watch.subject)) { continue; }
		watchers[watch.subject] += 1u;
		std::optional<ImVec2> const from = (
			impl_app_view_character(app, character)
		);
		std::optional<ImVec2> const to = (
			impl_app_view_character(app, watch.subject)
		);
		if (!from || !to) { continue; }
		ImVec2 const start = origin + (*from + half) * cellSize;
		ImVec2 const end = origin + (*to + half) * cellSize;
		drawList->AddLine(start, end, color, 1.5f);

		// -- an arrow halfway, so that it is clear who watches whom
		ImVec2 const along = end - start;
		f32 const length = std::sqrt(along.x * along.x + along.y * along.y);
		if (length > 1.0f) {
			ImVec2 const forward = along / length;
			ImVec2 const side { -forward.y, forward.x };
			ImVec2 const tip = start + along * 0.5f + forward * cellSize * 0.2f;
			drawList->AddTriangleFilled(
				tip,
				tip - forward * cellSize * 0.4f + side * cellSize * 0.2f,
				tip - forward * cellSize * 0.4f - side * cellSize * 0.2f,
				color
			);
		}

		// -- what it has made out so far
		auto const * const memory = (
			app.registry.try_get<csim::CharacterComponentMemory>(character)
		);
		if (!memory) { continue; }
		for (csim::MemoryInView const & seen : memory->inView()) {
			if (seen.entity != watch.subject) { continue; }
			impl_app_text_above(
				drawList,
				origin + ImVec2(from->x + 0.5f, from->y) * cellSize,
				textSize,
				std::format(
					"watching: {} traits{}",
					seen.traits.count(),
					seen.guess ? "" : ", face"
				),
				IM_COL32(90, 220, 255, 255)
			);
		}
	}

	// -- and how many watch each
	for (auto const [subject, count] : watchers) {
		std::optional<ImVec2> const cell = impl_app_view_character(app, subject);
		if (!cell) { continue; }
		ImVec2 const at = origin + (*cell + half) * cellSize;
		drawList->AddCircle(at, cellSize * 0.75f, color, 0, 2.0f);
		impl_app_text_above(
			drawList,
			origin + ImVec2(cell->x + 0.5f, cell->y + 1.7f) * cellSize,
			textSize,
			std::format("watched by {}", count),
			IM_COL32(90, 220, 255, 255)
		);
	}
}

// shows what the selected character makes of everyone it sees and hears
static
auto impl_app_world_senses_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- whoever it is, with where it looks
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	entt::entity const character = *app.selected;
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(character)
	);
	std::optional<ImVec2> const eye = impl_app_view_character(app, character);
	if (!memory || !eye) { return; }
	auto const * const activity = (
		app.registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const unconscious = (
		activity && csim::character_activity_unconscious(activity->kind)
	);
	if (unconscious) { return; }
	i32v2 const facing = (
		app.registry.get<csim::CharacterComponentFacing>(character).direction
	);
	ImVec2 const center = origin + (*eye + ImVec2(0.5f, 0.5f)) * cellSize;
	f32 const radius = (
		static_cast<f32>(
			csim::character_perception_sight_radius(app.registry, character)
		) * cellSize
	);
	bool const turned = facing.x != 0 || facing.y != 0;
	f32 const angle = std::atan2(
		static_cast<f32>(facing.y),
		static_cast<f32>(facing.x)
	);
	f32 const pi = std::numbers::pi_v<f32>;
	f32 const half = turned ? pi * 0.5f : pi;
	drawList->PathArcTo(center, radius, angle - half, angle + half, 48);
	drawList->PathStroke(IM_COL32(120, 220, 255, 120), ImDrawFlags_Closed, 1.5f);

	// -- and how close it makes out clothes and faces
	struct Range { i32 tiles; ImU32 color; };
	srat::array<Range, 2> const ranges {{
		{ csim::skMemoryClothesRange, IM_COL32(255, 200, 90, 150) },
		{ csim::skMemoryFaceRange, IM_COL32(100, 255, 130, 200) },
	}};
	for (Range const & range : ranges) {
		drawList->PathArcTo(
			center,
			(static_cast<f32>(range.tiles) + 0.5f) * cellSize,
			angle - half,
			angle + half,
			32
		);
		drawList->PathStroke(range.color, 0, 1.5f);
	}

	// -- everyone in view, and what it can make out of them
	f32 const textSize = std::max(cellSize * 0.5f, 10.0f);
	csim::MemoryPersonaTable const & table = memory->personas();
	std::vector<entt::entity> seen {};
	for (csim::MemoryInView const & view : memory->inView()) {
		seen.emplace_back(view.entity);
		if (!app.registry.valid(view.entity)) { continue; }
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, view.entity)
		);
		if (!cell || !table.valid(view.persona)) { continue; }
		csim::MemoryPersonaData const & data = table.data(view.persona);
		bool const voice = (
			(data.cues & static_cast<u8>(csim::MemoryPersonaCue::Voice)) != 0u
		);
		std::string last = "";
		for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
			auto const trait = static_cast<csim::CharacterTrait>(index);
			if (view.traits.get(trait) == 0u) { continue; }
			last += std::format(
				"{}{}",
				last.empty() ? "" : ", ",
				csim::character_trait_value_name(trait, view.traits.get(trait))
			);
		}
		std::string const text = std::format(
			"{}{} ({} traits{}{})",
			csim::render_memory_persona_text(table, view.persona),
			view.guess ? "?" : "",
			view.traits.count(),
			view.guess ? "" : ", face",
			voice ? ", voice" : ""
		);
		impl_app_text_above(
			drawList,
			origin + ImVec2(cell->x + 0.5f, cell->y + 2.4f) * cellSize,
			textSize * 0.8f,
			last.empty() ? "nothing yet" : last,
			IM_COL32(200, 200, 200, 255)
		);

		// -- where their face can be made out from, green from here
		i32v2 const turned = (
			app.registry.get<csim::CharacterComponentFacing>(view.entity)
			.direction
		);
		bool const watched = (
			csim::character_watch_subject(app.registry, character)
			== view.entity
		);
		f32 const range = static_cast<f32>(
			csim::skMemoryFaceRange * (watched ? 2 : 1)
		);
		if (turned.x != 0 || turned.y != 0) {
			ImVec2 const at = (
				origin + (*cell + ImVec2(0.5f, 0.5f)) * cellSize
			);
			f32 const towards = std::atan2(
				static_cast<f32>(turned.y),
				static_cast<f32>(turned.x)
			);
			bool const shown = csim::memory_front_shown(
				turned,
				(
					app.registry.get<csim::CharacterComponentPosition>(character)
						.value.position
					- app.registry.get<csim::CharacterComponentPosition>(
						view.entity
					).value.position
				)
			);
			drawList->PathLineTo(at);
			drawList->PathArcTo(
				at,
				(range + 0.5f) * cellSize,
				towards - pi * 0.25f,
				towards + pi * 0.25f,
				12
			);
			drawList->PathFillConvex(
				shown ? IM_COL32(100, 255, 130, 60) : IM_COL32(255, 255, 255, 30)
			);
		}

		// yellow for a guess, red for a wrong one
		bool const wrong = (
			app.registry.valid(data.believed) && data.believed != view.entity
		);
		ImU32 const sure = IM_COL32(140, 255, 160, 255);
		ImU32 const unsure = (
			wrong ? IM_COL32(255, 110, 100, 255) : IM_COL32(255, 230, 120, 255)
		);
		impl_app_text_above(
			drawList,
			origin + ImVec2(cell->x + 0.5f, cell->y + 1.0f + 0.7f) * cellSize,
			textSize,
			text,
			view.guess ? unsure : sure
		);
	}

	// -- and everything being said that it hears
	auto const * const hearing = (
		app.registry.try_get<csim::CharacterComponentHearing>(character)
	);
	if (!hearing) { return; }
	std::vector<entt::entity> heard {};
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = hearing->entries.size(); index > 0u; --index) {
		csim::CharacterHearingEntry const & entry = hearing->entries[index - 1u];
		if (entry.speech >= log.size()) { continue; }
		csim::SpeechAction const & action = log[entry.speech];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > action.duration.ticks + 2u) { continue; }
		if (!app.registry.valid(action.speaker)) { continue; }
		if (std::ranges::contains(heard, action.speaker)) { continue; }
		heard.emplace_back(action.speaker);
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, action.speaker)
		);
		if (!cell) { continue; }
		bool const visible = std::ranges::contains(seen, action.speaker);
		std::string const text = (
			(visible ? "" : "[voice] ") + impl_app_heard_text(character, entry)
		);
		impl_app_text_above(
			drawList,
			origin + ImVec2(cell->x + 0.5f, cell->y - 0.1f) * cellSize,
			textSize,
			text,
			ImGui::GetColorU32(impl_app_clarity_color(entry.clarity))
		);
	}
}

static
auto impl_app_panel_layers(csim::App & app) -> void
{
	if (!ImGui::Begin("Layers")) {
		ImGui::End();
		return;
	}
	ImGui::SeparatorText("world");
	ImGui::Checkbox("sites", &app.layers.regions);
	ImGui::Checkbox("conversations", &app.layers.conversations);
	ImGui::Checkbox("facing", &app.layers.facing);
	ImGui::Checkbox("activities", &app.layers.activities);
	ImGui::Checkbox("speech", &app.layers.speech);
	ImGui::Checkbox("stalking", &app.layers.stalking);
	ImGui::Checkbox("watching", &app.layers.watching);
	ImGui::Checkbox("transit", &app.layers.transit);
	ImGui::Checkbox("crosswalk locks", &app.layers.crosswalks);
	ImGui::Checkbox("computer networks", &app.layers.networks);
	ImGui::Checkbox("heatmap", &app.layers.heat);
	if (app.layers.heat && ImGui::Button("reset heatmap")) {
		app.heat.clear();
	}
	ImGui::SeparatorText("selected character");
	ImGui::Checkbox("path", &app.layers.selectedPath);
	ImGui::Checkbox("sight", &app.layers.selectedSight);
	ImGui::Checkbox("agenda", &app.layers.selectedAgenda);
	ImGui::Checkbox("trip", &app.layers.selectedTrip);
	ImGui::Checkbox("feelings", &app.layers.selectedFeelings);
	ImGui::Checkbox("hearing", &app.layers.selectedHearing);
	ImGui::Checkbox("senses", &app.layers.selectedSenses);
	ImGui::Checkbox("known people", &app.layers.selectedKnown);
	ImGui::SeparatorText("selected event");
	ImGui::Checkbox("who knows", &app.layers.selectedEvent);
	ImGui::End();
}

// how a character knows of an event
struct ImplAppRumor {
	entt::entity character;
	// when it saw it or was first told
	csim::CalendarTimestamp timestamp;
	csim::MemoryClaim claim;
	u8 confidence;
	// takes someone in it for someone else
	bool mistaken;
	// who told it, in order, empty when it saw for itself
	std::vector<entt::entity> tellers;
};

// returns everyone who knows of the event, in the order they learned of it
static
auto impl_app_event_rumors(
	csim::App const & app,
	csim::MemoryEvent const event
) -> std::vector<ImplAppRumor>
{
	std::vector<ImplAppRumor> rumors {};
	auto const mistaken = [&](
		entt::entity const character,
		csim::CharacterComponentMemory const & memory,
		csim::MemoryClaim const & claim
	) {
		return csim::render_memory_claim_mistaken(
			app.registry,
			claim,
			memory.personas(),
			character,
			csim::memory_event_info(event)
		);
	};
	auto const view = app.registry.view<csim::CharacterComponentMemory const>();
	for (auto const [character, memory] : view.each()) {
		// -- saw it
		bool saw = false;
		for (csim::MemoryEpisode const & episode : memory.episodes()) {
			if (episode.event != event) { continue; }
			saw = true;
			rumors.emplace_back(
				ImplAppRumor {
					.character = character,
					.timestamp = episode.createdAt,
					.claim = episode.claim,
					.confidence = episode.confidence,
					.mistaken = mistaken(character, memory, episode.claim),
					.tellers = {},
				}
			);
		}
		if (saw) { continue; }

		// -- heard about it, the first account only
		for (csim::MemoryHearsay const & hearsay : memory.hearsay()) {
			if (hearsay.event != event) { continue; }
			std::vector<entt::entity> tellers {};
			for (csim::MemoryHearsaySource const & source : hearsay.sources) {
				tellers.emplace_back(source.entity);
			}
			rumors.emplace_back(
				ImplAppRumor {
					.character = character,
					.timestamp = hearsay.sources.front().timestamp,
					.claim = hearsay.claim,
					.confidence = hearsay.confidence,
					.mistaken = mistaken(character, memory, hearsay.claim),
					.tellers = tellers,
				}
			);
			break;
		}
	}
	std::ranges::sort(
		rumors,
		{},
		[](ImplAppRumor const & rumor) {
			return std::pair {
				rumor.timestamp.tick,
				entt::to_integral(rumor.character),
			};
		}
	);
	return rumors;
}

// draws a line from anyone telling about the event to everyone listening
static
auto impl_app_world_telling_draw(
	csim::App const & app,
	csim::MemoryEvent const event,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = log.size(); index > 0u; --index) {
		// -- lines about it still being said
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > skImplAppSpeechLongestTicks) { break; }
		if (age > action.duration.ticks) { continue; }
		bool const telling = (
			action.content.kind == csim::CommunicationKind::Gossip
			&& action.content.report.event == event
			&& csim::conversation_valid(action.conversation)
		);
		if (!telling || !app.registry.valid(action.speaker)) { continue; }
		std::optional<ImVec2> const from = (
			impl_app_view_character(app, action.speaker)
		);
		if (!from) { continue; }

		// -- flash to each listener
		f32 const wave = std::sin(static_cast<f32>(ImGui::GetTime()) * 8.0f);
		u8 const alpha = static_cast<u8>(180.0f + wave * 70.0f);
		ImVec2 const half { 0.5f, 0.5f };
		for (
			entt::entity const listener
			: csim::conversation_participants(action.conversation)
		) {
			if (listener == action.speaker) { continue; }
			std::optional<ImVec2> const to = (
				impl_app_view_character(app, listener)
			);
			if (!to) { continue; }
			ImVec2 const end = origin + (*to + half) * cellSize;
			ImU32 const color = IM_COL32(255, 220, 60, alpha);
			drawList->AddLine(
				origin + (*from + half) * cellSize,
				end,
				color,
				3.0f
			);
			drawList->AddCircleFilled(end, cellSize * 0.15f, color);
		}
	}
}

// marks where the selected event happened and tints everyone who knows of it,
//   green if they saw it, yellow if they heard, red when they got it wrong
static
auto impl_app_world_event_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- selected event
	csim::MemoryEvent const event = app.selectedEvent;
	if (event.id == 0u || !csim::memory_event_valid(event)) { return; }

	// -- place
	csim::ZonePosition const place = csim::memory_event_info(event).place;
	if (impl_app_view_shows(app, place.zone)) {
		i32v2 const cell = impl_app_view_cell(app, place);
		ImVec2 const center = origin + ImVec2(
			static_cast<f32>(cell.x) + 0.5f,
			static_cast<f32>(cell.y) + 0.5f
		) * cellSize;
		ImU32 const marker = IM_COL32(255, 120, 255, 255);
		drawList->AddCircle(center, cellSize * 0.8f, marker, 0, 2.0f);
		drawList->AddCircle(center, cellSize * 0.3f, marker, 0, 2.0f);
	}

	// -- everyone who knows
	for (ImplAppRumor const & rumor : impl_app_event_rumors(app, event)) {
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, rumor.character)
		);
		if (!cell) { continue; }
		ImVec2 const min = origin + *cell * cellSize;
		ImVec2 const max = min + ImVec2(cellSize, cellSize);
		ImU32 const known = (
			rumor.tellers.empty()
			? IM_COL32(80, 255, 120, 110)
			: IM_COL32(255, 220, 60, 110)
		);
		ImU32 const color = (
			rumor.mistaken ? IM_COL32(255, 70, 70, 130) : known
		);
		drawList->AddRectFilled(min, max, color);
	}

	// -- passing it on
	impl_app_world_telling_draw(app, event, drawList, origin, cellSize);
}

// draws each conversation's reserved footprint, its spots, and a line from
//   each participant to its middle
static
auto impl_app_world_conversation_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	auto const tileMin = [&](csim::ZonePosition const & position) {
		i32v2 const cell = impl_app_view_cell(app, position);
		return origin + ImVec2(
			static_cast<f32>(cell.x),
			static_cast<f32>(cell.y)
		) * cellSize;
	};
	for (csim::Conversation const conversation : csim::conversations_active()) {
		// -- footprint
		csim::ConversationFootprint const footprint = (
			csim::conversation_footprint(conversation)
		);
		if (!impl_app_view_shows(app, footprint.zone)) { continue; }

		// those in vehicles would have to turn with them
		if (csim::transit_vehicle_of_zone(footprint.zone)) { continue; }
		bool const argument = (
			csim::conversation_kind(conversation)
			== csim::ConversationKind::Argument
		);
		ImU32 const fill = (
			argument ? IM_COL32(255, 60, 60, 80) : IM_COL32(120, 200, 255, 30)
		);
		ImU32 const edge = (
			argument ? IM_COL32(255, 80, 80, 255) : IM_COL32(120, 200, 255, 160)
		);
		ImVec2 const min = tileMin({ footprint.zone, footprint.bounds.min });
		ImVec2 const max = (
			tileMin({ footprint.zone, footprint.bounds.max })
			+ ImVec2(cellSize, cellSize)
		);
		drawList->AddRectFilled(min, max, fill);
		drawList->AddRect(min, max, edge, 0.0f, 0, 1.0f);

		// -- spots
		for (
			csim::ZonePosition const & spot
			: csim::conversation_space_spots(footprint)
		) {
			ImVec2 const spotMin = tileMin(spot);
			drawList->AddRect(
				spotMin + ImVec2(2.0f, 2.0f),
				spotMin + ImVec2(cellSize - 2.0f, cellSize - 2.0f),
				edge,
				2.0f
			);
		}

		// -- participants to the middle
		ImVec2 const center = (min + max) * 0.5f;
		for (
			entt::entity const participant
			: csim::conversation_participants(conversation)
		) {
			std::optional<ImVec2> const cell = (
				impl_app_view_character(app, participant)
			);
			if (!cell) { continue; }
			ImVec2 const tileCenter = (
				origin + (*cell + ImVec2(0.5f, 0.5f)) * cellSize
			);
			drawList->AddLine(tileCenter, center, edge, 1.0f);
		}
	}
}

// draws how far everything being said carries, and lines to the selected
//   character from whatever it hears, by how well
static
auto impl_app_world_hearing_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- how far it carries
	ImVec2 const half { 0.5f, 0.5f };
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > skImplAppSpeechLongestTicks) { break; }
		if (age > action.duration.ticks) { continue; }
		if (!app.registry.valid(action.speaker)) { continue; }
		std::optional<ImVec2> const speaker = (
			impl_app_view_character(app, action.speaker)
		);
		if (!speaker) { continue; }
		drawList->AddCircle(
			origin + (*speaker + half) * cellSize,
			static_cast<f32>(action.range) * cellSize,
			IM_COL32(255, 255, 255, 60),
			0,
			1.0f
		);
	}

	// -- what the selected character hears
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	auto const * const hearing = (
		app.registry.try_get<csim::CharacterComponentHearing>(*app.selected)
	);
	std::optional<ImVec2> const listener = (
		impl_app_view_character(app, *app.selected)
	);
	if (!hearing || !listener) { return; }
	for (csim::CharacterHearingEntry const & entry : hearing->entries) {
		if (entry.speech >= log.size()) { continue; }
		csim::SpeechAction const & action = log[entry.speech];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > action.duration.ticks) { continue; }
		if (!app.registry.valid(action.speaker)) { continue; }
		std::optional<ImVec2> const speaker = (
			impl_app_view_character(app, action.speaker)
		);
		if (!speaker) { continue; }
		drawList->AddLine(
			origin + (*speaker + half) * cellSize,
			origin + (*listener + half) * cellSize,
			ImGui::GetColorU32(impl_app_clarity_color(entry.clarity)),
			2.0f
		);
	}
}

// draws a line from the selected character to everyone it feels anything for,
//   green for liking and red for disliking, thicker the stronger
static
auto impl_app_world_feelings_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- the selected character
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(*app.selected)
	);
	std::optional<ImVec2> const from = (
		impl_app_view_character(app, *app.selected)
	);
	if (!memory || !from) { return; }

	// -- everyone on this floor it feels anything for
	ImVec2 const half { 0.5f, 0.5f };
	for (csim::MemoryPersona const persona : memory->personas().personas()) {
		i32 const liking = memory->liking(persona);
		entt::entity const believed = (
			memory->personas().data(persona).believed
		);
		if (liking == 0 || !app.registry.valid(believed)) { continue; }
		std::optional<ImVec2> const to = impl_app_view_character(app, believed);
		if (!to) { continue; }
		f32 const weight = static_cast<f32>(std::abs(liking)) / 100.0f;
		drawList->AddLine(
			origin + (*from + half) * cellSize,
			origin + (*to + half) * cellSize,
			liking > 0
				? IM_COL32(90, 255, 120, 200)
				: IM_COL32(255, 80, 80, 200),
			1.0f + weight * 3.0f
		);
	}
}

// outlines everyone the selected character knows, brighter the more familiar,
//   with the name it knows them by
static
auto impl_app_world_known_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- the selected character's memory
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(*app.selected)
	);
	if (!memory) { return; }
	csim::MemoryPersonaTable const & table = memory->personas();
	ImFont * const font = ImGui::GetFont();
	f32 const textSize = std::max(cellSize * 0.5f, 9.0f);

	for (csim::MemoryPersona const persona : table.personas()) {
		// -- where the person believed to be them is
		csim::MemoryPersonaData const & data = table.data(persona);
		if (!app.registry.valid(data.believed)) { continue; }
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, data.believed)
		);
		if (!cell) { continue; }

		// -- outline, brighter the more familiar
		u32 const percent = (
			csim::memory_persona_familiarity_percent(data.familiarity)
		);
		u8 const alpha = static_cast<u8>(60u + percent * 195u / 100u);
		ImU32 const color = IM_COL32(120, 255, 160, alpha);
		ImVec2 const min = origin + *cell * cellSize;
		drawList->AddRect(
			min,
			min + ImVec2(cellSize, cellSize),
			color,
			0.0f,
			0,
			1.5f
		);

		// -- the name they are known by
		std::string const label = (
			data.name ? csim::character_name_text(*data.name) : "?"
		);
		drawList->AddText(
			font,
			textSize,
			min + ImVec2(0.0f, -textSize),
			color,
			label.c_str()
		);
	}
}

// returns every zone anyone can be in, inside vehicles included
static
auto impl_app_zones_occupied(csim::App const & app) -> std::vector<csim::Zone>
{
	std::vector<csim::Zone> zones = csim::scenario_zones(app.scenario);
	for (csim::TransitLine const line : csim::transit_lines()) {
		for (
			csim::TransitVehicle const vehicle
			: csim::transit_line_vehicles(line)
		) {
			zones.emplace_back(
				csim::vehicle_data(
					csim::transit_vehicle_data(vehicle).vehicle
				).inside
			);
		}
	}
	for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
		for (csim::Vehicle const van : csim::delivery_depot_vans(depot)) {
			zones.emplace_back(csim::vehicle_data(van).inside);
		}
	}
	return zones;
}

// returns the color of a line, the same every frame
static
auto impl_app_line_color(u32 const index, u8 const alpha) -> ImU32
{
	srat::array<ImVec4, 6> const colors {{
		ImVec4(0.95f, 0.45f, 0.35f, 1.0f), ImVec4(0.40f, 0.70f, 1.00f, 1.0f),
		ImVec4(0.50f, 0.85f, 0.45f, 1.0f), ImVec4(0.95f, 0.80f, 0.30f, 1.0f),
		ImVec4(0.75f, 0.55f, 1.00f, 1.0f), ImVec4(0.35f, 0.85f, 0.85f, 1.0f),
	}};
	ImVec4 const color = colors[index % colors.size()];
	return IM_COL32(
		static_cast<u8>(color.x * 255.0f),
		static_cast<u8>(color.y * 255.0f),
		static_cast<u8>(color.z * 255.0f),
		alpha
	);
}

// returns where a point in world tiles is drawn
static
auto impl_app_world_point(
	csim::App const & app,
	ImVec2 const origin,
	f32 const cellSize,
	f32v2 const world
) -> ImVec2
{
	return origin + ImVec2(
		world.x - static_cast<f32>(app.grid.worldOrigin.x),
		world.y - static_cast<f32>(app.grid.worldOrigin.y)
	) * cellSize;
}

// returns how solid a line looks, from 0 to 1, with one hanging over the
//   viewed floor seen through
static
auto impl_app_line_opacity(
	csim::App const & app,
	csim::TransitLineCreateInfo const & info
) -> f32
{
	i32 const level = csim::zone_level(info.zone);
	if (level == app.viewLevel) { return 1.0f; }
	bool const above = (
		info.kind == csim::TransitKind::Suspended
		&& level == app.viewLevel + 1
	);
	return above ? 0.3f : 0.0f;
}

// draws a suspended line's rails and, from below, its platforms
static
auto impl_app_world_rail_draw(
	csim::App const & app,
	csim::TransitLineCreateInfo const & info,
	f32 const opacity,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- rails, along the middle of the cars
	i32v2 const corner = csim::zone_world_origin(info.zone);
	f32 const half = static_cast<f32>(csim::skTransitCarSize) * 0.5f;
	ImU32 const rail = IM_COL32(170, 170, 180, opacity * 255.0f);
	usize const length = info.route.size();
	usize start = 0u;
	for (usize at = 1u; at <= length; ++at) {
		// straight stretches as a single line
		i32v2 const before = info.route[at - 1u];
		i32v2 const here = info.route[at % length];
		i32v2 const after = info.route[(at + 1u) % length];
		bool const straight = (
			at < length
			&& here.x - before.x == after.x - here.x
			&& here.y - before.y == after.y - here.y
		);
		if (straight) { continue; }
		auto const point = [&](i32v2 const tile) {
			return impl_app_world_point(
				app,
				origin,
				cellSize,
				{
					static_cast<f32>(corner.x + tile.x) + half,
					static_cast<f32>(corner.y + tile.y) + half,
				}
			);
		};
		drawList->AddLine(point(info.route[start]), point(here), rail, 2.0f);
		start = at % length;
	}

	// -- platforms
	if (opacity >= 1.0f) { return; }
	for (csim::TransitCall const & call : info.calls) {
		i32bbox2 const bounds = csim::zone_region_bounds(call.platform);
		auto const point = [&](i32v2 const tile) {
			return impl_app_world_point(
				app,
				origin,
				cellSize,
				{
					static_cast<f32>(corner.x + tile.x),
					static_cast<f32>(corner.y + tile.y),
				}
			);
		};
		drawList->AddRectFilled(
			point(bounds.min),
			point(bounds.max + i32v2 { 1, 1 }),
			IM_COL32(120, 120, 130, 60)
		);
	}
}

// draws the vehicles on the viewed floor, and those hanging over it
static
auto impl_app_world_vehicles_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	u32 index = 0u;
	for (csim::TransitLine const line : csim::transit_lines()) {
		// -- lines that can be seen
		u32 const colorIndex = index;
		index += 1u;
		csim::TransitLineCreateInfo const & info = csim::transit_line_info(line);
		f32 const opacity = impl_app_line_opacity(app, info);
		if (opacity <= 0.0f) { continue; }
		u8 const alpha = static_cast<u8>(opacity * 255.0f);
		ImU32 const edge = impl_app_line_color(colorIndex, alpha);
		if (info.kind == csim::TransitKind::Suspended) {
			impl_app_world_rail_draw(
				app,
				info,
				opacity,
				drawList,
				origin,
				cellSize
			);
		}

		// -- depot, at the start of the route
		u32 parked = 0u;
		for (
			csim::TransitVehicle const vehicle
			: csim::transit_line_vehicles(line)
		) {
			parked += csim::transit_vehicle_data(vehicle).parked ? 1u : 0u;
		}
		i32v2 const depot = csim::zone_world_origin(info.zone) + info.route[0];
		f32 const size = static_cast<f32>(csim::skTransitCarSize);
		ImVec2 const depotMin = impl_app_world_point(
			app,
			origin,
			cellSize,
			{ static_cast<f32>(depot.x), static_cast<f32>(depot.y) }
		);
		ImVec2 const depotMax = depotMin + ImVec2(size, size) * cellSize;
		std::string const depotText = std::format("depot {}", parked);
		drawList->AddRectFilled(
			depotMin,
			depotMax,
			IM_COL32(40, 40, 50, alpha)
		);
		drawList->AddRect(depotMin, depotMax, edge, 0.0f, 0, 2.0f);
		drawList->AddText(depotMin, edge, depotText.c_str());

		// -- vehicles out on the line
		for (
			csim::TransitVehicle const vehicle
			: csim::transit_line_vehicles(line)
		) {
			if (csim::transit_vehicle_data(vehicle).parked) { continue; }

			// -- each car as a box turned the way it heads
			for (u32 car = 0u; car < info.cars; ++car) {
				csim::RenderTransitCar const place = (
					csim::render_transit_car(vehicle, car, app.tickFraction)
				);
				if (place.hidden) { continue; }
				f32 const half = size * 0.5f;
				ImVec2 const middle = (
					impl_app_world_point(app, origin, cellSize, place.middle)
				);
				ImVec2 const ahead = (
					ImVec2(place.heading.x, place.heading.y) * (half * cellSize)
				);
				ImVec2 const side { -ahead.y, ahead.x };
				ImVec2 const a = middle + ahead + side;
				ImVec2 const b = middle + ahead - side;
				ImVec2 const c = middle - ahead - side;
				ImVec2 const d = middle - ahead + side;
				drawList->AddQuadFilled(a, b, c, d, IM_COL32(25, 25, 32, alpha));
				drawList->AddQuad(a, b, c, d, edge, 2.0f);

				// -- front
				if (car != 0u) { continue; }
				drawList->AddLine(a, b, IM_COL32(255, 255, 200, alpha), 3.0f);
			}
		}
	}
}

// draws delivery vans out on the road, and parcels left lying, on the viewed
//   floor
static
auto impl_app_world_deliveries_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- vans, the front lit
	csim::Zone const streets = csim::delivery_streets_zone();
	bool const viewed = (
		streets.id != 0u && csim::zone_level(streets) == app.viewLevel
	);
	if (viewed) {
		f32 const half = static_cast<f32>(csim::skVehicleCarSize) * 0.5f;
		for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
			for (csim::Vehicle const van : csim::delivery_depot_vans(depot)) {
				csim::RenderVehicleBody const body = (
					csim::render_vehicle_body(van, app.tickFraction)
				);
				if (body.hidden) { continue; }

				// -- a box turned the way it heads
				ImVec2 const middle = (
					impl_app_world_point(app, origin, cellSize, body.middle)
				);
				ImVec2 const ahead = (
					ImVec2(body.heading.x, body.heading.y) * (half * cellSize)
				);
				ImVec2 const side { -ahead.y, ahead.x };
				ImVec2 const a = middle + ahead + side;
				ImVec2 const b = middle + ahead - side;
				ImVec2 const c = middle - ahead - side;
				ImVec2 const d = middle - ahead + side;
				drawList->AddQuadFilled(a, b, c, d, IM_COL32(150, 95, 40, 255));
				drawList->AddQuad(a, b, c, d, IM_COL32(240, 200, 120, 255), 2.0f);
				drawList->AddLine(a, b, IM_COL32(255, 255, 200, 255), 3.0f);
			}
		}
	}

	// -- parcels, as small boxes
	for (csim::Parcel const parcel : csim::parcels()) {
		csim::ZonePosition const & tile = csim::parcel_data(parcel).tile;
		if (csim::zone_level(tile.zone) != app.viewLevel) { continue; }
		i32v2 const at = csim::zone_local_to_world(tile.zone, tile.position);
		ImVec2 const min = impl_app_world_point(
			app,
			origin,
			cellSize,
			{ static_cast<f32>(at.x) + 0.25f, static_cast<f32>(at.y) + 0.25f }
		);
		ImVec2 const max = min + ImVec2(0.5f, 0.5f) * cellSize;
		drawList->AddRectFilled(min, max, IM_COL32(200, 150, 80, 255));
		drawList->AddRect(min, max, IM_COL32(90, 60, 30, 255));
	}
}

// draws the routes and stops on the viewed floor
static
auto impl_app_world_transit_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	u32 index = 0u;
	for (csim::TransitLine const line : csim::transit_lines()) {
		u32 const colorIndex = index;
		index += 1u;
		csim::TransitLineCreateInfo const & info = csim::transit_line_info(line);
		if (impl_app_line_opacity(app, info) <= 0.0f) { continue; }

		// -- route, through the middle of the cars
		i32v2 const corner = csim::zone_world_origin(info.zone);
		f32 const half = static_cast<f32>(csim::skTransitCarSize) * 0.5f;
		auto const point = [&](i32v2 const at) {
			return impl_app_world_point(
				app,
				origin,
				cellSize,
				{
					static_cast<f32>(corner.x + at.x) + half,
					static_cast<f32>(corner.y + at.y) + half,
				}
			);
		};
		usize const length = info.route.size();
		usize start = 0u;
		for (usize at = 1u; at <= length; ++at) {
			// straight stretches as a single line
			i32v2 const before = info.route[at - 1u];
			i32v2 const here = info.route[at % length];
			i32v2 const after = info.route[(at + 1u) % length];
			bool const straight = (
				at < length
				&& here.x - before.x == after.x - here.x
				&& here.y - before.y == after.y - here.y
			);
			if (straight) { continue; }
			drawList->AddLine(
				point(info.route[start]),
				point(here),
				impl_app_line_color(colorIndex, 160u),
				3.0f
			);
			start = at % length;
		}

		// -- stops
		for (csim::TransitCall const & call : info.calls) {
			i32bbox2 const bounds = csim::zone_region_bounds(call.platform);
			ImVec2 const min = impl_app_world_point(
				app,
				origin,
				cellSize,
				{
					static_cast<f32>(corner.x + bounds.min.x),
					static_cast<f32>(corner.y + bounds.min.y),
				}
			);
			ImVec2 const max = impl_app_world_point(
				app,
				origin,
				cellSize,
				{
					static_cast<f32>(corner.x + bounds.max.x + 1),
					static_cast<f32>(corner.y + bounds.max.y + 1),
				}
			);
			ImU32 const color = impl_app_line_color(colorIndex, 255u);
			drawList->AddRectFilled(
				min,
				max,
				impl_app_line_color(colorIndex, 50u)
			);
			drawList->AddRect(min, max, color, 0.0f, 0, 1.5f);
			drawList->AddText(min, color, call.name.c_str());
		}
	}
}

// tints crosswalks red while traffic has them, green while people do
static
auto impl_app_world_crosswalks_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	for (csim::Crosswalk const crosswalk : csim::crosswalks()) {
		csim::CrosswalkCreateInfo const & info = csim::crosswalk_info(crosswalk);
		if (!impl_app_view_shows(app, info.zone)) { continue; }
		i32v2 const cell = impl_app_view_cell(
			app,
			{ .zone = info.zone, .position = info.bounds.min }
		);
		i32v2 const extent = info.bounds.max - info.bounds.min;
		ImVec2 const min = origin + ImVec2(
			static_cast<f32>(cell.x),
			static_cast<f32>(cell.y)
		) * cellSize;
		ImVec2 const size = ImVec2(
			static_cast<f32>(extent.x + 1),
			static_cast<f32>(extent.y + 1)
		) * cellSize;
		bool const locked = csim::crosswalk_locked(crosswalk);
		drawList->AddRectFilled(
			min,
			min + size,
			locked ? IM_COL32(255, 60, 60, 110) : IM_COL32(60, 255, 100, 40)
		);
	}
}

// draws the rides ahead of the selected character, stop by stop
static
auto impl_app_world_trip_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- its trip
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	auto const * const transit = (
		app.registry.try_get<csim::CharacterComponentTransit>(*app.selected)
	);
	if (!transit || transit->rides.empty()) { return; }
	auto const middle = [&](csim::ZoneRegion const region) {
		i32v2 const corner = (
			csim::zone_world_origin(csim::zone_region_zone(region))
		);
		i32bbox2 const bounds = csim::zone_region_bounds(region);
		return impl_app_world_point(
			app,
			origin,
			cellSize,
			{
				static_cast<f32>(corner.x)
					+ static_cast<f32>(bounds.min.x + bounds.max.x + 1) * 0.5f,
				static_cast<f32>(corner.y)
					+ static_cast<f32>(bounds.min.y + bounds.max.y + 1) * 0.5f,
			}
		);
	};

	// -- from where it is, over every stop, to where it is going
	csim::RenderCharacterPlace const place = (
		csim::render_character_place(
			app.registry,
			*app.selected,
			app.tickFraction
		)
	);
	bool const riding = csim::transit_vehicle_of_zone(place.zone).has_value();
	ImU32 const walk = IM_COL32(120, 255, 255, 150);
	ImU32 const ride = IM_COL32(120, 255, 255, 255);
	ImVec2 from = impl_app_world_point(
		app,
		origin,
		cellSize,
		{ place.world.x + 0.5f, place.world.y + 0.5f }
	);
	bool first = true;
	for (csim::TransitRide const & leg : transit->rides) {
		csim::TransitLineCreateInfo const & info = (
			csim::transit_line_info(leg.line)
		);
		ImVec2 const board = middle(info.calls[leg.boardCall].platform);
		ImVec2 const alight = middle(info.calls[leg.alightCall].platform);
		if (!first || !riding) {
			drawList->AddLine(from, board, walk, 1.0f);
			drawList->AddCircle(board, cellSize * 0.8f, ride, 0, 2.0f);
			from = board;
		}
		drawList->AddLine(from, alight, ride, 3.0f);
		drawList->AddCircleFilled(alight, cellSize * 0.5f, ride);
		from = alight;
		first = false;
	}
	if (!csim::zone_region_valid(transit->goal)) { return; }
	drawList->AddLine(from, middle(transit->goal), walk, 1.0f);
}

// tints the tiles people spend the most time on, from blue to red
static
auto impl_app_world_heat_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	for (csim::Zone const zone : csim::scenario_zones(app.scenario)) {
		// -- what was counted on this floor
		if (!impl_app_view_shows(app, zone)) { continue; }
		auto const found = app.heat.find(zone.id);
		if (found == app.heat.end()) { continue; }
		std::vector<u32> const & counts = found->second;
		u32 const most = std::ranges::max(counts);
		if (most == 0u) { continue; }
		f32 const scale = std::log1p(static_cast<f32>(most));

		// -- tint, on a log scale so that paths show up beside beds
		u32v2 const dim = csim::zone_dim(zone);
		for (u32 index = 0u; index < counts.size(); ++index) {
			if (counts[index] == 0u) { continue; }
			f32 const heat = std::log1p(static_cast<f32>(counts[index])) / scale;
			i32v2 const cell = (
				impl_app_view_cell(
					app,
					csim::ZonePosition {
						.zone = zone,
						.position = {
							static_cast<i32>(index % dim.x),
							static_cast<i32>(index / dim.x),
						},
					}
				)
			);
			ImVec2 const min = origin + ImVec2(
				static_cast<f32>(cell.x),
				static_cast<f32>(cell.y)
			) * cellSize;
			drawList->AddRectFilled(
				min,
				min + ImVec2(cellSize, cellSize),
				IM_COL32(
					static_cast<u8>(heat * 255.0f),
					40,
					static_cast<u8>((1.0f - heat) * 255.0f),
					static_cast<u8>(30.0f + heat * 130.0f)
				)
			);
		}
	}
}

// draws what each busy character is doing as small text below its tile
static
auto impl_app_world_activity_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	ImFont * const font = ImGui::GetFont();
	f32 const textSize = cellSize * 0.6f;
	auto const view = (
		app.registry.view<csim::CharacterComponentActivity const>()
	);
	for (auto const [character, activity] : view.each()) {
		std::string const text = csim::render_character_actions_text(
			app.registry, character
		);
		if (text.empty()) { continue; }
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, character)
		);
		if (!cell) { continue; }

		// -- each line centred under the character's tile, the main one first
		ImVec2 anchor = (
			origin + ImVec2(cell->x + 0.5f, cell->y + 1.0f) * cellSize
		);
		std::string_view rest = text;
		while (!rest.empty()) {
			usize const end = std::min(rest.find('\n'), rest.size());
			std::string_view const line = rest.substr(0u, end);
			rest = rest.substr(std::min(end + 1u, rest.size()));
			ImVec2 const size = (
				font->CalcTextSizeA(
					textSize,
					FLT_MAX,
					0.0f,
					line.data(),
					line.data() + line.size()
				)
			);
			drawList->AddText(
				font,
				textSize,
				anchor - ImVec2(size.x * 0.5f, 0.0f),
				IM_COL32(255, 210, 120, 255),
				line.data(),
				line.data() + line.size()
			);
			anchor.y += size.y;
		}
	}
}

// how quickly arrows turn, higher is quicker
static constexpr f32 skImplAppArrowTurnRate = 12.0f;

// draws a small arrow on the edge of each character's tile, turning towards
//   the way it faces
static
auto impl_app_world_facing_draw(
	csim::App & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	// -- share of the way arrows turn this frame, at any frame rate
	f32 const turn = (
		1.0f - std::exp(-skImplAppArrowTurnRate * ImGui::GetIO().DeltaTime)
	);
	auto const view = (
		app.registry.view<csim::CharacterComponentFacing const>()
	);
	for (entt::entity const character : view) {
		// -- turn towards the way it faces
		f32v2 const facing = (
			csim::render_character_facing(
				app.registry,
				character,
				app.tickFraction
			)
		);
		if (facing.x == 0.0f && facing.y == 0.0f) { continue; }
		f32 const target = std::atan2(facing.y, facing.x);
		auto const [arrow, isNew] = (
			app.arrowAngles.try_emplace(character, target)
		);
		arrow->second = csim::render_angle_turn(arrow->second, target, turn);

		// -- check if in view
		std::optional<ImVec2> const cell = (
			impl_app_view_character(app, character)
		);
		if (!cell) { continue; }

		// -- unit direction and its perpendicular
		f32 const angle = arrow->second;
		ImVec2 const forward { std::cos(angle), std::sin(angle) };
		ImVec2 const side { -forward.y, forward.x };

		// -- triangle from just inside the tile edge to just past it
		ImVec2 const center = (
			origin + (*cell + ImVec2(0.5f, 0.5f)) * cellSize
		);
		ImVec2 const tip = center + forward * (cellSize * 0.6f);
		ImVec2 const base = center + forward * (cellSize * 0.4f);
		drawList->AddTriangleFilled(
			tip,
			base + side * (cellSize * 0.15f),
			base - side * (cellSize * 0.15f),
			IM_COL32(240, 240, 240, 230)
		);
	}
}

// returns what a level is called
static
auto impl_app_level_label(i32 const level) -> std::string
{
	if (level == 0) { return "ground"; }
	if (level < 0) { return std::format("basement {}", -level); }
	return std::format("floor {}", level);
}

// shows another floor, which lets go of a lock
static
auto impl_app_view_level_set(csim::App & app, i32 const level) -> void
{
	if (level == app.viewLevel) { return; }
	app.viewLevel = level;
	app.cameraLock.reset();
}

// picks the floor to view, from a drop down or with W and S
static
auto impl_app_world_floor_controls(
	csim::App & app,
	std::vector<csim::Zone> const & zones
) -> void
{
	// -- floors there are
	auto const [bottom, top] = (
		std::ranges::minmax(zones, {}, csim::zone_level)
	);
	i32 const lowest = csim::zone_level(bottom);
	i32 const highest = csim::zone_level(top);

	// -- drop down, highest first
	ImGui::SetNextItemWidth(220.0f);
	std::string const viewing = impl_app_level_label(app.viewLevel);
	if (ImGui::BeginCombo("##floor", viewing.c_str())) {
		for (i32 level = highest; level >= lowest; --level) {
			std::string const label = impl_app_level_label(level);
			if (ImGui::Selectable(label.c_str(), level == app.viewLevel)) {
				impl_app_view_level_set(app, level);
			}
		}
		ImGui::EndCombo();
	}

	// -- keys
	if (ImGui::GetIO().WantTextInput) { return; }
	i32 const up = ImGui::IsKeyPressed(ImGuiKey_W, false) ? 1 : 0;
	i32 const down = ImGui::IsKeyPressed(ImGuiKey_S, false) ? 1 : 0;
	impl_app_view_level_set(
		app,
		std::clamp(app.viewLevel + up - down, lowest, highest)
	);
}

// zoom limits of the world view
static constexpr f32 skImplAppZoomMin = 0.05f;
static constexpr f32 skImplAppZoomMax = 4.0f;

static
auto impl_app_character_label(
	csim::App const & app,
	entt::entity const character
) -> std::string;

static
auto impl_app_whereabouts(
	csim::App const & app,
	entt::entity const character
) -> std::string_view;

static
auto impl_app_shift_text(csim::WorkShift const & shift) -> std::string;

static
auto impl_app_action_summary(
	csim::App const & app,
	entt::entity const character
) -> std::string;

// returns the size of a cell in the world view, in pixels
static
auto impl_app_view_cell_size(csim::App const & app) -> f32
{
	return ImGui::GetFontSize() * app.zoom;
}

// moves the camera shared by the world and play views to a requested place or
//   character, and keeps it on the locked one
static
auto impl_app_camera_resolve(csim::App & app) -> void
{
	// -- a place, which lets go of a lock
	if (app.cameraGoToPlace) {
		csim::ZonePosition const place = *app.cameraGoToPlace;
		app.cameraGoToPlace.reset();
		app.cameraLock.reset();
		app.viewLevel = csim::zone_level(place.zone);
		i32v2 const cell = impl_app_view_cell(app, place);
		app.cameraCenter = ImVec2(
			static_cast<f32>(cell.x) + 0.5f,
			static_cast<f32>(cell.y) + 0.5f
		);
		return;
	}

	// -- a character
	std::optional<entt::entity> const target = (
		app.cameraGoTo ? app.cameraGoTo : app.cameraLock
	);
	app.cameraGoTo.reset();
	if (!target || !app.registry.valid(*target)) { return; }
	csim::RenderCharacterPlace const place = (
		csim::render_character_place(
			app.registry,
			*target,
			app.tickFraction
		)
	);
	app.viewLevel = csim::zone_level(place.zone);
	std::optional<ImVec2> const cell = impl_app_view_character(app, *target);
	if (cell) { app.cameraCenter = *cell + ImVec2(0.5f, 0.5f); }
}

// pans and zooms within the current world view window
// returns the new middle of the view, in cells
static
auto impl_app_world_camera(
	csim::App & app,
	ImVec2 const viewMiddle
) -> ImVec2
{
	// -- start mid map
	ImGuiIO const & io = ImGui::GetIO();
	bool const hovered = ImGui::IsWindowHovered();
	ImVec2 const mapSize {
		static_cast<f32>(app.grid.dim.x),
		static_cast<f32>(app.grid.dim.y),
	};
	ImVec2 center = app.cameraCenter.value_or(mapSize * 0.5f);

	// -- pan with the right mouse button, which lets go of a lock
	if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
		center -= io.MouseDelta / impl_app_view_cell_size(app);
		app.cameraLock.reset();
	}

	// -- zoom towards the cursor with the mouse wheel
	if (hovered && io.MouseWheel != 0.0f) {
		f32 const zoom = (
			std::clamp(
				app.zoom * std::pow(1.1f, io.MouseWheel),
				skImplAppZoomMin,
				skImplAppZoomMax
			)
		);
		ImVec2 const cursor = io.MousePos - viewMiddle;
		center += cursor / impl_app_view_cell_size(app);
		app.zoom = zoom;
		center -= cursor / impl_app_view_cell_size(app);
	}

	// -- keep some of the map in view
	center.x = std::clamp(center.x, 0.0f, mapSize.x);
	center.y = std::clamp(center.y, 0.0f, mapSize.y);

	return center;
}

// pixels a cell must be for its glyph to be drawn, more so for bare floor
static constexpr f32 skImplAppGlyphSizeMin = 6.0f;
static constexpr f32 skImplAppFloorSizeMin = 10.0f;

// draws a cell's glyph
static
auto impl_app_world_text_draw(
	ImDrawList * const drawList,
	ImVec2 const min,
	f32 const cellSize,
	csim::RenderCell const & cell
) -> void
{
	// glyphs are ascii for now
	ImVec2 const extent { cellSize, cellSize };
	SRAT_ASSERT(cell.glyph < 0x80u);
	ImFont * const font = ImGui::GetFont();
	char const text[2] { static_cast<char>(cell.glyph), '\0' };
	ImVec2 const textSize = (
		font->CalcTextSizeA(cellSize, FLT_MAX, 0.0f, text)
	);
	drawList->AddText(
		font,
		cellSize,
		min + (extent - textSize) * 0.5f,
		impl_app_color(cell.foreground),
		text
	);
}

// draws a cell's glyph over its background
static
auto impl_app_world_glyph_draw(
	ImDrawList * const drawList,
	ImVec2 const min,
	f32 const cellSize,
	csim::RenderCell const & cell
) -> void
{
	drawList->AddRectFilled(
		min,
		min + ImVec2(cellSize, cellSize),
		impl_app_color(cell.background)
	);
	impl_app_world_text_draw(drawList, min, cellSize, cell);
}

static
auto impl_app_character_perspective(
	csim::App const & app,
	entt::entity const viewer,
	entt::entity const character
) -> void;

// shows who a character is, in brief, or when the camera is locked to someone
//   else, what that one thinks of them
static
auto impl_app_character_tooltip(
	csim::App const & app,
	entt::entity const character
) -> void
{
	entt::registry const & registry = app.registry;
	ImGui::BeginTooltip();

	// -- through the eyes of whoever the camera is locked to
	if (
		app.cameraLock
		&& *app.cameraLock != character
		&& registry.valid(*app.cameraLock)
	) {
		impl_app_character_perspective(app, *app.cameraLock, character);
		ImGui::EndTooltip();
		return;
	}

	// -- name, and what it is up to
	std::string const name = impl_app_character_label(app, character);
	ImGui::TextUnformatted(name.c_str());
	std::string const whereabouts { impl_app_whereabouts(app, character) };
	ImGui::TextDisabled("%s", whereabouts.c_str());
	std::string const action = impl_app_action_summary(app, character);
	ImGui::Text("doing: %s", action.c_str());

	// -- job and home
	auto const * const job = (
		registry.try_get<csim::CharacterComponentJob>(character)
	);
	if (job && csim::workplace_valid(job->workplace)) {
		std::string const workplace {
			csim::workplace_name(job->workplace)
		};
		std::string const shift = impl_app_shift_text(job->shift);
		ImGui::Text("works at %s, %s", workplace.c_str(), shift.c_str());
	}
	auto const * const home = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	if (home && csim::household_valid(home->household)) {
		std::string const household {
			csim::household_name(home->household)
		};
		usize const count = csim::household_members(home->household).size();
		ImGui::Text("lives at %s, %zu people", household.c_str(), count);
	}

	// -- faith, and anything odd
	auto const * const faith = (
		registry.try_get<csim::CharacterComponentFaith>(character)
	);
	if (faith && faith->faith != csim::Faith::None) {
		std::string const text { csim::faith_name(faith->faith) };
		ImGui::Text("faith: %s", text.c_str());
	}
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(character)
	);
	if (burglar && burglar->stage != csim::BurglarStage::None) {
		ImGui::TextUnformatted("burglar");
	}
	if (registry.all_of<csim::CharacterComponentStalker>(character)) {
		ImGui::TextUnformatted("stalker");
	}
	ImGui::EndTooltip();
}

// draws every computer, and with the networks layer, its cameras, what they
//   look at, and what they are plugged into
static
auto impl_app_world_computers_draw(
	csim::App const & app,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize
) -> void
{
	ImVec2 const extent { cellSize, cellSize };
	auto const middle = [&](csim::ZonePosition const & tile) {
		i32v2 const cell = impl_app_view_cell(app, tile);
		return (
			origin
			+ ImVec2(static_cast<f32>(cell.x), static_cast<f32>(cell.y))
				* cellSize
			+ extent * 0.5f
		);
	};
	for (csim::Computer const computer : csim::computers()) {
		csim::ComputerData const & data = csim::computer_data(computer);
		bool const shown = impl_app_view_shows(app, data.position.zone);
		ImVec2 const at = middle(data.position);

		// -- the network: cameras, where they look, and the wires to them
		for (csim::Camera const camera : csim::computer_cameras(computer)) {
			if (!app.layers.networks) { break; }
			csim::CameraData const & seen = csim::camera_data(camera);
			if (seen.computer != computer) { continue; }
			if (!impl_app_view_shows(app, seen.position.zone)) { continue; }
			ImVec2 const mount = middle(seen.position);
			f32 const facing = std::atan2(seen.facing.y, seen.facing.x);
			f32 const half = seen.fieldOfView * 0.5f;
			f32 const reach = static_cast<f32>(seen.range) * cellSize;
			std::array<ImVec2, 18u> cone {};
			cone[0] = mount;
			for (usize index = 1u; index < cone.size(); ++index) {
				f32 const t = (
					static_cast<f32>(index - 1u)
					/ static_cast<f32>(cone.size() - 2u)
				);
				f32 const angle = facing - half + t * half * 2.0f;
				cone[index] = mount + ImVec2(
					std::cos(angle) * reach,
					std::sin(angle) * reach
				);
			}
			u8 const alpha = static_cast<u8>(20.0f + 40.0f * seen.quality);
			drawList->AddConvexPolyFilled(
				cone.data(),
				static_cast<int>(cone.size()),
				IM_COL32(255, 90, 90, alpha)
			);
			if (shown) {
				drawList->AddLine(at, mount, IM_COL32(90, 220, 255, 200), 1.5f);
			}
			impl_app_world_glyph_draw(
				drawList,
				mount - extent * 0.5f,
				cellSize,
				csim::RenderCell {
					.glyph = U'o',
					.foreground = { 255, 110, 110, 255 },
					.background = { 40, 20, 20, 255 },
				}
			);
		}

		// -- the computer itself
		if (!shown) { continue; }
		impl_app_world_glyph_draw(
			drawList,
			at - extent * 0.5f,
			cellSize,
			csim::RenderCell {
				.glyph = U'C',
				.foreground = { 90, 220, 255, 255 },
				.background = { 20, 35, 45, 255 },
			}
		);
	}
}

static
auto impl_app_cctv_open(csim::App & app, csim::Camera const camera) -> void;

static
auto impl_app_cctv_features(u32 const now, u32 const ever) -> void;

// returns the last tick run, which is what a camera shows live
static
auto impl_app_cctv_now(csim::App const & app) -> u64
{
	return app.timestamp.tick > 0u ? app.timestamp.tick - 1u : 0u;
}

// returns the camera whose footage the world view shows, if it is locked to one
static
auto impl_app_cctv_locked(csim::App const & app) -> std::optional<csim::Camera>
{
	auto const & cctv = app.computers;
	if (!cctv.camera || !cctv.lockView || !csim::camera_valid(*cctv.camera)) {
		return std::nullopt;
	}
	return cctv.camera;
}

// returns the color a figure is drawn in, brighter the more was made out
static
auto impl_app_cctv_figure_color(u32 const features) -> ColorRgba8
{
	if (features & csim::skFootageCloseMask) { return { 255, 255, 255, 255 }; }
	if (features & csim::skFootageFrontMask) { return { 200, 200, 200, 255 }; }
	if (features & csim::skFootageFarMask) { return { 140, 140, 140, 255 }; }
	return { 80, 80, 80, 255 };
}

// returns a line a camera picked up as text, and the color it is shown in
static
auto impl_app_cctv_line_text(
	csim::FootageLine const & line
) -> std::pair<std::string, ImU32>
{
	switch (line.heard) {
		case csim::FootageHeard::Clear:
			return {
				impl_app_speech_plain_text(line.content),
				IM_COL32(235, 235, 235, 255),
			};
		case csim::FootageHeard::Garbled:
			return {
				impl_app_speech_plain_text(line.content),
				IM_COL32(240, 170, 80, 255),
			};
		case csim::FootageHeard::Talking:
			break;
	}
	return { "garble garble", IM_COL32(140, 140, 140, 255) };
}

// how far the first person view through a camera tilts down, in radians,
//   and how tall its view is, in degrees
static constexpr f32 skImplAppCctvTilt = 0.45f;
static constexpr f32 skImplAppCctvFov = 60.0f;

// marks the ids of figures drawn from footage, so they are never taken for
//   anyone's entity
static constexpr u32 skImplAppCctvActorBit = 0x80000000u;

// how long a line shows over whoever said it, in ticks
static constexpr u64 skImplAppCctvLineTicks = 3u;

// draws what the camera saw at the scrubbed moment: dark where it doesn't see,
//   and the figures it recorded where they stood
static
auto impl_app_world_cctv_draw(
	csim::App const & app,
	csim::Camera const camera,
	srat::slice<csim::FootageFrameFigure const> const figures,
	ImDrawList * const drawList,
	ImVec2 const origin,
	f32 const cellSize,
	i32v2 const cellsFrom,
	i32v2 const cellsTo
) -> void
{
	csim::CameraData const & data = csim::camera_data(camera);
	csim::Zone const zone = data.position.zone;

	// -- dark outside what it sees, a row of cells at a time
	ImU32 const dark = IM_COL32(0, 0, 0, 190);
	auto const sees = [&](i32v2 const cell) {
		i32v2 const tile = csim::zone_world_to_local(
			zone,
			cell + app.grid.worldOrigin
		);
		if (!csim::zone_contains(zone, tile)) { return false; }
		csim::ZonePosition const at { zone, tile };
		if (!csim::camera_covers(camera, at)) { return false; }
		return (
			tile == data.position.position
			|| csim::zone_line_of_sight(zone, data.position.position, tile)
		);
	};
	for (i32 y = cellsFrom.y; y < cellsTo.y; ++y) {
		for (i32 x = cellsFrom.x; x < cellsTo.x;) {
			if (sees({ x, y })) {
				x += 1;
				continue;
			}
			i32 end = x + 1;
			while (end < cellsTo.x && !sees({ end, y })) { end += 1; }
			drawList->AddRectFilled(
				origin + ImVec2(static_cast<f32>(x), static_cast<f32>(y))
					* cellSize,
				origin + ImVec2(static_cast<f32>(end), static_cast<f32>(y + 1))
					* cellSize,
				dark
			);
			x = end;
		}
	}

	// -- the camera
	i32v2 const mount = impl_app_view_cell(app, data.position);
	ImVec2 const mountMin = origin + ImVec2(
		static_cast<f32>(mount.x),
		static_cast<f32>(mount.y)
	) * cellSize;
	impl_app_world_glyph_draw(
		drawList,
		mountMin,
		cellSize,
		csim::RenderCell {
			.glyph = U'o',
			.foreground = { 255, 110, 110, 255 },
			.background = { 40, 20, 20, 255 },
		}
	);

	// -- the figures, the highlighted one outlined, numbered when big enough
	ImVec2 const extent { cellSize, cellSize };
	for (csim::FootageFrameFigure const & figure : figures) {
		i32v2 const cell = impl_app_view_cell(
			app,
			{ zone, figure.sample.position }
		);
		ImVec2 const min = origin + ImVec2(
			static_cast<f32>(cell.x),
			static_cast<f32>(cell.y)
		) * cellSize;
		impl_app_world_glyph_draw(
			drawList,
			min,
			cellSize,
			csim::RenderCell {
				.glyph = U'@',
				.foreground = (
					impl_app_cctv_figure_color(figure.sample.features)
				),
				.background = { 25, 25, 25, 255 },
			}
		);
		if (app.computers.highlight == figure.track) {
			drawList->AddRect(
				min - ImVec2(1.0f, 1.0f),
				min + extent + ImVec2(1.0f, 1.0f),
				IM_COL32(250, 220, 90, 255),
				0.0f,
				0,
				2.0f
			);
		}
		if (cellSize >= skImplAppFloorSizeMin) {
			std::string const label = std::format("#{}", figure.track);
			drawList->AddText(
				ImGui::GetFont(),
				cellSize * 0.6f,
				min + ImVec2(cellSize * 0.6f, -cellSize * 0.45f),
				IM_COL32(250, 220, 90, 230),
				label.c_str()
			);
		}
	}

	// -- what was just said, over where it was said from
	u64 const at = app.computers.at;
	f32 const font = std::max(ImGui::GetFontSize() * 0.85f, cellSize * 0.7f);
	for (csim::FootageLine const & line : csim::footage_lines(camera)) {
		if (line.at.tick > at || line.at.tick + skImplAppCctvLineTicks <= at) {
			continue;
		}
		auto [text, color] = impl_app_cctv_line_text(line);
		if (text.size() > 40u) { text = text.substr(0u, 38u) + ".."; }
		i32v2 const cell = impl_app_view_cell(app, { zone, line.from });
		ImVec2 const above = origin + ImVec2(
			static_cast<f32>(cell.x),
			static_cast<f32>(cell.y)
		) * cellSize + ImVec2(0.0f, -font - cellSize * 0.4f);
		ImVec2 const size = ImGui::GetFont()->CalcTextSizeA(
			font, FLT_MAX, 0.0f, text.c_str()
		);
		drawList->AddRectFilled(
			above - ImVec2(2.0f, 1.0f),
			above + size + ImVec2(2.0f, 1.0f),
			IM_COL32(0, 0, 0, 200),
			2.0f
		);
		drawList->AddText(ImGui::GetFont(), font, above, color, text.c_str());
	}
}

// returns the figure drawn in the cell, if any
static
auto impl_app_cctv_figure_at(
	csim::App const & app,
	csim::Camera const camera,
	srat::slice<csim::FootageFrameFigure const> const figures,
	i32v2 const cell
) -> std::optional<csim::FootageFrameFigure>
{
	csim::Zone const zone = csim::camera_data(camera).position.zone;
	for (csim::FootageFrameFigure const & figure : figures) {
		if (impl_app_view_cell(app, { zone, figure.sample.position }) == cell) {
			return figure;
		}
	}
	return std::nullopt;
}

static
auto impl_app_panel_world(csim::App & app) -> void
{
	impl_app_camera_resolve(app);

	// -- looking through a camera, from where it hangs, at what it recorded
	std::optional<csim::Camera> const cctv = impl_app_cctv_locked(app);
	std::vector<csim::FootageFrameFigure> figures {};
	if (cctv) {
		csim::ZonePosition const & mount = csim::camera_data(*cctv).position;
		app.viewLevel = csim::zone_level(mount.zone);
		i32v2 const cell = impl_app_view_cell(app, mount);
		app.cameraCenter = ImVec2(
			static_cast<f32>(cell.x) + 0.5f,
			static_cast<f32>(cell.y) + 0.5f
		);
		figures = csim::footage_frame(*cctv, { app.computers.at });
	}
	if (!ImGui::Begin("View [Ascii]")) {
		ImGui::End();
		return;
	}
	// -- floor and zoom
	std::vector<csim::Zone> const zones = csim::scenario_zones(app.scenario);
	ImGui::TextUnformatted("floor (W up, S down)");
	ImGui::SameLine(240.0f);
	ImGui::TextUnformatted("zoom");
	impl_app_world_floor_controls(app, zones);
	ImGui::SameLine(240.0f);
	ImGui::SetNextItemWidth(160.0f);
	ImGui::SliderFloat(
		"##zoom",
		&app.zoom,
		skImplAppZoomMin,
		skImplAppZoomMax,
		"%.2f"
	);

	// -- compose
	// tiles never change, so only when the floor does
	if (app.gridLevel != app.viewLevel) {
		csim::render_cell_grid_compose(
			app.grid,
			csim::RenderCellGridComposeInfo {
				.zones = { zones.data(), zones.size() },
				.level = app.viewLevel,
			}
		);
		app.gridLevel = app.viewLevel;
	}
	std::vector<csim::Zone> const occupied = impl_app_zones_occupied(app);
	app.characters = csim::render_characters_compose(
		csim::RenderCharactersComposeInfo {
			.grid = app.grid,
			.zones = { occupied.data(), occupied.size() },
			.level = app.viewLevel,
			.registry = app.registry,
			.tickFraction = app.tickFraction,
		}
	);
	csim::RenderCellGrid const & grid = app.grid;

	// -- cells
	ImGui::BeginChild(
		"world-view",
		ImVec2(0.0f, 0.0f),
		ImGuiChildFlags_None,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
	);
	ImDrawList * const drawList = ImGui::GetWindowDrawList();

	// -- camera
	ImVec2 const viewMin = ImGui::GetCursorScreenPos();
	ImVec2 const viewSize = ImGui::GetContentRegionAvail();
	ImVec2 const viewMiddle = viewMin + viewSize * 0.5f;
	ImVec2 const cameraCenter = impl_app_world_camera(app, viewMiddle);
	app.cameraCenter = cameraCenter;

	// -- where the first cell is, on a whole pixel so glyphs stay sharp
	f32 const cellSize = impl_app_view_cell_size(app);
	ImVec2 const cellExtent { cellSize, cellSize };
	ImVec2 const exact = viewMiddle - cameraCenter * cellSize;
	ImVec2 const origin { std::floor(exact.x), std::floor(exact.y) };

	// -- visible cells
	ImVec2 const visibleMin = (drawList->GetClipRectMin() - origin) / cellSize;
	ImVec2 const visibleMax = (drawList->GetClipRectMax() - origin) / cellSize;
	u32 const beginX = static_cast<u32>(std::max(visibleMin.x, 0.0f));
	u32 const beginY = static_cast<u32>(std::max(visibleMin.y, 0.0f));
	u32 const endX = (
		std::min(
			static_cast<u32>(std::max(visibleMax.x + 1.0f, 0.0f)),
			grid.dim.x
		)
	);
	u32 const endY = (
		std::min(
			static_cast<u32>(std::max(visibleMax.y + 1.0f, 0.0f)),
			grid.dim.y
		)
	);
	for (u32 y = beginY; y < endY; ++y) {
		// -- backgrounds, with neighbours of the same color as one
		csim::RenderCell const * const row = grid.cells.data() + y * grid.dim.x;
		for (u32 x = beginX; x < endX;) {
			ImU32 const color = impl_app_color(row[x].background);
			u32 end = x + 1u;
			while (
				end < endX && impl_app_color(row[end].background) == color
			) {
				end += 1u;
			}
			if (row[x].background.a != 0u) {
				ImVec2 const from { static_cast<f32>(x), static_cast<f32>(y) };
				ImVec2 const to { static_cast<f32>(end), static_cast<f32>(y + 1u) };
				drawList->AddRectFilled(
					origin + from * cellSize,
					origin + to * cellSize,
					color
				);
			}
			x = end;
		}

		// -- glyphs, as long as they can be made out
		if (cellSize < skImplAppGlyphSizeMin) { continue; }
		for (u32 x = beginX; x < endX; ++x) {
			csim::RenderCell const & cell = row[x];
			bool const plain = (
				cell.glyph == U'.' && cellSize < skImplAppFloorSizeMin
			);
			if (cell.background.a == 0u || plain) { continue; }
			ImVec2 const at { static_cast<f32>(x), static_cast<f32>(y) };
			impl_app_world_text_draw(
				drawList,
				origin + at * cellSize,
				cellSize,
				cell
			);
		}
	}

	// -- computers, and with the networks layer their cameras
	impl_app_world_computers_draw(app, drawList, origin, cellSize);

	// -- what the camera saw, instead of the world as it is
	if (cctv) {
		impl_app_world_cctv_draw(
			app,
			*cctv,
			{ figures.data(), figures.size() },
			drawList,
			origin,
			cellSize,
			{ static_cast<i32>(beginX), static_cast<i32>(beginY) },
			{ static_cast<i32>(endX), static_cast<i32>(endY) }
		);
	}

	// -- vehicles and parcels, with everyone aboard on top
	if (!cctv) {
		impl_app_world_vehicles_draw(app, drawList, origin, cellSize);
		impl_app_world_deliveries_draw(app, drawList, origin, cellSize);
	}

	// -- characters
	for (csim::RenderCharacter const & character : app.characters) {
		if (cctv) { break; }
		ImVec2 const cellIndex { character.cell.x, character.cell.y };
		impl_app_world_glyph_draw(
			drawList,
			origin + cellIndex * cellSize,
			cellSize,
			csim::RenderCell {
				.glyph = character.glyph,
				.foreground = character.foreground,
				.background = character.background,
			}
		);
	}

	// -- selected character and its remaining path
	if (app.selected && app.registry.valid(*app.selected)) {
		std::optional<ImVec2> const selectedCell = (
			impl_app_view_character(app, *app.selected)
		);
		auto const & path = (
			app.registry.get<csim::CharacterComponentPath>(*app.selected)
		);
		ImU32 const highlight = IM_COL32(250, 220, 90, 255);
		auto const tileMin = [&](csim::ZonePosition const & tile) {
			i32v2 const cell = impl_app_view_cell(app, tile);
			return origin + ImVec2(
				static_cast<f32>(cell.x),
				static_cast<f32>(cell.y)
			) * cellSize;
		};
		if (selectedCell) {
			ImVec2 const min = origin + *selectedCell * cellSize;
			drawList->AddRect(min, min + cellExtent, highlight, 0.0f, 0, 2.0f);
		}

		// -- remaining path
		for (usize step = path.cursor; step < path.steps.size(); ++step) {
			if (!app.layers.selectedPath) { break; }
			csim::ZonePosition const & next = path.steps[step];
			if (!impl_app_view_shows(app, next.zone)) { continue; }
			ImVec2 const center = tileMin(next) + cellExtent * 0.5f;
			drawList->AddCircleFilled(center, cellSize * 0.12f, highlight);
		}

		// -- where the agenda takes it next, numbered in order
		auto const * const agenda = (
			app.registry.try_get<csim::CharacterComponentAgenda>(*app.selected)
		);
		if (agenda && app.layers.selectedAgenda) {
			ImU32 const destination = IM_COL32(250, 220, 90, 160);
			u32 number = 1u;
			for (csim::CharacterAgendaEntry const & entry : agenda->entries()) {
				csim::Zone const zone = csim::zone_region_zone(entry.region);
				if (!impl_app_view_shows(app, zone)) {
					number += 1u;
					continue;
				}
				i32bbox2 const bounds = csim::zone_region_bounds(entry.region);
				ImVec2 const min = tileMin({ zone, bounds.min });
				ImVec2 const max = tileMin({ zone, bounds.max }) + cellExtent;
				drawList->AddRect(min, max, destination, 0.0f, 0, 2.0f);
				char const label[4] {
					static_cast<char>('0' + std::min(number, 9u)),
					'\0',
				};
				drawList->AddText(min + ImVec2(2.0f, 2.0f), destination, label);
				number += 1u;
			}
		}

		// -- characters the selected one can see
		auto const * const perception = (
			app.registry.try_get<csim::CharacterComponentPerception>(
				*app.selected
			)
		);
		if (perception && app.layers.selectedSight) {
			ImU32 const seen = IM_COL32(90, 200, 250, 255);
			for (entt::entity const other : perception->visibleCharacters()) {
				std::optional<ImVec2> const otherCell = (
					impl_app_view_character(app, other)
				);
				if (!otherCell) { continue; }
				ImVec2 const min = origin + *otherCell * cellSize;
				drawList->AddRect(min, min + cellExtent, seen, 0.0f, 0, 1.0f);
			}
		}
	}

	// -- layers, with recent speech on top
	if (app.layers.transit) {
		impl_app_world_transit_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.crosswalks) {
		impl_app_world_crosswalks_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedHearing) {
		impl_app_world_hearing_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedFeelings) {
		impl_app_world_feelings_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedTrip) {
		impl_app_world_trip_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.heat) {
		impl_app_world_heat_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.regions) {
		impl_app_world_regions_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.conversations) {
		impl_app_world_conversation_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.facing) {
		impl_app_world_facing_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedKnown) {
		impl_app_world_known_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedEvent) {
		impl_app_world_event_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.activities) {
		impl_app_world_activity_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.speech) {
		impl_app_world_bubbles_draw(app, drawList, origin, cellSize);
		impl_app_world_speech_draw(app, drawList, origin, cellSize);
	}

	if (app.layers.stalking) {
		impl_app_world_stalking_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.watching) {
		impl_app_world_watching_draw(app, drawList, origin, cellSize);
	}
	if (app.layers.selectedSenses) {
		impl_app_world_senses_draw(app, drawList, origin, cellSize);
	}

	// -- hover and select
	ImGui::InvisibleButton(
		"world-canvas",
		ImVec2(std::max(viewSize.x, 1.0f), std::max(viewSize.y, 1.0f))
	);
	if (ImGui::IsItemHovered()) {
		ImVec2 const local = (ImGui::GetMousePos() - origin) / cellSize;
		i32v2 const cell {
			static_cast<i32>(std::floor(local.x)),
			static_cast<i32>(std::floor(local.y)),
		};
		std::optional<csim::ZonePosition> const picked = (
			impl_app_view_pick(app, cell)
		);
		std::optional<entt::entity> const character = (
			cctv ? std::nullopt : impl_app_view_pick_character(app, local)
		);
		if (character) { impl_app_character_tooltip(app, *character); }

		// -- a figure on camera, which a click picks out
		std::optional<csim::FootageFrameFigure> const figure = (
			cctv
			? impl_app_cctv_figure_at(
				app,
				*cctv,
				{ figures.data(), figures.size() },
				cell
			)
			: std::nullopt
		);
		if (figure) {
			std::string const doing {
				csim::enum_name(figure->sample.activity)
			};
			ImGui::BeginTooltip();
			ImGui::Text("figure #%u, %s", figure->track, doing.c_str());
			impl_app_cctv_features(figure->sample.features, 0u);
			ImGui::EndTooltip();
			if (ImGui::IsItemClicked()) {
				app.computers.highlight = figure->track;
			}
		}
		if (picked && !character && !figure) {
			csim::Tile const tileData = (
				csim::zone_tile(picked->zone, picked->position)
			);
			std::string const zoneName { csim::zone_name(picked->zone) };
			ImGui::BeginTooltip();
			ImGui::Text(
				"%s, tile %d %d",
				zoneName.c_str(),
				picked->position.x,
				picked->position.y
			);
			impl_app_text_enum("kind", tileData.kind);
			impl_app_text_enum("material", tileData.material);
			impl_app_text_enum("height", tileData.height);
			std::optional<csim::WorldSite> const site = (
				csim::world_site_at(*picked)
			);
			std::optional<std::string_view> const address = (
				site ? csim::address_of_site(*site) : std::nullopt
			);
			if (address) {
				ImGui::Text(
					"%.*s",
					static_cast<int>(address->size()),
					address->data()
				);
			}
			std::optional<csim::Computer> const computer = (
				csim::computer_at(*picked)
			);
			if (computer) {
				std::string const & name = csim::computer_data(*computer).name;
				ImGui::Text("%s, click to open", name.c_str());
			}
			ImGui::EndTooltip();
		}
		if (ImGui::IsItemClicked()) {
			app.selected = character;
			std::optional<csim::Computer> const computer = (
				picked && !character
				? csim::computer_at(*picked)
				: std::nullopt
			);
			if (computer) {
				app.computers.open = computer;
				app.computers.focus = true;
			}
		}
	}

	ImGui::EndChild();
	ImGui::End();
}

static
auto impl_app_panel_perf(csim::App const & app) -> void
{
	if (!ImGui::Begin("Perf")) {
		ImGui::End();
		return;
	}

	// -- totals
	f64 total = 0.0;
	for (f64 const milliseconds : app.perfSystemMilliseconds) {
		total += milliseconds;
	}
	f64 const target = (
		app.paused ? 0.0 : static_cast<f64>(skImplAppSpeeds[app.speedIndex])
	);
	ImGui::Text(
		"ticks per second %.1f of %.0f",
		app.perfTicksPerSecond,
		target
	);
	ImGui::Text(
		"frame %.1f ms: %.1f on ticks, up to %.1f on the rest",
		1000.0 / static_cast<f64>(ImGui::GetIO().Framerate),
		app.frameTickMilliseconds,
		app.frameOtherMilliseconds
	);
	f64 const ceiling = total > 0.0 ? 1000.0 / total : 0.0;
	ImGui::Text(
		"tick %.3f ms, at most %.0f ticks per second",
		total,
		ceiling
	);
	usize const characterCount = (
		app.registry.view<csim::CharacterComponentPosition const>().size()
	);
	ImGui::Text("characters %zu", characterCount);

	// -- memory
	f64 const megabyte = 1024.0 * 1024.0;
	if (app.perfMemory == 0u) {
		ImGui::TextDisabled("memory unknown on this system");
	} else {
		ImGui::Text(
			"memory %.1f MB, at most %.1f MB",
			static_cast<f64>(app.perfMemory) / megabyte,
			static_cast<f64>(app.perfMemoryPeak) / megabyte
		);
		if (characterCount > 0u) {
			ImGui::SameLine();
			ImGui::TextDisabled(
				"(%.1f KB a character)",
				static_cast<f64>(app.perfMemory)
					/ static_cast<f64>(characterCount)
					/ 1024.0
			);
		}
	}

	// -- cctv footage, in all and for a camera on average
	csim::FootageTotals const footage = csim::footage_totals();
	if (footage.cameras > 0u) {
		ImGui::Text(
			"footage %.2f MB over %llu cameras, %.1f KB a camera",
			static_cast<f64>(footage.bytes) / megabyte,
			static_cast<unsigned long long>(footage.cameras),
			static_cast<f64>(footage.bytes)
				/ static_cast<f64>(footage.cameras)
				/ 1024.0
		);
	}

	// -- one row per system
	if (ImGui::BeginTable("perf", 3, skImplAppTableFlags)) {
		ImGui::TableSetupColumn("system");
		ImGui::TableSetupColumn("ms per tick");
		ImGui::TableSetupColumn("share");
		ImGui::TableHeadersRow();
		u32 const count = csim::schedule_system_count(app.schedule);
		for (u32 index = 0u; index < count; ++index) {
			f64 const milliseconds = app.perfSystemMilliseconds[index];
			std::string_view const name = (
				csim::schedule_system_name(app.schedule, index)
			);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(name.data(), name.data() + name.size());
			ImGui::TableNextColumn();
			ImGui::Text("%.4f", milliseconds);
			ImGui::TableNextColumn();
			f32 const share = (
				total > 0.0 ? static_cast<f32>(milliseconds / total) : 0.0f
			);
			ImGui::ProgressBar(share, ImVec2(-1.0f, 0.0f));
		}
		ImGui::EndTable();
	}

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

// button selecting the entity when it is valid, plain text otherwise
static
auto impl_app_entity_button(
	csim::App & app,
	entt::entity const entity,
	std::optional<entt::entity> & select
) -> void
{
	if (entity == entt::null) {
		ImGui::TextDisabled("-");
		return;
	}
	ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
	char label[16];
	std::snprintf(label, sizeof(label), "%u", entt::to_integral(entity));
	if (app.registry.valid(entity) && ImGui::SmallButton(label)) {
		select = entity;
	}
	ImGui::PopID();
}

// returns the shift's hours as text, such as "09:00-17:00"
static
auto impl_app_shift_text(csim::WorkShift const & shift) -> std::string
{
	csim::CalendarDate const start = csim::calendar_date({ shift.start.ticks });
	csim::CalendarDate const end = (
		csim::calendar_date({ shift.start.ticks + shift.length.ticks })
	);
	return std::format(
		"{:02}:{:02}-{:02}:{:02}",
		start.hour,
		start.minute,
		end.hour,
		end.minute
	);
}

// numbers about the whole world, and what looks wrong among them
static
auto impl_app_panel_stats(csim::App & app) -> void
{
	std::optional<entt::entity> select {};
	csim::stats_panel(
		csim::StatsPanelInfo {
			.registry = app.registry,
			.timestamp = app.timestamp,
			.entityButton = [&](entt::entity const character) {
				impl_app_entity_button(app, character, select);
			},
		}
	);
	if (select) { app.selected = select; }
}

// returns what a kind of workplace is called, many of them
static
auto impl_app_workplace_kind_name(
	csim::WorkplaceKind const kind
) -> std::string_view
{
	switch (kind) {
		case csim::WorkplaceKind::Office: return "offices";
		case csim::WorkplaceKind::Store: return "stores";
		case csim::WorkplaceKind::Tavern: return "taverns";
		case csim::WorkplaceKind::TramDepot: return "tram depots";
		case csim::WorkplaceKind::ParcelDepot: return "parcel depots";
		case csim::WorkplaceKind::PoliceStation: return "police stations";
		case csim::WorkplaceKind::CityHall: return "city halls";
	}
	return "?";
}

// returns what those with a job role are called, many of them
static
auto impl_app_job_role_name(csim::JobRole const role) -> std::string_view
{
	switch (role) {
		case csim::JobRole::Worker: return "team members";
		case csim::JobRole::Manager: return "managers";
		case csim::JobRole::Clerk: return "clerks";
		case csim::JobRole::Bartender: return "bartenders";
		case csim::JobRole::TramDriver: return "drivers";
		case csim::JobRole::Courier: return "couriers";
		case csim::JobRole::Officer: return "officers";
		case csim::JobRole::CityAdmin: return "city admins";
	}
	return "?";
}

// lists everyone with a job, by kind of workplace and then by role
// writes what the officer is doing, after its button
static
auto impl_app_jobs_officer(
	csim::App & app,
	entt::entity const officer,
	std::optional<entt::entity> & select
) -> void
{
	ImGui::PushID(static_cast<int>(entt::to_integral(officer)));
	impl_app_entity_button(app, officer, select);
	ImGui::PopID();
	csim::logic::PoliceOfficer const * data = nullptr;
	for (
		csim::logic::PoliceOfficer const & each
		: csim::logic::police_officers()
	) {
		if (csim::police_entity_of(each.id) == officer) { data = &each; }
	}
	if (!data) { return; }
	ImGui::SameLine();
	std::string_view const stage = csim::enum_name(data->stage);
	ImGui::Text("%.*s", static_cast<int>(stage.size()), stage.data());
	if (data->lead) {
		ImGui::SameLine();
		ImGui::TextDisabled(
			"(%s)",
			csim::logic::police_lead_kind_name(data->lead->kind)
		);
	}
}

// lists the police in pairs: who is out in the field, who crunches the
//   evidence at a desk, and the case they work together
static
auto impl_app_jobs_police(
	csim::App & app,
	std::optional<entt::entity> & select
) -> void
{
	srat::slice<csim::PolicePair const> const pairs = csim::police_pairs();
	if (pairs.empty()) { return; }
	std::string const header = std::format(
		"Police pairs  {}###police-pairs",
		pairs.size()
	);
	if (!ImGui::CollapsingHeader(header.c_str())) { return; }
	ImGuiTableFlags const flags = (
		ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg
		| ImGuiTableFlags_SizingStretchProp
	);
	if (!ImGui::BeginTable("police-pairs", 4, flags)) { return; }
	ImGui::TableSetupColumn("pair");
	ImGui::TableSetupColumn("field worker");
	ImGui::TableSetupColumn("evidence cruncher");
	ImGui::TableSetupColumn("case");
	ImGui::TableHeadersRow();
	for (usize index = 0u; index < pairs.size(); ++index) {
		csim::PolicePair const & pair = pairs[index];
		ImGui::PushID(static_cast<int>(index));
		ImGui::TableNextRow();

		// -- the pair and its two officers
		ImGui::TableNextColumn();
		ImGui::Text("%zu", index + 1u);
		ImGui::TableNextColumn();
		impl_app_jobs_officer(app, pair.field, select);
		ImGui::TableNextColumn();
		impl_app_jobs_officer(app, pair.desk, select);

		// -- the case they work, if any
		ImGui::TableNextColumn();
		srat::slice<csim::logic::PoliceCase const> const cases = (
			csim::logic::police_cases()
		);
		srat::slice<u32 const> const pairCases = (
			csim::logic::police_pair_cases()
		);
		u32 const caseId = (
			index < pairCases.size() ? pairCases[index] : csim::logic::skPoliceNone
		);
		auto const found = std::ranges::find(
			cases,
			caseId,
			&csim::logic::PoliceCase::id
		);
		if (caseId == csim::logic::skPoliceNone || found == cases.end()) {
			ImGui::TextDisabled("no case");
		} else {
			std::string_view const action = csim::enum_name(found->action);
			std::string const place {
				csim::world_site_name(csim::police_site_of(found->place))
			};
			ImGui::Text(
				"case %u, %s: %.*s at %s",
				found->id,
				csim::logic::police_case_status_name(found->status),
				static_cast<int>(action.size()),
				action.data(),
				place.c_str()
			);
			ImGui::TextDisabled(
				"%zu suspects, %zu leads open, %zu statements",
				found->suspects.size(),
				found->leads.size(),
				found->statements.size()
			);
		}
		ImGui::PopID();
	}
	ImGui::EndTable();
}

static
auto impl_app_panel_jobs(csim::App & app) -> void
{
	if (!ImGui::Begin("Jobs")) {
		ImGui::End();
		return;
	}

	// -- everyone working, in id order
	std::vector<entt::entity> workers {};
	for (
		entt::entity const character
		: app.registry.view<csim::CharacterComponentJob const>()
	) {
		workers.emplace_back(character);
	}
	std::ranges::sort(workers);
	ImGui::Text("%zu people with a job", workers.size());
	if (workers.empty()) {
		ImGui::End();
		return;
	}

	// -- each kind of workplace, then each role in it
	std::optional<entt::entity> select;
	srat::array<csim::WorkplaceKind, 7> const kinds {{
		csim::WorkplaceKind::Office,
		csim::WorkplaceKind::Store,
		csim::WorkplaceKind::Tavern,
		csim::WorkplaceKind::TramDepot,
		csim::WorkplaceKind::ParcelDepot,
		csim::WorkplaceKind::PoliceStation,
		csim::WorkplaceKind::CityHall,
	}};
	srat::array<csim::JobRole, 8> const roles {{
		csim::JobRole::Manager,
		csim::JobRole::Worker,
		csim::JobRole::Clerk,
		csim::JobRole::Bartender,
		csim::JobRole::TramDriver,
		csim::JobRole::Courier,
		csim::JobRole::Officer,
		csim::JobRole::CityAdmin,
	}};
	for (csim::WorkplaceKind const kind : kinds) {
		auto const ofKind = [&](entt::entity const worker) {
			auto const & job = (
				app.registry.get<csim::CharacterComponentJob>(worker)
			);
			return csim::workplace_kind(job.workplace) == kind;
		};
		usize const inKind = static_cast<usize>(
			std::ranges::count_if(workers, ofKind)
		);
		if (inKind == 0u) { continue; }
		std::string const kindHeader = std::format(
			"{}  {}###{}",
			impl_app_workplace_kind_name(kind),
			inKind,
			static_cast<u32>(kind)
		);
		if (!ImGui::CollapsingHeader(kindHeader.c_str())) { continue; }
		ImGui::PushID(static_cast<int>(kind));
		for (csim::JobRole const role : roles) {
			std::vector<entt::entity> held {};
			for (entt::entity const worker : workers) {
				if (!ofKind(worker)) { continue; }
				auto const & job = (
					app.registry.get<csim::CharacterComponentJob>(worker)
				);
				if (job.role == role) { held.emplace_back(worker); }
			}
			if (held.empty()) { continue; }
			std::string const roleHeader = std::format(
				"{}  {}###{}",
				impl_app_job_role_name(role),
				held.size(),
				static_cast<u32>(role)
			);
			if (!ImGui::TreeNode(roleHeader.c_str())) { continue; }

			// -- each with where, when, and whether at work now
			for (entt::entity const worker : held) {
				auto const & job = (
					app.registry.get<csim::CharacterComponentJob>(worker)
				);
				auto const * const activity = (
					app.registry.try_get<csim::CharacterComponentActivity>(worker)
				);
				bool const working = (
					activity
					&& activity->kind == csim::CharacterActivityKind::Working
				);
				u64 const start = job.shift.start.ticks;
				u64 const end = start + job.shift.length.ticks;
				u64 const hour = csim::calendar_hours(1u).ticks;
				u64 const minute = csim::skCalendarTicksPerMinute;
				ImGui::PushID(static_cast<int>(entt::to_integral(worker)));
				impl_app_entity_button(app, worker, select);
				ImGui::SameLine();
				ImGui::Text(
					"%s, %02llu:%02llu-%02llu:%02llu%s",
					std::string { csim::workplace_name(job.workplace) }.c_str(),
					static_cast<unsigned long long>(start / hour % 24u),
					static_cast<unsigned long long>(start % hour / minute),
					static_cast<unsigned long long>(end / hour % 24u),
					static_cast<unsigned long long>(end % hour / minute),
					working ? ", at work now" : ""
				);
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	impl_app_jobs_police(app, select);
	if (select) { app.selected = select; }
	ImGui::End();
}

// what the people panel is searching for
static
auto impl_app_people_query() -> srat::array<char, 64> &
{
	static srat::array<char, 64> sQuery {};
	return sQuery;
}

// most people listed at once
static constexpr usize skImplAppPeopleListedMost = 200u;

// lists everyone whose name has the text typed in, any case
static
auto impl_app_panel_people(csim::App & app) -> void
{
	if (!ImGui::Begin("People")) {
		ImGui::End();
		return;
	}

	// -- what to look for
	srat::array<char, 64> & query = impl_app_people_query();
	ImGui::TextUnformatted("name");
	ImGui::SetNextItemWidth(-1.0f);
	ImGui::InputText("##people-name", query.ptr(), query.size());
	auto const lower = [](std::string text) {
		for (char & c : text) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	};
	std::string const wanted = lower(query.ptr());

	// -- everyone it matches, by name
	struct Match { std::string name; entt::entity who; };
	std::vector<Match> matches {};
	auto const named = app.registry.view<csim::CharacterComponentName const>();
	for (auto const [character, name] : named.each()) {
		std::string const text = csim::character_name_text(name.value);
		if (!wanted.empty() && !lower(text).contains(wanted)) { continue; }
		matches.emplace_back(Match { .name = text, .who = character });
	}
	std::ranges::sort(matches, {}, &Match::name);
	ImGui::Text("%zu people", matches.size());

	// -- each with where they are, and where they work
	std::optional<entt::entity> select;
	usize const listed = std::min(matches.size(), skImplAppPeopleListedMost);
	for (usize index = 0u; index < listed; ++index) {
		entt::entity const who = matches[index].who;
		ImGui::PushID(static_cast<int>(entt::to_integral(who)));
		impl_app_entity_button(app, who, select);
		auto const * const position = (
			app.registry.try_get<csim::CharacterComponentPosition>(who)
		);
		std::optional<csim::WorldSite> const site = (
			position ? csim::world_site_at(position->value) : std::nullopt
		);
		auto const * const job = (
			app.registry.try_get<csim::CharacterComponentJob>(who)
		);
		ImGui::SameLine();
		ImGui::TextDisabled(
			"%s%s%s",
			site ? std::string { csim::world_site_name(*site) }.c_str() : "out",
			job ? ", works at " : "",
			job ? std::string { csim::workplace_name(job->workplace) }.c_str() : ""
		);
		ImGui::PopID();
	}
	if (matches.size() > listed) {
		ImGui::TextDisabled("and %zu more", matches.size() - listed);
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

static
auto impl_app_panel_workplaces(csim::App & app) -> void
{
	if (!ImGui::Begin("Workplaces")) {
		ImGui::End();
		return;
	}

	// -- one row per workplace
	std::optional<entt::entity> select;
	if (ImGui::BeginTable("workplaces", 3, skImplAppTableFlags)) {
		ImGui::TableSetupColumn("workplace");
		ImGui::TableSetupColumn("workers");
		ImGui::TableSetupColumn("working now");
		ImGui::TableHeadersRow();
		for (csim::Workplace const workplace : csim::workplaces()) {
			// -- count who is at work
			srat::slice<entt::entity const> const workers = (
				csim::workplace_workers(workplace)
			);
			usize working = 0u;
			for (entt::entity const worker : workers) {
				auto const * const activity = (
					app.registry.try_get<csim::CharacterComponentActivity>(worker)
				);
				bool const atWork = (
					activity
					&& activity->kind == csim::CharacterActivityKind::Working
				);
				working += atWork ? 1u : 0u;
			}

			// -- columns
			ImGui::TableNextRow();
			ImGui::PushID(static_cast<int>(workplace.id));
			ImGui::TableNextColumn();
			std::string const name { csim::workplace_name(workplace) };
			ImGui::TextUnformatted(name.c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%zu", workers.size());
			ImGui::TableNextColumn();
			ImGui::Text("%zu", working);
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	// -- workers of each workplace, by shift
	for (csim::Workplace const workplace : csim::workplaces()) {
		std::string const name { csim::workplace_name(workplace) };
		ImGui::PushID(static_cast<int>(workplace.id));
		if (ImGui::CollapsingHeader(name.c_str())) {
			srat::slice<entt::entity const> const workers = (
				csim::workplace_workers(workplace)
			);

			// -- each desk area, with how many of its workers are there
			for (
				csim::WorldSiteArea const & area
				: csim::world_site_areas(csim::workplace_site(workplace))
			) {
				if (area.role != csim::WorldSiteAreaRole::Desks) { continue; }
				usize assigned = 0u;
				usize present = 0u;
				for (entt::entity const worker : workers) {
					auto const & job = (
						app.registry.get<csim::CharacterComponentJob>(worker)
					);
					if (!(job.desks == area.region)) { continue; }
					assigned += 1u;
					csim::ZonePosition const position = (
						app.registry.get<csim::CharacterComponentPosition>(worker)
						.value
					);
					bool const there = (
						csim::zone_region_contains(area.region, position)
					);
					present += there ? 1u : 0u;
				}
				std::string_view const areaName = (
					csim::zone_region_name(area.region)
				);
				ImGui::Text(
					"%.*s: %zu of %zu there",
					static_cast<int>(areaName.size()),
					areaName.data(),
					present,
					assigned
				);
			}

			// -- every worker and their shift
			if (ImGui::TreeNode("workers")) {
				for (entt::entity const worker : workers) {
					auto const & job = (
						app.registry.get<csim::CharacterComponentJob>(worker)
					);
					impl_app_entity_button(app, worker, select);
					ImGui::SameLine();
					std::string const shift = impl_app_shift_text(job.shift);
					ImGui::TextUnformatted(shift.c_str());
				}
				ImGui::TreePop();
			}
		}
		ImGui::PopID();
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

// returns a moment as text, such as "day 3 09:41"
static
auto impl_app_time_text(csim::CalendarTimestamp const time) -> std::string
{
	csim::CalendarDate const date = csim::calendar_date(time);
	return std::format(
		"day {} {:02}:{:02}",
		csim::calendar_day_index(time),
		date.hour,
		date.minute
	);
}

// returns the character's real name
static
auto impl_app_character_label(
	csim::App const & app,
	entt::entity const character
) -> std::string
{
	auto const * const name = (
		app.registry.valid(character)
		? app.registry.try_get<csim::CharacterComponentName>(character)
		: nullptr
	);
	if (name) { return csim::character_name_text(name->value); }
	return std::format("entity {}", entt::to_integral(character));
}

// returns where something happened as text, such as " at square", empty when
//   it was nowhere in particular
static
auto impl_app_site_text(
	std::optional<csim::WorldSite> const site
) -> std::string
{
	if (!site || !csim::world_site_valid(*site)) { return {}; }
	return std::format(" at {}", csim::world_site_name(*site));
}

// returns a fact as text, such as "WorksAt office 1 (3 days)"
static
auto impl_app_fact_text(csim::MemoryFact const & fact) -> std::string
{
	return std::format(
		"{} {} ({} days)",
		csim::enum_name(fact.kind),
		csim::world_site_name(fact.site),
		fact.days
	);
}

// lists every trait, those not known greyed out
static
auto impl_app_traits_list(csim::CharacterTraits const & traits) -> void
{
	ImGui::TextWrapped("%s", csim::render_traits_text(traits).c_str());
	ImGui::Text("%u of %u traits", traits.count(), csim::skCharacterTraitCount);
	for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
		auto const trait = static_cast<csim::CharacterTrait>(index);
		std::string const name { csim::enum_name(trait) };
		std::string const value {
			csim::character_trait_value_name(trait, traits.get(trait))
		};
		if (traits.get(trait) == 0u) {
			ImGui::TextDisabled("%s: ?", name.c_str());
		} else {
			ImGui::Text("%s: %s", name.c_str(), value.c_str());
		}
	}
}

// shows what is known of someone's appearance, only the cues observed
static
auto impl_app_persona_appearance(
	csim::MemoryPersonaData const & data
) -> void
{
	auto const has = [&](csim::MemoryPersonaCue const cue) {
		return (data.cues & static_cast<u8>(cue)) != 0u;
	};
	csim::CharacterAppearance const & seen = data.appearance;
	if (has(csim::MemoryPersonaCue::Face)) {
		ImGui::Text("face %04x", seen.face);
	}
	if (has(csim::MemoryPersonaCue::Voice)) {
		ImGui::Text("voice %04x", seen.voice);
	}
	impl_app_traits_list(seen.traits);
}

// a tree node for one person the character knows, holding everything it
//   knows about them
static
auto impl_app_memory_persona_node(
	csim::App & app,
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona,
	std::optional<entt::entity> & select
) -> void
{
	// -- header
	csim::MemoryPersonaTable const & table = memory.personas();
	csim::MemoryPersonaData const & data = table.data(persona);
	std::optional<csim::MemoryExchange> const exchange = (
		memory.exchangeWith(persona)
	);
	std::string const header = (
		std::format(
			"{}  familiar {}%  talked {}###persona{}",
			csim::render_memory_persona_text(table, persona),
			csim::memory_persona_familiarity_percent(data.familiarity),
			exchange ? exchange->count : 0u,
			persona.index
		)
	);
	if (!ImGui::TreeNode(header.c_str())) { return; }

	// -- who they are believed to be, and when last seen
	ImGui::TextUnformatted("believed to be");
	ImGui::SameLine();
	impl_app_entity_button(app, data.believed, select);
	csim::CalendarDate const seen = csim::calendar_date(data.lastSeen);
	ImGui::Text(
		"last seen day %llu %02u:%02u",
		static_cast<unsigned long long>(csim::calendar_day_index(data.lastSeen)),
		seen.hour,
		seen.minute
	);
	ImGui::Text("familiarity %u", data.familiarity);

	// -- appearance as remembered
	if (ImGui::TreeNode("appearance")) {
		impl_app_persona_appearance(data);
		ImGui::TreePop();
	}

	// -- talking
	if (exchange) {
		csim::CalendarDate const last = csim::calendar_date(exchange->last);
		ImGui::Text(
			"talked %u times, last %02u:%02u",
			exchange->count,
			last.hour,
			last.minute
		);
	}

	// -- places and facts
	std::vector<csim::MemorySighting> const sightings = (
		memory.sightingsOf(persona)
	);
	if (!sightings.empty() && ImGui::TreeNode("seen at")) {
		for (csim::MemorySighting const & sighting : sightings) {
			std::string_view const place = (
				csim::world_site_name(sighting.site)
			);
			ImGui::Text(
				"%.*s, %u days",
				static_cast<int>(place.size()),
				place.data(),
				sighting.days
			);
		}
		ImGui::TreePop();
	}
	for (csim::MemoryFact const & fact : memory.factsAbout(persona)) {
		std::string const text = impl_app_fact_text(fact);
		ImGui::BulletText("%s", text.c_str());
	}
	ImGui::TreePop();
}

// a tree node for something the character was told, holding who told it
static
auto impl_app_memory_hearsay_node(
	csim::App & app,
	csim::CharacterComponentMemory const & memory,
	csim::MemoryHearsay const & hearsay,
	std::optional<entt::entity> & select
) -> void
{
	// -- header
	csim::MemoryPersonaTable const & table = memory.personas();
	std::string const header = (
		std::format(
			"{} {}{}  {}% sure",
			impl_app_time_text(hearsay.claim.timestamp),
			csim::render_memory_claim_text(hearsay.claim, table),
			impl_app_site_text(hearsay.claim.site),
			hearsay.confidence
		)
	);
	bool const open = ImGui::TreeNode("hearsay", "%s", header.c_str());
	if (ImGui::IsItemClicked()) { app.selectedEvent = hearsay.event; }
	if (!open) { return; }

	// -- who told it
	for (csim::MemoryHearsaySource const & source : hearsay.sources) {
		std::string const text = (
			std::format(
				"told by {}, {}",
				csim::render_memory_persona_text(table, source.persona),
				impl_app_time_text(source.timestamp)
			)
		);
		impl_app_entity_button(app, source.entity, select);
		ImGui::SameLine();
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::TreePop();
}

// a tree node for a tie between two people, holding why it is how it is
static
auto impl_app_memory_tie_node(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryTie const & tie
) -> void
{
	// -- header, green for liking and red for disliking
	csim::MemoryPersonaTable const & table = memory.personas();
	std::string const from = (
		tie.from == csim::skMemoryPersonaSelf
		? std::string {}
		: csim::render_memory_persona_text(table, tie.from) + " "
	);
	std::string const header = (
		std::format(
			"{}{} {}  {:+}",
			from,
			csim::render_memory_tie_text(tie.kind, tie.strength),
			csim::render_memory_subject_text(table, tie.to),
			tie.strength
		)
	);
	ImVec4 const color = (
		tie.kind == csim::MemoryTieKind::Irritation
		? ImVec4(1.0f, 0.7f, 0.3f, 1.0f)
		: tie.strength >= 0
		? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
		: ImVec4(1.0f, 0.45f, 0.4f, 1.0f)
	);
	ImGui::PushID(static_cast<int>(tie.from.index));
	ImGui::PushID(static_cast<int>(tie.to.persona.index));
	ImGui::PushID(static_cast<int>(tie.to.id));
	ImGui::PushID(static_cast<int>(tie.kind));
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	bool const open = ImGui::TreeNode("tie", "%s", header.c_str());
	ImGui::PopStyleColor();

	// -- why, latest first
	for (u32 index = tie.reasonCount; open && index > 0u; --index) {
		csim::MemoryTieReason const & reason = tie.reasons[index - 1u];
		bool const toFace = (
			reason.action == csim::MemoryAction::Opinion
			&& csim::MemorySubject { reason.source } == tie.to
		);
		std::string const text = (
			std::format(
				"{:+} {}, {}",
				reason.change,
				(
					toFace
					? std::string { "said what they think of me" }
					: csim::render_memory_reason_text(reason, table)
				),
				impl_app_time_text(reason.timestamp)
			)
		);
		ImGui::BulletText("%s", text.c_str());
	}
	if (open) { ImGui::TreePop(); }
	ImGui::PopID();
	ImGui::PopID();
	ImGui::PopID();
	ImGui::PopID();
}

// shows what everyone else really feels about the character
static
auto impl_app_character_reputation(
	csim::App const & app,
	entt::entity const character,
	std::optional<entt::entity> & select
) -> void
{
	if (!ImGui::TreeNode("what others feel")) { return; }

	// -- everyone who knows them
	struct Feeling { entt::entity who; i32 strength; };
	std::vector<Feeling> feelings {};
	auto const view = app.registry.view<csim::CharacterComponentMemory const>();
	for (auto const [other, memory] : view.each()) {
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(character)
		);
		i32 const strength = persona ? memory.liking(*persona) : 0;
		if (strength == 0) { continue; }
		feelings.emplace_back(Feeling { .who = other, .strength = strength });
	}
	std::ranges::stable_sort(
		feelings,
		std::greater {},
		[](Feeling const & feeling) { return std::abs(feeling.strength); }
	);
	if (feelings.empty()) { ImGui::TextDisabled("nobody cares"); }

	// -- strongest first
	for (Feeling const & feeling : feelings) {
		std::string const name = impl_app_character_label(app, feeling.who);
		ImGui::PushID(static_cast<int>(entt::to_integral(feeling.who)));
		if (ImGui::SmallButton(name.c_str())) { select = feeling.who; }
		ImGui::SameLine();
		ImGui::TextColored(
			feeling.strength >= 0
				? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
				: ImVec4(1.0f, 0.45f, 0.4f, 1.0f),
			"%+d",
			feeling.strength
		);
		ImGui::PopID();
	}
	ImGui::TreePop();
}

// returns what the bond is as text, such as "married" or "ex (was steady)"
static
auto impl_app_bond_text(
	csim::BondKind const kind,
	csim::RomanceStage const stage,
	std::optional<csim::RomanceStage> const peak
) -> std::string
{
	auto const stageText = [](csim::RomanceStage const of) -> std::string_view {
		switch (of) {
			case csim::RomanceStage::Flirting: return "flirting";
			case csim::RomanceStage::Dating: return "dating";
			case csim::RomanceStage::Hookup: return "hooking up";
			case csim::RomanceStage::Steady: return "steady";
			case csim::RomanceStage::Married: return "married";
			case csim::RomanceStage::Ex: return "ex";
		}
		return "?";
	};
	switch (kind) {
		case csim::BondKind::Parent: return "parent of";
		case csim::BondKind::Sibling: return "sibling";
		case csim::BondKind::Friend: return "friend";
		case csim::BondKind::Rival: return "rival";
		case csim::BondKind::Romance: break;
	}
	std::string text { stageText(stage) };
	if (stage == csim::RomanceStage::Ex && peak) {
		text += std::format(" (was {})", stageText(*peak));
	}
	return text;
}

// a list of what the character believes people are to each other
static
auto impl_app_memory_bonds(
	csim::CharacterComponentMemory const & memory
) -> void
{
	srat::slice<csim::MemoryBondBelief const> const beliefs = (
		memory.bonds().beliefs()
	);
	std::string const label = (
		std::format("believes of bonds ({})###bonds", beliefs.size())
	);
	if (!ImGui::TreeNode(label.c_str())) { return; }
	csim::MemoryPersonaTable const & table = memory.personas();
	auto const who = [&](csim::MemoryPersona const persona) -> std::string {
		if (persona == csim::skMemoryPersonaSelf) { return "self"; }
		return csim::render_memory_persona_text(table, persona);
	};
	for (csim::MemoryBondBelief const & belief : beliefs) {
		std::string const source = (
			belief.source == csim::skMemoryPersonaSelf
			? std::string {}
			: std::format(", from {}", who(belief.source))
		);
		std::string const text = (
			std::format(
				"{} - {} - {}  {}%{}",
				who(belief.a),
				impl_app_bond_text(belief.kind, belief.stage, std::nullopt),
				who(belief.b),
				belief.confidence,
				source
			)
		);
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::TreePop();
}

// draws what the viewer thinks of someone, only from its own memory: how it
//   knows them, how they look to it, how it feels, and what it believes
static
auto impl_app_character_perspective(
	csim::App const & app,
	entt::entity const viewer,
	entt::entity const character
) -> void
{
	std::string const viewerName = impl_app_character_label(app, viewer);
	ImGui::TextDisabled("as %s sees them", viewerName.c_str());
	ImGui::Separator();
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(viewer)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory ? memory->personas().believedPersona(character) : std::nullopt
	);
	if (!persona) {
		ImGui::TextUnformatted("a stranger, never noticed before");
		return;
	}
	csim::MemoryPersonaTable const & table = memory->personas();
	csim::MemoryPersonaData const & data = table.data(*persona);

	// -- who they are taken for, and how well
	std::string const name = csim::render_memory_persona_text(table, *persona);
	ImGui::TextUnformatted(name.c_str());
	std::optional<csim::MemoryExchange> const exchange = (
		memory->exchangeWith(*persona)
	);
	ImGui::Text(
		"familiar %u%%, talked %u times, last seen %s",
		csim::memory_persona_familiarity_percent(data.familiarity),
		exchange ? exchange->count : 0u,
		impl_app_time_text(data.lastSeen).c_str()
	);
	if (data.cues != 0u) {
		std::string const looks = (
			csim::render_traits_text(data.appearance.traits)
		);
		ImGui::TextWrapped("looks like %s", looks.c_str());
	}

	// -- feelings both ways, as far as the viewer knows
	csim::MemorySubject const them { *persona };
	csim::MemorySubject const self { csim::skMemoryPersonaSelf };
	bool feelings = false;
	for (csim::MemoryTie const & tie : memory->ties().tiesOf(*persona)) {
		bool const mine = tie.from == csim::skMemoryPersonaSelf && tie.to == them;
		bool const theirs = tie.from == *persona && tie.to == self;
		if ((!mine && !theirs) || tie.strength == 0) { continue; }
		if (!feelings) { ImGui::Separator(); feelings = true; }
		ImVec4 const color = (
			tie.kind == csim::MemoryTieKind::Irritation
			? ImVec4(1.0f, 0.7f, 0.3f, 1.0f)
			: tie.strength >= 0
			? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
			: ImVec4(1.0f, 0.45f, 0.4f, 1.0f)
		);
		std::string_view const word = (
			csim::render_memory_tie_text(tie.kind, tie.strength)
		);
		ImGui::TextColored(
			color,
			mine ? "%.*s them  %+d" : "thinks they %.*s me  %+d",
			static_cast<int>(word.size()),
			word.data(),
			tie.strength
		);
	}

	// -- what they are believed to be to others
	auto const who = [&](csim::MemoryPersona const of) -> std::string {
		if (of == csim::skMemoryPersonaSelf) { return "me"; }
		if (of == *persona) { return "them"; }
		return csim::render_memory_persona_text(table, of);
	};
	bool bonds = false;
	for (csim::MemoryBondBelief const & belief : memory->bonds().beliefs()) {
		if (belief.a != *persona && belief.b != *persona) { continue; }
		if (!bonds) { ImGui::Separator(); bonds = true; }
		ImGui::Text(
			"%s - %s - %s  %u%%",
			who(belief.a).c_str(),
			impl_app_bond_text(belief.kind, belief.stage, std::nullopt).c_str(),
			who(belief.b).c_str(),
			static_cast<u32>(belief.confidence)
		);
	}

	// -- what is known about them
	std::vector<csim::MemoryFact> const facts = memory->factsAbout(*persona);
	if (!facts.empty()) { ImGui::Separator(); }
	for (csim::MemoryFact const & fact : facts) {
		std::string const text = impl_app_fact_text(fact);
		ImGui::BulletText("%s", text.c_str());
	}

	// -- and who it really is, which the viewer may not know
	ImGui::Separator();
	std::string const real = impl_app_character_label(app, character);
	ImGui::TextDisabled("really %s", real.c_str());
}

// draws where a character was, what it expects of those close to it, and what
//   it keeps from others
static
auto impl_app_memory_whereabouts(
	csim::CharacterComponentMemory const & memory
) -> void
{
	csim::MemoryWhereabouts const & whereabouts = memory.whereabouts();
	csim::MemoryPersonaTable const & table = memory.personas();
	auto const place = [&](std::optional<csim::WorldSite> const site) {
		return (
			site
			? csim::render_memory_subject_text(table, *site)
			: std::string { "out and about" }
		);
	};

	// -- diary, latest first
	if (ImGui::TreeNode("diary")) {
		srat::slice<csim::MemoryStay const> const stays = whereabouts.own();
		for (usize index = stays.size(); index > 0u; --index) {
			csim::MemoryStay const & stay = stays[index - 1u];
			std::string const text = std::format(
				"{} - {} {}",
				impl_app_time_text(stay.from),
				impl_app_time_text(stay.to),
				place(stay.site)
			);
			ImGui::BulletText("%s", text.c_str());
		}
		ImGui::TreePop();
	}

	// -- those closest
	std::string const closeLabel = (
		std::format("close to ({})###close", whereabouts.close().size())
	);
	srat::array<char const *, csim::skMemoryDayParts> const parts {{
		"nights", "mornings", "afternoons", "evenings",
	}};
	if (ImGui::TreeNode(closeLabel.c_str())) {
		for (csim::MemoryPersona const persona : whereabouts.close()) {
			std::string const name = (
				csim::render_memory_persona_text(table, persona)
			);
			ImGui::PushID(static_cast<int>(persona.index));
			if (ImGui::TreeNode(name.c_str())) {
				for (csim::MemoryRoutine const & routine : whereabouts.routines()) {
					if (routine.persona != persona) { continue; }
					std::string const text = std::format(
						"{} {}: {} ({}x)",
						csim::calendar_weekday_name(routine.weekday),
						parts[routine.part],
						place(routine.site),
						routine.days
					);
					ImGui::BulletText("%s", text.c_str());
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		ImGui::TreePop();
	}

	// -- secrets, and what was made up
	std::string const secretsLabel = std::format(
		"secrets ({})###secrets",
		whereabouts.secrets().size()
	);
	if (ImGui::TreeNode(secretsLabel.c_str())) {
		for (csim::MemorySecret const & secret : whereabouts.secrets()) {
			bool const everyone = (
				secret.hiddenFrom == csim::skMemoryPersonaSentinel
			);
			std::string const text = std::format(
				"{} {}, kept from {}",
				impl_app_time_text(secret.from),
				csim::enum_name(secret.kind),
				(
					everyone
					? std::string { "everyone" }
					: csim::render_memory_persona_text(table, secret.hiddenFrom)
				)
			);
			ImGui::BulletText("%s", text.c_str());
		}
		for (csim::MemoryLie const & lie : whereabouts.lies()) {
			std::string const text = std::format(
				"{} claims to have been {}",
				impl_app_time_text(lie.at),
				place(lie.site)
			);
			ImGui::BulletText("%s", text.c_str());
		}
		ImGui::TreePop();
	}

	// -- wondering about
	std::string const wondersLabel = std::format(
		"wonders about ({})###wonders",
		whereabouts.inquiries().size()
	);
	if (ImGui::TreeNode(wondersLabel.c_str())) {
		for (csim::MemoryInquiry const & inquiry : whereabouts.inquiries()) {
			std::string const text = std::format(
				"{} at {}, {}% sure it's a lie",
				csim::render_memory_persona_text(table, inquiry.persona),
				impl_app_time_text(inquiry.at),
				memory.distrust(inquiry.persona)
			);
			ImGui::BulletText("%s", text.c_str());
		}
		ImGui::TreePop();
	}
}

// shows everything a character remembers, as a tree to dig into
static
auto impl_app_character_memory(
	csim::App & app,
	csim::CharacterComponentMemory const & memory,
	std::optional<entt::entity> & select
) -> void
{
	// -- people, most familiar first
	csim::MemoryPersonaTable const & table = memory.personas();
	std::vector<csim::MemoryPersona> personas = table.personas();
	std::ranges::sort(
		personas,
		std::greater {},
		[&](csim::MemoryPersona const persona) {
			return table.data(persona).familiarity;
		}
	);
	ImGui::SeparatorText("memory");
	std::string const peopleLabel = (
		std::format(
			"people ({})###people",
			personas.size()
		)
	);
	if (ImGui::TreeNode(peopleLabel.c_str())) {
		for (csim::MemoryPersona const persona : personas) {
			impl_app_memory_persona_node(app, memory, persona, select);
		}
		ImGui::TreePop();
	}

	// -- in view right now
	std::string const viewLabel = (
		std::format(
			"in view ({})###in-view",
			memory.inView().size()
		)
	);
	if (ImGui::TreeNode(viewLabel.c_str())) {
		for (csim::MemoryInView const & seen : memory.inView()) {
			ImGui::PushID(static_cast<int>(entt::to_integral(seen.entity)));
			impl_app_entity_button(app, seen.entity, select);
			ImGui::SameLine();
			std::string const label = (
				csim::render_memory_persona_text(table, seen.persona)
			);
			ImGui::TextUnformatted(label.c_str());
			ImGui::PopID();
		}
		ImGui::TreePop();
	}

	// -- events seen, newest first, each selecting the event
	srat::slice<csim::MemoryEpisode const> const episodes = memory.episodes();
	std::string const sawLabel = std::format("saw ({})###saw", episodes.size());
	if (ImGui::TreeNode(sawLabel.c_str())) {
		for (usize index = episodes.size(); index > 0u; --index) {
			csim::MemoryEpisode const & episode = episodes[index - 1u];
			std::string const text = (
				std::format(
					"{} {}{}",
					impl_app_time_text(episode.claim.timestamp),
					csim::render_memory_claim_text(episode.claim, table),
					impl_app_site_text(episode.claim.site)
				)
			);
			ImGui::PushID(static_cast<int>(index));
			bool const isSelected = episode.event == app.selectedEvent;
			if (ImGui::Selectable(text.c_str(), isSelected)) {
				app.selectedEvent = episode.event;
			}
			ImGui::PopID();
		}
		ImGui::TreePop();
	}

	// -- things told, newest first, each selecting the event
	srat::slice<csim::MemoryHearsay const> const told = memory.hearsay();
	std::string const heardLabel = (
		std::format(
			"heard ({})###heard",
			told.size()
		)
	);
	if (ImGui::TreeNode(heardLabel.c_str())) {
		for (usize index = told.size(); index > 0u; --index) {
			ImGui::PushID(static_cast<int>(index));
			impl_app_memory_hearsay_node(app, memory, told[index - 1u], select);
			ImGui::PopID();
		}
		ImGui::TreePop();
	}

	// -- feelings, strongest first, and what others are believed to feel
	std::vector<csim::MemoryTie> feelings {};
	std::vector<csim::MemoryTie> beliefs {};
	for (csim::MemoryTie const & tie : memory.ties().ties()) {
		bool const own = tie.from == csim::skMemoryPersonaSelf;
		(own ? feelings : beliefs).emplace_back(tie);
	}
	auto const strength = [](csim::MemoryTie const & tie) {
		return std::abs(static_cast<i32>(tie.strength));
	};
	std::ranges::stable_sort(feelings, std::greater {}, strength);
	std::ranges::stable_sort(beliefs, std::greater {}, strength);
	std::string const feelsLabel = (
		std::format("feels ({})###feels", feelings.size())
	);
	if (ImGui::TreeNode(feelsLabel.c_str())) {
		for (csim::MemoryTie const & tie : feelings) {
			impl_app_memory_tie_node(memory, tie);
		}
		ImGui::TreePop();
	}
	std::string const believesLabel = (
		std::format("believes of others ({})###believes", beliefs.size())
	);
	if (ImGui::TreeNode(believesLabel.c_str())) {
		for (csim::MemoryTie const & tie : beliefs) {
			impl_app_memory_tie_node(memory, tie);
		}
		ImGui::TreePop();
	}

	impl_app_memory_bonds(memory);

	// -- where it was, where others tend to be, and what it keeps quiet
	impl_app_memory_whereabouts(memory);

	// -- everything believed about people
	std::string const factsLabel = (
		std::format(
			"facts ({})###facts",
			memory.facts().size()
		)
	);
	if (ImGui::TreeNode(factsLabel.c_str())) {
		for (csim::MemoryFact const & fact : memory.facts()) {
			std::string const about = (
				csim::render_memory_persona_text(table, fact.subject)
			);
			std::string const text = impl_app_fact_text(fact);
			ImGui::BulletText("%s: %s", about.c_str(), text.c_str());
		}
		ImGui::TreePop();
	}
}

// a button starting an argument with someone the character is talking with
static
auto impl_app_argument_button(
	csim::App & app,
	entt::entity const character
) -> void
{
	// -- whoever it talks with, unless already arguing
	csim::Conversation const conversation = (
		app.registry.get<csim::CharacterComponentConversation>(character)
		.conversation
	);
	if (csim::conversation_kind(conversation) != csim::ConversationKind::Talk) {
		ImGui::TextUnformatted("arguing");
		return;
	}
	srat::slice<entt::entity const> const participants = (
		csim::conversation_participants(conversation)
	);
	auto const target = (
		std::ranges::find_if(
			participants,
			[&](entt::entity const other) { return other != character; }
		)
	);
	if (target == participants.end()) { return; }

	// -- start it
	if (!ImGui::Button("start argument")) { return; }
	csim::character_argument_start(
		csim::CharacterArgumentStartInfo {
			.registry = app.registry,
			.instigator = character,
			.target = *target,
			.timestamp = app.timestamp,
			.worldSeed = 1u,
		}
	);
}

// draws a bar of everything from 0 to 100, what is comfortable, and a marker
static
auto impl_app_range_bar(
	char const * const id,
	u32 const value,
	u32 const low,
	u32 const high
) -> void
{
	ImVec2 const min = ImGui::GetCursorScreenPos();
	ImVec2 const size {
		std::max(ImGui::GetContentRegionAvail().x, 50.0f),
		ImGui::GetFrameHeight(),
	};
	ImGui::Dummy(size);
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	auto const at = [&](u32 const percent) {
		return min.x + size.x * static_cast<f32>(percent) / 100.0f;
	};
	drawList->AddRectFilled(min, min + size, IM_COL32(50, 50, 60, 255), 3.0f);
	drawList->AddRectFilled(
		ImVec2(at(low), min.y),
		ImVec2(at(high), min.y + size.y),
		IM_COL32(70, 140, 80, 255)
	);
	bool const comfortable = value >= low && value <= high;
	drawList->AddRectFilled(
		ImVec2(at(value) - 2.0f, min.y),
		ImVec2(at(value) + 2.0f, min.y + size.y),
		comfortable ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 140, 90, 255)
	);
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip(
			"%s: %u%%, happy from %u%% to %u%%",
			id,
			value,
			low,
			high
		);
	}
}

// returns what an agenda purpose is called
static
auto impl_app_purpose_name(
	csim::CharacterAgendaPurpose const purpose
) -> std::string_view
{
	using Purpose = csim::CharacterAgendaPurpose;
	switch (purpose) {
		case Purpose::Meet: return "meet";
		case Purpose::Eat: return "eat";
		case Purpose::Dinner: return "dinner";
		case Purpose::Shop: return "shop";
		case Purpose::Stock: return "stock";
		case Purpose::Work: return "work";
		case Purpose::Sleep: return "sleep";
		case Purpose::Visit: return "visit";
		case Purpose::Stroll: return "stroll";
		case Purpose::Worship: return "worship";
		case Purpose::Play: return "play";
		case Purpose::Watch: return "watch";
		case Purpose::Errand: return "errand";
		case Purpose::Lunch: return "lunch";
		case Purpose::Follow: return "follow";
		case Purpose::Gather: return "gather";
		case Purpose::Wander: return "wander";
		case Purpose::Rob: return "rob";
		case Purpose::Flee: return "flee";
		case Purpose::Case: return "case";
		case Purpose::Peek: return "peek";
		case Purpose::Deliver: return "deliver";
		case Purpose::Fetch: return "fetch";
		case Purpose::Investigate: return "investigate";
		case Purpose::Jail: return "jail";
	}
	return "?";
}

// returns an agenda entry as text, such as "work at office 1, 09:00-17:00"
static
auto impl_app_agenda_text(
	csim::CharacterAgendaEntry const & entry
) -> std::string
{
	csim::CalendarDate const start = csim::calendar_date(entry.start);
	csim::CalendarDate const end = csim::calendar_date(entry.end);
	return std::format(
		"{} at {}, {:02}:{:02}-{:02}:{:02}",
		impl_app_purpose_name(entry.purpose),
		csim::zone_region_name(entry.region),
		start.hour, start.minute, end.hour, end.minute
	);
}

// returns what the character is doing in a line, from its agenda
static
auto impl_app_action_summary(
	csim::App const & app,
	entt::entity const character
) -> std::string
{
	entt::registry const & registry = app.registry;
	std::string text;
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	std::optional<csim::CharacterAgendaEntry> const current = (
		agenda ? agenda->agendaAtTimestamp(app.timestamp) : std::nullopt
	);
	text = current ? impl_app_agenda_text(*current) : "nothing planned";

	// -- an officer says what it is doing right now, over its errand
	std::optional<std::string> const doing = (
		csim::character_officer_doing_text(registry, character, app.timestamp)
	);
	if (doing) { return *doing; }
	if (csim::character_following(registry, character)) {
		text += ", following someone";
	}
	return text;
}

// shows what the character is doing, from its activity and agenda
static
auto impl_app_character_action(
	csim::App const & app,
	entt::entity const character
) -> void
{
	entt::registry const & registry = app.registry;
	ImGui::SeparatorText("action");
	std::string_view const where = impl_app_whereabouts(app, character);
	ImGui::Text("%.*s", static_cast<int>(where.size()), where.data());

	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	if (activity && activity->kind != csim::CharacterActivityKind::Idle) {
		csim::CalendarDate const until = csim::calendar_date(activity->until);
		char const * const names[] = {
			"idle", "eating", "shopping", "working", "sleeping",
			"passed out", "robbing",
		};
		ImGui::Text(
			"activity %s until %02u:%02u",
			names[static_cast<u32>(activity->kind)], until.hour, until.minute
		);
	}
	std::optional<std::string> const doing = (
		csim::character_officer_doing_text(registry, character, app.timestamp)
	);
	if (doing) {
		ImGui::Text("doing: %s", doing->c_str());
	} else if (csim::character_following(registry, character)) {
		ImGui::TextUnformatted("following someone");
	}

	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	if (!agenda) { return; }
	std::optional<csim::CharacterAgendaEntry> const current = (
		agenda->agendaAtTimestamp(app.timestamp)
	);
	if (current) {
		ImGui::Text("agenda: %s", impl_app_agenda_text(*current).c_str());
	} else {
		ImGui::TextDisabled("agenda: nothing now");
	}
	std::optional<csim::CharacterAgendaEntry> const next = (
		agenda->entryAfterTimestamp(app.timestamp)
	);
	if (next) {
		ImGui::Text("next: %s", impl_app_agenda_text(*next).c_str());
	}
}

// -----------------------------------------------------------------------------
// -- lore
// -----------------------------------------------------------------------------

// colors for the lore, by what it is
static constexpr ImVec4 skImplAppLoreTroubled { 1.0f, 0.5f, 0.45f, 1.0f };
static constexpr ImVec4 skImplAppLoreGood { 0.5f, 1.0f, 0.6f, 1.0f };
static constexpr ImVec4 skImplAppLoreHidden { 0.8f, 0.55f, 1.0f, 1.0f };
static constexpr ImVec4 skImplAppLoreSeeded { 0.55f, 0.55f, 0.55f, 1.0f };

// a theme score that fills its bar
static constexpr f32 skImplAppLoreThemeFull = 6.0f;

// most troubled people listed
static constexpr usize skImplAppLoreTroubledMax = 12u;

// returns how people are named in the lore, by their real names
static
auto impl_app_lore_name(csim::App const & app) -> csim::RenderLoreName
{
	return [&app](csim::PersonId const person) -> std::string {
		if (!csim::person_valid(person)) { return "?"; }
		entt::entity const entity = csim::person_entity(person);
		if (entity == entt::null) {
			return std::format("person {}", person.value);
		}
		return impl_app_character_label(app, entity);
	};
}

// selects whoever the person is now, if anyone
static
auto impl_app_lore_select(csim::App & app, csim::PersonId const person) -> void
{
	if (!csim::person_valid(person)) { return; }
	entt::entity const entity = csim::person_entity(person);
	if (entity == entt::null || !app.registry.valid(entity)) { return; }
	app.selected = entity;
}

// returns true if the entry is shown under the lore filters
static
auto impl_app_lore_shown(
	csim::App const & app,
	csim::LoreEntry const & entry,
	csim::RenderLoreName const & name
) -> bool
{
	if (app.lore.romanceOnly && !csim::lore_kind_romantic(entry.kind)) {
		return false;
	}
	if (app.lore.secretsOnly && !entry.secret) { return false; }
	if (!app.lore.seeded && entry.seeded) { return false; }
	if (app.lore.selectedOnly) {
		if (!app.selected) { return false; }
		csim::PersonId const person = (
			csim::character_person(app.registry, *app.selected)
		);
		if (!csim::lore_entry_involves(entry, person)) { return false; }
	}
	std::string_view const search { app.lore.search.data() };
	if (search.empty()) { return true; }
	for (u32 index = 0u; index < entry.actorCount; ++index) {
		if (name(entry.actors[index]).find(search) != std::string::npos) {
			return true;
		}
	}
	return false;
}

// a row of the chronicle, which selects whoever else is in it when clicked
static
auto impl_app_lore_entry_row(
	csim::App & app,
	csim::LoreEntry const & entry,
	csim::RenderLoreName const & name,
	csim::PersonId const viewer,
	usize const index
) -> void
{
	std::string const day = csim::render_lore_day_text(entry.day);
	std::string text = csim::render_lore_entry_text(entry, name);
	bool const victim = (
		entry.secret
		&& csim::person_valid(viewer)
		&& entry.actorCount > 0u
		&& entry.actors[0] != viewer
		&& csim::lore_entry_involves(entry, viewer)
	);
	if (entry.secret) { text += victim ? "  (they don't know)" : "  (secret)"; }
	if (entry.seeded) { text += "  (seeded)"; }
	ImVec4 const color = (
		entry.secret
		? skImplAppLoreHidden
		: entry.seeded
		? skImplAppLoreSeeded
		: ImGui::GetStyleColorVec4(ImGuiCol_Text)
	);
	ImGui::PushID(static_cast<int>(index));
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	std::string const row = std::format("{}  {}", day, text);
	if (ImGui::Selectable(row.c_str())) {
		// -- whoever else is in it, or the first in it
		csim::PersonId pick = entry.actors[0];
		for (u32 actor = 0u; actor < entry.actorCount; ++actor) {
			if (entry.actors[actor] == viewer) { continue; }
			pick = entry.actors[actor];
			break;
		}
		impl_app_lore_select(app, pick);
	}
	ImGui::PopStyleColor();
	ImGui::PopID();
}

// the character's themes, felt and hidden, as bars
static
auto impl_app_lore_themes(
	csim::App const & app,
	entt::entity const character,
	csim::LoreThemes const & themes
) -> void
{
	ImGui::Text(
		"turmoil %.1f felt, %.1f hidden",
		themes.turmoil,
		themes.turmoilHidden
	);

	// -- a past that pulls against its nature
	csim::CharacterPersonality const personality = (
		csim::character_personality_base(app.registry, character)
	);
	using Theme = csim::LoreTheme;
	bool const strays = (
		personality.loyalty >= 70u
		&& themes.score(Theme::Unfaithful).felt > 0.0f
	);
	if (strays) {
		ImGui::TextColored(
			skImplAppLoreTroubled,
			"unfaithful despite loyalty %u",
			personality.loyalty
		);
	}
	bool const scarred = (
		themes.turmoil >= skImplAppLoreThemeFull
		&& personality.forgiveness >= 60u
		&& personality.patience >= 60u
	);
	if (scarred) {
		ImGui::TextColored(
			skImplAppLoreTroubled,
			"a troubled past behind an easy nature"
		);
	}
	if (!ImGui::BeginTable("lore-themes", 3, skImplAppTableFlags)) { return; }
	ImGui::TableSetupColumn("theme");
	ImGui::TableSetupColumn("felt");
	ImGui::TableSetupColumn("hidden");
	ImGui::TableHeadersRow();
	for (u32 index = 0u; index < csim::skLoreThemeCount; ++index) {
		auto const theme = static_cast<Theme>(index);
		csim::LoreThemeScore const & score = themes.score(theme);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		std::string const label { csim::render_lore_theme_text(theme) };
		ImGui::TextUnformatted(label.c_str());
		auto const bar = [&](f32 const value, ImVec4 const color) {
			std::string const shown = std::format("{:.1f}", value);
			ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
			ImGui::ProgressBar(
				std::min(value / skImplAppLoreThemeFull, 1.0f),
				ImVec2(-FLT_MIN, 0.0f),
				shown.c_str()
			);
			ImGui::PopStyleColor();
		};
		ImGui::TableNextColumn();
		bar(
			score.felt,
			csim::lore_theme_troubled(theme)
			? skImplAppLoreTroubled
			: skImplAppLoreGood
		);
		ImGui::TableNextColumn();
		bar(score.hidden, skImplAppLoreHidden);
	}
	ImGui::EndTable();
}

// what the character believes it is to others against what it really is,
//   and what it believes of others' romances against the truth
static
auto impl_app_lore_versions(
	csim::App & app,
	entt::entity const character,
	csim::PersonId const person
) -> void
{
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (!memory) { return; }
	csim::RenderLoreName const name = impl_app_lore_name(app);
	csim::MemoryPersona const self = csim::skMemoryPersonaSelf;
	auto const truth = [&](csim::MemoryPersona const persona) {
		if (persona == self) { return person; }
		entt::entity const entity = memory->personas().data(persona).believed;
		if (entity == entt::null) { return csim::skPersonIdSentinel; }
		return csim::character_person(app.registry, entity);
	};
	auto const believed = [&](
		csim::Bond const & bond
	) -> std::optional<csim::MemoryBondBelief> {
		entt::entity const a = csim::person_entity(bond.a);
		entt::entity const b = csim::person_entity(bond.b);
		auto const persona = [&](entt::entity const who) {
			return (
				who == character
				? std::optional { self }
				: memory->personas().believedPersona(who)
			);
		};
		std::optional<csim::MemoryPersona> const x = persona(a);
		std::optional<csim::MemoryPersona> const y = persona(b);
		if (!x || !y) { return std::nullopt; }
		return memory->bonds().find(*x, *y, bond.kind);
	};

	// -- its own bonds
	if (!ImGui::BeginTable("lore-versions", 4, skImplAppTableFlags)) {
		return;
	}
	ImGui::TableSetupColumn("with");
	ImGui::TableSetupColumn("truly");
	ImGui::TableSetupColumn("believes");
	ImGui::TableSetupColumn("");
	ImGui::TableHeadersRow();
	usize row = 0u;
	auto const line = [&](
		csim::PersonId const other,
		std::string const & truly,
		std::string const & thinks,
		bool const right
	) {
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::PushID(static_cast<int>(row++));
		if (ImGui::Selectable(name(other).c_str())) {
			impl_app_lore_select(app, other);
		}
		ImGui::PopID();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(truly.c_str());
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(thinks.c_str());
		ImGui::TableNextColumn();
		ImGui::TextColored(
			right ? skImplAppLoreGood : skImplAppLoreTroubled,
			right ? "ok" : "wrong"
		);
	};
	for (csim::Bond const & bond : csim::bonds_of(person)) {
		std::optional<csim::MemoryBondBelief> const belief = believed(bond);
		std::string const truly = (
			impl_app_bond_text(bond.kind, bond.stage, bond.peak)
		);
		std::string const thinks = (
			belief
			? impl_app_bond_text(belief->kind, belief->stage, std::nullopt)
			: std::string { "doesn't know" }
		);
		bool const right = belief && belief->stage == bond.stage;
		line(bond.other(person), truly, thinks, right);
	}

	// -- and what it wrongly believes it has
	std::vector<csim::MemoryBondBelief> const own = (
		memory->bonds().beliefsOf(self)
	);
	for (csim::MemoryBondBelief const & belief : own) {
		csim::MemoryPersona const otherPersona = (
			belief.a == self ? belief.b : belief.a
		);
		csim::PersonId const other = truth(otherPersona);
		if (!csim::person_valid(other)) { continue; }
		std::optional<csim::Bond> const bond = (
			csim::bond_find(person, other, belief.kind)
		);
		if (bond) { continue; }
		line(
			other,
			"nothing",
			impl_app_bond_text(belief.kind, belief.stage, std::nullopt),
			false
		);
	}
	ImGui::EndTable();

	// -- what it believes of others' romances
	std::vector<csim::MemoryBondBelief> others {};
	for (csim::MemoryBondBelief const & belief : memory->bonds().beliefs()) {
		bool const own = belief.a == self || belief.b == self;
		bool const romance = belief.kind == csim::BondKind::Romance;
		if (!own && romance) { others.emplace_back(belief); }
	}
	std::string const label = std::format(
		"others' romances it believes in ({})###others",
		others.size()
	);
	if (!ImGui::TreeNode(label.c_str())) { return; }
	for (csim::MemoryBondBelief const & belief : others) {
		csim::PersonId const a = truth(belief.a);
		csim::PersonId const b = truth(belief.b);
		bool const known = csim::person_valid(a) && csim::person_valid(b);
		std::optional<csim::Bond> const bond = (
			known
			? csim::bond_find(a, b, csim::BondKind::Romance)
			: std::nullopt
		);
		bool const right = bond && bond->stage == belief.stage;
		std::string const text = std::format(
			"{} & {}: {}  {}%  ({})",
			known ? name(a) : "?",
			known ? name(b) : "?",
			impl_app_bond_text(belief.kind, belief.stage, std::nullopt),
			belief.confidence,
			bond
			? impl_app_bond_text(bond->kind, bond->stage, bond->peak)
			: std::string { "not true" }
		);
		ImGui::TextColored(
			right ? skImplAppLoreGood : skImplAppLoreTroubled,
			"%s",
			text.c_str()
		);
	}
	ImGui::TreePop();
}

// the character's past: in a line, as themes, its version against the truth,
//   and everything that happened to it
static
auto impl_app_character_lore(
	csim::App & app,
	entt::entity const character
) -> void
{
	csim::PersonId const person = (
		csim::character_person(app.registry, character)
	);
	if (!csim::person_valid(person)) { return; }
	csim::RenderLoreName const name = impl_app_lore_name(app);
	csim::LoreDay const now = csim::lore_day(app.timestamp);
	ImGui::SeparatorText("lore");
	std::string const summary = (
		csim::render_lore_summary_text(person, now, name)
	);
	ImGui::TextWrapped("%s", summary.c_str());
	csim::LoreThemes const themes = csim::lore_themes(person, now);
	if (ImGui::TreeNode("themes")) {
		impl_app_lore_themes(app, character, themes);
		ImGui::TreePop();
	}
	if (ImGui::TreeNode("their version against the truth")) {
		impl_app_lore_versions(app, character, person);
		ImGui::TreePop();
	}
	std::vector<csim::LoreEntry> const entries = csim::lore_entries_of(person);
	std::string const label = (
		std::format("chronicle ({})###chronicle", entries.size())
	);
	if (!ImGui::TreeNode(label.c_str())) { return; }
	ImGui::Checkbox("romance only##lore-own", &app.lore.romanceOnly);
	for (usize index = entries.size(); index > 0u; --index) {
		csim::LoreEntry const & entry = entries[index - 1u];
		if (app.lore.romanceOnly && !csim::lore_kind_romantic(entry.kind)) {
			continue;
		}
		impl_app_lore_entry_row(app, entry, name, person, index);
	}
	ImGui::TreePop();
}

// the whole chronicle: how much of what and when, who has had it worst, and
//   every entry under the filters, newest first
static
auto impl_app_panel_lore(csim::App & app) -> void
{
	if (!ImGui::Begin("Lore")) {
		ImGui::End();
		return;
	}
	srat::slice<csim::LoreEntry const> const entries = csim::lore_entries();
	csim::RenderLoreName const name = impl_app_lore_name(app);
	csim::LoreDay const now = csim::lore_day(app.timestamp);

	// -- how much
	usize seeded = 0u;
	usize secrets = 0u;
	std::array<usize, csim::skLoreKindCount> kinds {};
	for (csim::LoreEntry const & entry : entries) {
		seeded += entry.seeded ? 1u : 0u;
		secrets += entry.secret ? 1u : 0u;
		kinds[static_cast<u32>(entry.kind)] += 1u;
	}
	ImGui::Text(
		"%zu entries, %zu told, %zu seeded, %zu still secret",
		entries.size(),
		entries.size() - seeded,
		seeded,
		secrets
	);
	ImGui::SliderInt("history years", &app.historyYears, 0, 20);
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip(
			"years played out before the world begins, from the next restart"
			"\n0 makes everything up as it is"
		);
	}

	// -- when, by year
	if (!entries.empty()) {
		i64 const first = entries[0].day.value / csim::skLoreDaysPerYear - 1;
		i64 const last = (
			entries[entries.size() - 1u].day.value / csim::skLoreDaysPerYear
		);
		std::vector<f32> years(static_cast<usize>(last - first + 1), 0.0f);
		for (csim::LoreEntry const & entry : entries) {
			if (entry.seeded) { continue; }
			i64 const year = entry.day.value / csim::skLoreDaysPerYear - first;
			years[static_cast<usize>(year)] += 1.0f;
		}
		std::string const overlay = std::format(
			"told per year, Y{} to Y{}",
			first,
			last
		);
		ImGui::PlotHistogram(
			"##lore-years",
			years.data(),
			static_cast<int>(years.size()),
			0,
			overlay.c_str(),
			0.0f,
			FLT_MAX,
			ImVec2(-FLT_MIN, 60.0f)
		);
	}

	// -- of what
	if (ImGui::TreeNode("kinds")) {
		if (ImGui::BeginTable("lore-kinds", 2, skImplAppTableFlags)) {
			for (u32 index = 0u; index < csim::skLoreKindCount; ++index) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				std::string const kind {
					csim::enum_name(static_cast<csim::LoreKind>(index))
				};
				ImGui::TextUnformatted(kind.c_str());
				ImGui::TableNextColumn();
				ImGui::Text("%zu", kinds[index]);
			}
			ImGui::EndTable();
		}
		ImGui::TreePop();
	}

	// -- who has had it worst
	if (ImGui::TreeNode("most troubled")) {
		struct Troubled {
			csim::PersonId person;
			csim::LoreThemes themes;
		};
		std::vector<Troubled> troubled {};
		std::vector<csim::LoreThemes> const all = csim::lore_themes_all(now);
		for (u32 id = 0u; id < all.size(); ++id) {
			csim::LoreThemes const & themes = all[id];
			if (themes.turmoil + themes.turmoilHidden <= 0.0f) { continue; }
			troubled.emplace_back(Troubled { csim::PersonId { id }, themes });
		}
		std::ranges::sort(
			troubled,
			[](Troubled const & a, Troubled const & b) {
				return (
					a.themes.turmoil + a.themes.turmoilHidden
					> b.themes.turmoil + b.themes.turmoilHidden
				);
			}
		);
		if (troubled.size() > skImplAppLoreTroubledMax) {
			troubled.resize(skImplAppLoreTroubledMax);
		}
		if (ImGui::BeginTable("lore-troubled", 3, skImplAppTableFlags)) {
			ImGui::TableSetupColumn("who");
			ImGui::TableSetupColumn("felt");
			ImGui::TableSetupColumn("hidden");
			ImGui::TableHeadersRow();
			for (Troubled const & entry : troubled) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID(static_cast<int>(entry.person.value));
				if (ImGui::Selectable(name(entry.person).c_str())) {
					impl_app_lore_select(app, entry.person);
				}
				if (ImGui::IsItemHovered()) {
					std::string const summary = csim::render_lore_summary_text(
						entry.person,
						now,
						name
					);
					ImGui::SetTooltip("%s", summary.c_str());
				}
				ImGui::PopID();
				ImGui::TableNextColumn();
				ImGui::Text("%.1f", entry.themes.turmoil);
				ImGui::TableNextColumn();
				ImGui::TextColored(
					skImplAppLoreHidden,
					"%.1f",
					entry.themes.turmoilHidden
				);
			}
			ImGui::EndTable();
		}
		ImGui::TreePop();
	}

	// -- every entry under the filters, newest first
	ImGui::SeparatorText("chronicle");
	ImGui::InputText(
		"name",
		app.lore.search.data(),
		app.lore.search.size()
	);
	ImGui::Checkbox("romance only", &app.lore.romanceOnly);
	ImGui::SameLine();
	ImGui::Checkbox("secrets only", &app.lore.secretsOnly);
	ImGui::SameLine();
	ImGui::Checkbox("seeded", &app.lore.seeded);
	ImGui::SameLine();
	ImGui::Checkbox("selected only", &app.lore.selectedOnly);
	std::vector<usize> shown {};
	for (usize index = entries.size(); index > 0u; --index) {
		if (impl_app_lore_shown(app, entries[index - 1u], name)) {
			shown.emplace_back(index - 1u);
		}
	}
	ImGui::Text("%zu shown", shown.size());
	ImGui::BeginChild("lore-entries");
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(shown.size()));
	while (clipper.Step()) {
		for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
			usize const index = shown[static_cast<usize>(row)];
			impl_app_lore_entry_row(
				app,
				entries[index],
				name,
				csim::skPersonIdSentinel,
				index
			);
		}
	}
	ImGui::EndChild();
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
	auto const * const characterName = (
		registry.try_get<csim::CharacterComponentName>(character)
	);
	if (characterName) {
		std::string const text = (
			csim::character_name_text(characterName->value)
		);
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::Text("entity %u", entt::to_integral(character));

	// -- camera
	if (ImGui::Button("go to")) { app.cameraGoTo = character; }
	ImGui::SameLine();
	bool locked = app.cameraLock == character;
	if (ImGui::Checkbox("lock", &locked)) {
		app.cameraLock = locked ? std::optional { character } : std::nullopt;
	}

	// -- forward to its next milestone
	ImGui::SameLine();
	if (app.forwardCharacter) {
		if (ImGui::Button("cancel skip")) { impl_app_forward_stop(app); }
	} else {
		ImGui::BeginDisabled(!locked);
		if (ImGui::Button("skip to next event")) {
			impl_app_forward_milestone(app, character);
		}
		ImGui::EndDisabled();
	}
	bool const finished = (
		!app.forwardCharacter && !app.forwardResult.empty()
	);
	if (finished) { ImGui::TextUnformatted(app.forwardResult.c_str()); }

	ImGui::Text(
		"position %d %d level %d",
		position.value.position.x,
		position.value.position.y,
		csim::zone_level(position.value.zone)
	);

	// -- action
	impl_app_character_action(app, character);

	// -- path
	ImGui::SeparatorText("path");
	ImGui::Text("step %u of %zu", path.cursor, path.steps.size());
	if (!path.steps.empty() && ImGui::TreeNode("steps")) {
		for (usize step = 0u; step < path.steps.size(); ++step) {
			i32v2 const tile = path.steps[step].position;
			ImGui::Text(
				"%s%zu: %d %d",
				step == path.cursor ? "> " : "  ",
				step,
				tile.x,
				tile.y
			);
		}
		ImGui::TreePop();
	}

	// -- movement
	ImGui::SeparatorText("movement");
	ImGui::Text("speed %u", movement.speed);
	ImGui::Text("progress %u", movement.progress);
	ImGui::Text("blocked ticks %u", movement.blockedTicks);
	ImGui::Text(
		"pace %u steps in %u of %u ticks",
		movement.paceSteps, movement.paceTicks, csim::skCharacterPaceWindow
	);
	ImGui::Text(
		"queued %u ticks, went round a line %u of %u times this trip, %u ever",
		movement.queuedTicks, path.reroutes, csim::skCharacterRerouteMax,
		movement.reroutesTotal
	);
	ImGui::Text("ready %s", intent.ready ? "yes" : "no");
	i32v2 const facing = (
		registry.get<csim::CharacterComponentFacing>(character).direction
	);
	ImGui::Text("facing %d, %d", facing.x, facing.y);

	// -- agenda
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	if (agenda) {
		ImGui::SeparatorText("agenda");
		if (agenda->entries().empty()) { ImGui::TextDisabled("empty"); }
		std::optional<u64> shown {};
		for (csim::CharacterAgendaEntry const & entry : agenda->entries()) {
			// -- each day once
			u64 const today = csim::calendar_day_index(app.timestamp);
			u64 const day = std::max(
				csim::calendar_day_index(entry.start),
				today
			);
			if (shown != day) {
				shown = day;
				csim::CalendarDate const date = (
					csim::calendar_date(csim::calendar_day_start(day))
				);
				char const * const when = (
					day == today ? ", today" : day == today + 1u ? ", tomorrow" : ""
				);
				ImGui::TextDisabled(
					"%s the %u.%s",
					csim::calendar_weekday_name(date.weekday),
					date.day + 1u,
					when
				);
			}
			std::string_view const name = csim::zone_region_name(entry.region);
			std::string_view const purpose = csim::enum_name(entry.purpose);
			csim::CalendarDate const start = csim::calendar_date(entry.start);
			csim::CalendarDate const end = csim::calendar_date(entry.end);
			ImGui::Text(
				"%02u:%02u - %02u:%02u  %.*s at %.*s",
				start.hour,
				start.minute,
				end.hour,
				end.minute,
				static_cast<int>(purpose.size()),
				purpose.data(),
				static_cast<int>(name.size()),
				name.data()
			);
		}
	}

	// -- trip
	auto const * const transit = (
		registry.try_get<csim::CharacterComponentTransit>(character)
	);
	if (transit && !transit->rides.empty()) {
		ImGui::SeparatorText("trip");
		if (csim::transit_vehicle_of_zone(position.value.zone)) {
			std::string const vehicle {
				csim::zone_name(position.value.zone)
			};
			ImGui::Text("riding %s", vehicle.c_str());
		} else if (transit->waitingSince) {
			u64 const waited = (
				(app.timestamp - *transit->waitingSince).ticks
				/ csim::skCalendarTicksPerMinute
			);
			ImGui::Text(
				"waiting for %llu min",
				static_cast<unsigned long long>(waited)
			);
		}
		for (csim::TransitRide const & ride : transit->rides) {
			csim::TransitLineCreateInfo const & line = (
				csim::transit_line_info(ride.line)
			);
			ImGui::BulletText(
				"%s to %s",
				line.calls[ride.boardCall].name.c_str(),
				line.calls[ride.alightCall].name.c_str()
			);
		}
	}

	// -- appearance
	auto const * const appearance = (
		registry.try_get<csim::CharacterComponentAppearance>(character)
	);
	if (appearance) {
		ImGui::SeparatorText("appearance");
		csim::CharacterAppearance const & value = appearance->value;
		ImGui::Text("face %04x  voice %04x", value.face, value.voice);
		if (ImGui::TreeNode("traits")) {
			impl_app_traits_list(value.traits);
			ImGui::TreePop();
		}
	}

	// -- faith and team
	auto const * const faith = (
		registry.try_get<csim::CharacterComponentFaith>(character)
	);
	if (faith) {
		std::string const name { csim::faith_name(faith->faith) };
		ImGui::Text("faith: %s", name.c_str());
	}
	auto const * const athlete = (
		registry.try_get<csim::CharacterComponentAthlete>(character)
	);
	if (athlete) {
		ImGui::Text(
			"plays for the %s",
			csim::team_data(athlete->team).name.c_str()
		);
	}

	// -- who it watches
	entt::entity const watched = (
		csim::character_watch_subject(registry, character)
	);
	if (registry.valid(watched)) {
		std::optional<entt::entity> select {};
		ImGui::TextUnformatted("watching");
		ImGui::SameLine();
		impl_app_entity_button(app, watched, select);
		if (select) { app.selected = select; }
	}

	// -- quirks
	auto const * const stalker = (
		registry.try_get<csim::CharacterComponentStalker>(character)
	);
	if (stalker) {
		ImGui::TextColored(ImVec4(0.9f, 0.5f, 1.0f, 1.0f), "stalker");
	}
	if (stalker && registry.valid(stalker->target)) {
		std::optional<entt::entity> select {};
		ImGui::SameLine();
		ImGui::TextUnformatted("of");
		ImGui::SameLine();
		impl_app_entity_button(app, stalker->target, select);
		if (select) { app.selected = select; }
	}

	auto const watches = registry.view<csim::CharacterComponentWatch const>();
	for (auto const [watcher, watch] : watches.each()) {
		if (watch.subject != character) { continue; }
		std::optional<entt::entity> select {};
		ImGui::PushID(static_cast<int>(entt::to_integral(watcher)));
		ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "watched by");
		ImGui::SameLine();
		impl_app_entity_button(app, watcher, select);
		ImGui::PopID();
		if (select) { app.selected = select; }
	}
	for (ImplAppStalking const & stalking : impl_app_stalking(app)) {
		if (stalking.target != character) { continue; }
		std::optional<entt::entity> select {};
		ImGui::PushID(static_cast<int>(entt::to_integral(stalking.stalker)));
		ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "stalked by");
		ImGui::SameLine();
		impl_app_entity_button(app, stalking.stalker, select);
		ImGui::PopID();
		if (select) { app.selected = select; }
	}

	// -- mood
	if (registry.all_of<csim::CharacterComponentMood>(character)) {
		csim::CharacterComfort const comfort = (
			csim::character_comfort(registry, character)
		);
		ImGui::SeparatorText("mood");
		ImGui::TextUnformatted("company, with what is comfortable in green");
		impl_app_range_bar(
			"company-bar",
			csim::character_company(registry, character),
			comfort.low,
			comfort.high
		);
		ImGui::TextUnformatted("happiness");
		u32 const happiness = csim::character_happiness(registry, character);
		std::string const happy = std::format("{}%", happiness);
		ImGui::ProgressBar(
			static_cast<f32>(happiness) / 100.0f,
			ImVec2(-FLT_MIN, 0.0f),
			happy.c_str()
		);
	}

	// -- personality
	if (registry.all_of<csim::CharacterComponentPersonality>(character)) {
		csim::CharacterPersonality const personality = (
			csim::character_personality(registry, character)
		);
		ImGui::SeparatorText("personality");
		ImGui::Text(
			"patience %u  bluntness %u  outspokenness %u",
			personality.patience,
			personality.bluntness,
			personality.outspokenness
		);
		ImGui::Text(
			"tolerance %u  forgiveness %u  allegiance %u",
			personality.tolerance,
			personality.forgiveness,
			personality.allegiance
		);
		ImGui::Text(
			"sociability %u  resistance %u",
			personality.sociability,
			personality.resistance
		);
		ImGui::Text(
			"loyalty %u  romanticism %u",
			personality.loyalty,
			personality.romanticism
		);
		u32 const drunk = csim::character_intoxication(registry, character);
		if (csim::character_hungover(registry, character)) {
			ImGui::TextDisabled("hungover");
		}
		if (drunk > 0u) {
			ImGui::TextColored(
				ImVec4(1.0f, 0.7f, 0.3f, 1.0f),
				"%u%% drunk",
				drunk
			);
		}
	}

	// -- who it really is to others
	csim::PersonId const person = csim::character_person(registry, character);
	if (csim::person_valid(person)) {
		bool const female = csim::person_sex(person) == csim::PersonSex::Female;
		ImGui::SeparatorText("bonds");
		ImGui::Text(
			"person %u, %s",
			person.value,
			female ? "female" : "male"
		);
		if (csim::bond_unfaithful(person)) {
			ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "unfaithful");
		}
		for (csim::Bond const & bond : csim::bonds_of(person)) {
			csim::PersonId const other = bond.other(person);
			bool const child = (
				bond.kind == csim::BondKind::Parent && bond.b == person
			);
			std::string const kind = (
				child
				? std::string { "child of" }
				: impl_app_bond_text(bond.kind, bond.stage, bond.peak)
			);
			entt::entity const entity = csim::person_entity(other);
			std::string const name = (
				entity == entt::null
				? std::format("person {}", other.value)
				: impl_app_character_label(app, entity)
			);
			ImGui::Text("%s %s", kind.c_str(), name.c_str());
		}
	}

	// -- who it can message directly
	auto const * const contacts = (
		registry.try_get<csim::CharacterComponentContacts>(character)
	);
	if (contacts && !contacts->list.empty()) {
		std::string const label = (
			std::format("contacts ({})###contacts", contacts->list.size())
		);
		if (ImGui::TreeNode(label.c_str())) {
			for (csim::CharacterContact const & contact : contacts->list) {
				usize const messages = (
					csim::comms_channel_messages(contact.channel).size()
				);
				std::string const who = (
					impl_app_character_label(app, contact.who)
				);
				ImGui::Text("%s  (%zu messages)", who.c_str(), messages);
			}
			ImGui::TreePop();
		}
	}

	// -- its past
	impl_app_character_lore(app, character);

	// -- job
	auto const * const job = (
		registry.try_get<csim::CharacterComponentJob>(character)
	);
	if (job) {
		ImGui::SeparatorText("job");
		std::string const workplace { csim::workplace_name(job->workplace) };
		std::string const shift = impl_app_shift_text(job->shift);
		ImGui::Text("%s, %s", workplace.c_str(), shift.c_str());
		std::string_view const desks = csim::zone_region_name(job->desks);
		ImGui::Text(
			"desk at %.*s",
			static_cast<int>(desks.size()),
			desks.data()
		);
	}

	// -- household, hunger, activity and what is carried
	auto const * const householdMember = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	if (householdMember) {
		ImGui::SeparatorText("household");
		csim::Household const household = householdMember->household;
		std::string const name { csim::household_name(household) };
		bool const leader = csim::household_leader(household) == character;
		ImGui::Text(
			"%s, food %u%s",
			name.c_str(),
			csim::household_food(household),
			leader ? ", leader today" : ""
		);
		csim::CalendarTimestamp const hungryAt = (
			registry.get<csim::CharacterComponentHunger>(character).hungryAt
		);
		if (hungryAt <= app.timestamp) {
			ImGui::TextUnformatted("hungry");
		} else {
			u64 const minutes = (
				(hungryAt - app.timestamp).ticks / csim::skCalendarTicksPerMinute
			);
			ImGui::Text(
				"hungry in %llu min",
				static_cast<unsigned long long>(minutes)
			);
		}
		auto const & activity = (
			registry.get<csim::CharacterComponentActivity>(character)
		);
		impl_app_text_enum("activity", activity.kind);
		auto const & inventory = (
			registry.get<csim::CharacterComponentInventory>(character)
		);
		for (csim::InventoryItem const & item : inventory.items()) {
			std::string_view const kind = csim::enum_name(item.kind);
			ImGui::Text(
				"carrying %u %.*s",
				item.count,
				static_cast<int>(kind.size()),
				kind.data()
			);
		}
	}

	// -- idle region
	auto const * const idle = (
		registry.try_get<csim::shim::CharacterComponentIdleRegion>(character)
	);
	if (idle) {
		std::string_view const name = csim::zone_region_name(idle->region);
		ImGui::Text(
			"idle region %.*s",
			static_cast<int>(name.size()),
			name.data()
		);
	}

	// -- perception
	auto const * const perception = (
		registry.try_get<csim::CharacterComponentPerception>(character)
	);
	if (perception) {
		ImGui::SeparatorText("sees");
		if (perception->visibleCharacters().empty()) {
			ImGui::TextDisabled("nobody");
		}
		std::optional<entt::entity> select;
		for (entt::entity const other : perception->visibleCharacters()) {
			ImGui::PushID(static_cast<int>(entt::to_integral(other)));
			if (ImGui::SmallButton("select")) { select = other; }
			ImGui::SameLine();
			ImGui::Text("entity %u", entt::to_integral(other));
			ImGui::PopID();
		}
		if (select) { app.selected = select; }
	}

	// -- conversation
	std::optional<entt::entity> select;
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	if (conversation) {
		ImGui::SeparatorText("conversation");
		csim::Conversation const handle = conversation->conversation;
		if (handle.id == 0u) {
			ImGui::TextDisabled("not talking");
		} else {
			ImGui::Text(
				"turn %u, wants %u",
				csim::conversation_turn_count(handle),
				conversation->turnBudget
			);
			csim::CalendarTimestamp const deadline = conversation->placeDeadline;
			u64 const placeLeft = (
				deadline > app.timestamp ? (deadline - app.timestamp).ticks : 0u
			);
			ImGui::Text(
				"place within %llus",
				static_cast<unsigned long long>(placeLeft)
			);
			for (
				entt::entity const participant
				: csim::conversation_participants(handle)
			) {
				if (participant == character) { continue; }
				impl_app_entity_button(app, participant, select);
				ImGui::SameLine();
			}
			ImGui::NewLine();
			impl_app_argument_button(app, character);
		}
	}

	// -- memory
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (memory) {
		impl_app_character_memory(app, *memory, select);
		impl_app_character_reputation(app, character, select);
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

// returns what a message says
static
auto impl_app_comms_message_text(
	csim::CommsMessage const & message
) -> std::string
{
	// -- lap
	csim::CommunicationContent const & content = message.content;
	csim::TransitLine const line = content.lap.line;
	if (content.kind == csim::CommunicationKind::TransitLap) {
		if (!csim::transit_line_valid(line)) { return "tram departing"; }
		return std::format(
			"{} departing, lap takes about {} min",
			csim::transit_line_info(line).name,
			content.lap.time.ticks / csim::skCalendarTicksPerMinute
		);
	}

	// -- police
	bool const police = (
		content.kind == csim::CommunicationKind::PoliceReport
		|| content.kind == csim::CommunicationKind::Radio
	);
	if (police) { return csim::police_message_text(content); }
	bool const records = (
		content.kind == csim::CommunicationKind::RecordsRequest
		|| content.kind == csim::CommunicationKind::RecordsAnswer
	);
	if (records) { return csim::city_hall_message_text(content); }

	// -- order
	if (content.kind == csim::CommunicationKind::Order) {
		if (content.site.id == 0u) { return "order"; }
		return std::format(
			"order, to {}",
			csim::world_site_name(content.site)
		);
	}

	// -- plan
	std::string text { csim::render_speech_text(content.kind) };
	csim::CommunicationPlan const & plan = content.plan;
	if (plan.region.id == 0u || !csim::zone_region_valid(plan.region)) {
		return text;
	}
	csim::CalendarDate const start = csim::calendar_date(plan.start);
	csim::CalendarDate const end = csim::calendar_date(plan.end);
	text += std::format(
		" ({}, {:02}:{:02} to {:02}:{:02})",
		csim::zone_region_name(plan.region),
		start.hour,
		start.minute,
		end.hour,
		end.minute
	);
	return text;
}

// messages shown of a channel, the latest ones
static constexpr usize skImplAppCommsMessages = 100u;

// shows a message under when it was posted, and who from if anyone
static
auto impl_app_comms_message(
	csim::App const & app,
	csim::CommsMessage const & message,
	std::optional<entt::entity> & select
) -> void
{
	std::string const when = impl_app_time_text(message.timestamp);
	std::string const text = impl_app_comms_message_text(message);
	ImGui::TextDisabled("%s", when.c_str());
	ImGui::TextWrapped("%s", text.c_str());
	if (message.sender != entt::null) {
		std::string const name = impl_app_character_label(app, message.sender);
		ImGui::TextUnformatted("from:");
		ImGui::SameLine();
		bool const clicked = ImGui::SmallButton(name.c_str());
		if (clicked && app.registry.valid(message.sender)) {
			select = message.sender;
		}
	}
	ImGui::Spacing();
}

// shows how much everyone uses their phones, and what the selected character
//   is doing on its own
static
auto impl_app_comms_phones(csim::App & app) -> void
{
	if (!ImGui::CollapsingHeader("phones", ImGuiTreeNodeFlags_DefaultOpen)) {
		return;
	}

	// -- everyone
	csim::CharacterPhoneTally total {};
	u32 people = 0u;
	u32 busy = 0u;
	auto const view = app.registry.view<csim::CharacterComponentComms const>();
	for (auto const [character, comms] : view.each()) {
		people += 1u;
		busy += comms.steps.empty() ? 0u : 1u;
		total.sessions += comms.tally.sessions;
		total.reads += comms.tally.reads;
		total.writes += comms.tally.writes;
		total.failures += comms.tally.failures;
		total.interruptions += comms.tally.interruptions;
		total.timeouts += comms.tally.timeouts;
		total.ticks += comms.tally.ticks;
	}
	f64 const hours = (
		static_cast<f64>(app.timestamp.tick)
		/ static_cast<f64>(csim::skCalendarTicksPerHour)
	);
	f64 const perHour = hours > 0.0 ? 1.0 / hours : 0.0;
	f64 const sessions = std::max<f64>(total.sessions, 1.0);
	ImGui::Text("on the phone now: %u of %u", busy, people);
	ImGui::Text(
		"time on the phone: %.1f%%",
		(
			people > 0u && app.timestamp.tick > 0u
			? 100.0 * static_cast<f64>(total.ticks)
				/ (static_cast<f64>(people) * static_cast<f64>(app.timestamp.tick))
			: 0.0
		)
	);
	ImGui::Text(
		"sessions: %u (%.1f an hour), %.1f ticks each",
		total.sessions,
		total.sessions * perHour,
		static_cast<f64>(total.ticks) / sessions
	);
	ImGui::Text(
		"reads: %u (%.1f an hour), writes: %u (%.1f an hour)",
		total.reads,
		total.reads * perHour,
		total.writes,
		total.writes * perHour
	);
	ImGui::Text(
		"interrupted: %u, timed out: %u, failed steps: %u",
		total.interruptions,
		total.timeouts,
		total.failures
	);

	// -- the selected character
	if (!app.selected || !app.registry.valid(*app.selected)) { return; }
	auto const * const comms = (
		app.registry.try_get<csim::CharacterComponentComms>(*app.selected)
	);
	if (!comms) { return; }
	ImGui::SeparatorText("selected");
	std::string const outcome { csim::enum_name(comms->outcome) };
	ImGui::Text(
		"next check at tick %llu, last step: %s",
		static_cast<unsigned long long>(comms->nextCheck.tick),
		outcome.c_str()
	);
	if (comms->steps.empty()) {
		ImGui::TextDisabled("phone away");
		return;
	}
	ImGui::Text(
		"step done at tick %llu, phone away by tick %llu",
		static_cast<unsigned long long>(comms->stepDone.tick),
		static_cast<unsigned long long>(comms->sessionEnd.tick)
	);
	for (csim::CharacterPhoneStep const & step : comms->steps) {
		bool const read = step.kind == csim::CharacterPhoneStepKind::Read;
		std::string const channel {
			csim::comms_channel_valid(step.channel)
			? csim::comms_channel_name(step.channel)
			: std::string_view { "(gone)" }
		};
		std::string const kind { csim::enum_name(step.content.kind) };
		if (read) {
			ImGui::BulletText("read %s", channel.c_str());
		} else {
			ImGui::BulletText("write %s to %s", kind.c_str(), channel.c_str());
		}
	}
}

static
auto impl_app_panel_comms(csim::App & app) -> void
{
	if (!ImGui::Begin("Comms")) {
		ImGui::End();
		return;
	}
	impl_app_comms_phones(app);

	// -- channel filters
	ImGui::Checkbox("Homes", &app.commsShowHomes);
	ImGui::SameLine();
	ImGui::Checkbox("Services", &app.commsShowServices);
	ImGui::SameLine();
	ImGui::Checkbox("DMs", &app.commsShowDirect);
	ImGui::SameLine();
	ImGui::Checkbox("Radio", &app.commsShowRadio);
	auto const shown = [&app](csim::CommsChannel const channel) -> bool {
		switch (csim::comms_channel_kind(channel)) {
			case csim::CommsChannelKind::Home: return app.commsShowHomes;
			case csim::CommsChannelKind::Service: return app.commsShowServices;
			case csim::CommsChannelKind::Direct: return app.commsShowDirect;
			case csim::CommsChannelKind::Radio: return app.commsShowRadio;
		}
		return true;
	};

	// -- channel list
	ImGui::BeginChild(
		"channels",
		ImVec2(140.0f, 0.0f),
		ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX
	);
	for (csim::CommsChannel const channel : csim::comms_channels()) {
		if (!shown(channel)) { continue; }
		std::string const name { csim::comms_channel_name(channel) };
		ImGui::PushID(static_cast<int>(channel.id));
		bool const isSelected = channel.id == app.selectedChannel.id;
		if (ImGui::Selectable(name.c_str(), isSelected)) {
			app.selectedChannel = channel;
		}
		ImGui::PopID();
	}
	ImGui::EndChild();
	ImGui::SameLine();

	// -- selected channel
	ImGui::BeginChild("channel");
	csim::CommsChannel const channel = app.selectedChannel;
	if (channel.id == 0u || !csim::comms_channel_valid(channel)) {
		ImGui::TextDisabled("select a channel");
		ImGui::EndChild();
		ImGui::End();
		return;
	}
	std::optional<entt::entity> select;

	// -- members, if it has any
	srat::slice<entt::entity const> const members = (
		csim::comms_channel_members(channel)
	);
	if (!members.empty()) {
		ImGui::SeparatorText("members");
		ImGui::PushID("members");
		for (usize index = 0u; index < members.size(); ++index) {
			if (index > 0u) { ImGui::SameLine(); }
			impl_app_entity_button(app, members[index], select);
		}
		ImGui::PopID();
	}

	// -- orders a depot taking orders on it has yet to send out
	for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
		if (csim::delivery_depot_info(depot).orders.id != channel.id) {
			continue;
		}
		srat::slice<csim::DeliveryOrder const> const waiting = (
			csim::delivery_orders(depot)
		);
		std::string const heading = (
			std::format("waiting at the depot ({})", waiting.size())
		);
		ImGui::SeparatorText(heading.c_str());
		if (waiting.empty()) { ImGui::TextDisabled("nothing waiting"); }
		for (csim::DeliveryOrder const & order : waiting) {
			std::string const when = impl_app_time_text(order.placed);
			ImGui::BulletText(
				"%s, ordered %s",
				std::string { csim::world_site_name(order.to) }.c_str(),
				when.c_str()
			);
		}
	}

	// -- messages, newest first
	ImGui::SeparatorText("messages");
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(channel)
	);
	if (messages.empty()) { ImGui::TextDisabled("no messages"); }
	usize const oldest = (
		messages.size() - std::min(messages.size(), skImplAppCommsMessages)
	);
	for (usize index = messages.size(); index > oldest; --index) {
		ImGui::PushID(static_cast<int>(index));
		impl_app_comms_message(app, messages[index - 1u], select);
		ImGui::PopID();
	}
	if (select) { app.selected = select; }

	ImGui::EndChild();
	ImGui::End();
}

// returns the leader's planned shopping trip, if any
static
auto impl_app_household_trip(
	csim::App const & app,
	csim::Household const household
) -> std::optional<csim::CharacterAgendaEntry>
{
	entt::entity const leader = csim::household_leader(household);
	if (leader == entt::null || !app.registry.valid(leader)) {
		return std::nullopt;
	}
	auto const * const agenda = (
		app.registry.try_get<csim::CharacterComponentAgenda>(leader)
	);
	if (!agenda) { return std::nullopt; }
	for (csim::CharacterAgendaEntry const & entry : agenda->entries()) {
		if (entry.purpose == csim::CharacterAgendaPurpose::Shop) {
			return entry;
		}
	}
	return std::nullopt;
}

static
auto impl_app_panel_households(csim::App & app) -> void
{
	if (!ImGui::Begin("Households")) {
		ImGui::End();
		return;
	}
	srat::slice<csim::Household const> const live = csim::households();
	ImGui::Text("%zu households", live.size());

	// -- one row per household
	std::optional<entt::entity> select;
	ImGuiTableFlags const flags = skImplAppTableFlags | ImGuiTableFlags_ScrollY;
	if (ImGui::BeginTable("households", 5, flags)) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("household");
		ImGui::TableSetupColumn("food");
		ImGui::TableSetupColumn("leader");
		ImGui::TableSetupColumn("members");
		ImGui::TableSetupColumn("shopping trip");
		ImGui::TableHeadersRow();
		for (csim::Household const household : live) {
			ImGui::TableNextRow();
			ImGui::PushID(static_cast<int>(household.id));

			// -- name and food
			ImGui::TableNextColumn();
			std::string const name { csim::household_name(household) };
			ImGui::TextUnformatted(name.c_str());
			ImGui::TableNextColumn();
			ImGui::Text(
				"%u / %u",
				csim::household_food(household),
				csim::household_food_max(household)
			);

			// -- people
			ImGui::TableNextColumn();
			ImGui::PushID("leader");
			impl_app_entity_button(
				app,
				csim::household_leader(household),
				select
			);
			ImGui::PopID();
			ImGui::TableNextColumn();
			ImGui::PushID("members");
			for (
				entt::entity const member
				: csim::household_members(household)
			) {
				impl_app_entity_button(app, member, select);
				ImGui::SameLine();
			}
			ImGui::NewLine();
			ImGui::PopID();

			// -- planned trip
			ImGui::TableNextColumn();
			std::optional<csim::CharacterAgendaEntry> const trip = (
				impl_app_household_trip(app, household)
			);
			if (trip) {
				csim::CalendarDate const start = csim::calendar_date(trip->start);
				ImGui::Text("%02u:%02u", start.hour, start.minute);
			} else {
				ImGui::TextDisabled("-");
			}

			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

// returns where the character is and what it is up to, in broad terms
static
auto impl_app_whereabouts(
	csim::App const & app,
	entt::entity const character
) -> std::string_view
{
	// -- busy
	auto const * const activity = (
		app.registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const passedOut = (
		activity && activity->kind == csim::CharacterActivityKind::PassedOut
	);
	if (passedOut) { return "passed out"; }
	if (activity && activity->kind == csim::CharacterActivityKind::Sleeping) {
		return "asleep";
	}
	if (activity && activity->kind == csim::CharacterActivityKind::Working) {
		return "working";
	}

	// -- by place
	csim::ZonePosition const position = (
		app.registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (csim::venue_at(position)) { return "at a venue"; }
	std::optional<csim::WorldSite> const site = csim::world_site_at(position);
	if (!site) { return "on the street"; }
	switch (csim::world_site_kind(*site)) {
		case csim::WorldSiteKind::Home: return "at home";
		case csim::WorldSiteKind::Store: return "at a store";
		case csim::WorldSiteKind::Workplace: return "at an office";
		case csim::WorldSiteKind::Meeting: return "at a venue";
		case csim::WorldSiteKind::Vehicle: return "riding";
	}
	return "on the street";
}

// shows where everyone is, and who is at each venue
static
auto impl_app_panel_venues(csim::App & app) -> void
{
	if (!ImGui::Begin("Venues")) {
		ImGui::End();
		return;
	}

	// -- where everyone is
	srat::slice<entt::entity const> const characters = (
		csim::scenario_characters(app.scenario)
	);
	srat::array<std::string_view, 9> const places {{
		"asleep", "passed out", "working", "at home", "at a venue",
		"on the street", "at a store", "at an office", "riding",
	}};
	srat::array<u32, 9> counts {};
	for (entt::entity const character : characters) {
		std::string_view const place = impl_app_whereabouts(app, character);
		for (usize index = 0u; index < places.size(); ++index) {
			counts[index] += places[index] == place ? 1u : 0u;
		}
	}
	for (usize index = 0u; index < places.size(); ++index) {
		std::string const text = (
			std::format(
				"{:>4} {}",
				counts[index],
				places[index]
			)
		);
		ImGui::TextUnformatted(text.c_str());
	}

	// -- venues
	std::optional<entt::entity> select;
	if (!ImGui::BeginTable("venues", 5, skImplAppTableFlags)) {
		ImGui::End();
		return;
	}
	ImGui::TableSetupColumn("venue");
	ImGui::TableSetupColumn("open");
	ImGui::TableSetupColumn("seats booked");
	ImGui::TableSetupColumn("people");
	ImGui::TableSetupColumn("who");
	ImGui::TableHeadersRow();
	csim::CalendarTimestamp const soon = (
		app.timestamp + csim::CalendarDuration { 1u }
	);
	for (csim::Venue const venue : csim::venues()) {
		csim::VenueCreateInfo const & info = csim::venue_info(venue);
		std::string const name { csim::zone_region_name(info.region) };
		std::vector<entt::entity> inside {};
		for (entt::entity const character : characters) {
			csim::ZonePosition const position = (
				app.registry.get<csim::CharacterComponentPosition>(character)
				.value
			);
			if (!csim::zone_region_contains(info.region, position)) { continue; }
			inside.emplace_back(character);
		}

		// -- columns
		ImGui::TableNextRow();
		ImGui::PushID(static_cast<int>(venue.id));
		ImGui::TableNextColumn();
		if (ImGui::SmallButton(name.c_str())) {
			app.cameraGoToPlace = csim::ZonePosition {
				.zone = csim::zone_region_zone(info.region),
				.position = csim::zone_region_bounds(info.region).min,
			};
		}
		ImGui::TableNextColumn();
		bool const open = csim::venue_open(venue, app.timestamp, soon);
		ImGui::TextUnformatted(open ? "open" : "closed");
		ImGui::TableNextColumn();
		u32 const free = csim::venue_seats_free(venue, app.timestamp, soon);
		ImGui::Text("%u / %u", info.seats - free, info.seats);
		ImGui::TableNextColumn();
		ImGui::Text("%zu", inside.size());
		ImGui::TableNextColumn();
		for (usize index = 0u; index < inside.size(); ++index) {
			if (index % 8u != 0u) { ImGui::SameLine(); }
			impl_app_entity_button(app, inside[index], select);
		}
		ImGui::PopID();
	}
	ImGui::EndTable();
	if (select) { app.selected = select; }

	ImGui::End();
}

// shows one victim's thoughts about a crime
static
auto impl_app_crime_investigation(
	csim::App & app,
	entt::entity const character,
	csim::Crime const & crime,
	csim::CrimeInvestigation const & investigation,
	std::optional<entt::entity> & select
) -> void
{
	auto const & memory = (
		app.registry.get<csim::CharacterComponentMemory>(character)
	);
	ImGui::PushID(static_cast<int>(entt::to_integral(character)));
	impl_app_entity_button(app, character, select);
	ImGui::SameLine();
	ImGui::Text(
		"asked %zu, %zu clues",
		investigation.asked.size(),
		investigation.clues.size()
	);
	if (app.registry.valid(investigation.accused)) {
		bool const right = investigation.accused == crime.thief;
		ImGui::SameLine();
		ImGui::TextColored(
			right
			? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
			: ImVec4(1.0f, 0.45f, 0.4f, 1.0f),
			right ? "rightly accuses" : "wrongly accuses"
		);
		ImGui::SameLine();
		ImGui::PushID("accused");
		impl_app_entity_button(app, investigation.accused, select);
		ImGui::PopID();
	}

	// -- what it was told
	for (csim::CrimeClue const & clue : investigation.clues) {
		std::string const text = (
			clue.name
			? csim::character_name_text(*clue.name)
			: csim::render_traits_text(clue.traits)
		);
		ImGui::BulletText(
			"told of %s (%u)",
			text.c_str(),
			clue.weight
		);
	}

	// -- who it suspects
	u32 shown = 0u;
	for (
		csim::CrimeSuspect const & suspect
		: csim::crime_suspects(app.registry, character, investigation)
	) {
		if (shown == 4u) { break; }
		shown += 1u;
		std::string const name = (
			csim::render_memory_persona_text(memory.personas(), suspect.persona)
		);
		bool const right = (
			memory.personas().valid(suspect.persona)
			&& memory.personas().data(suspect.persona).believed == crime.thief
		);
		ImGui::TextColored(
			right
			? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
			: ImVec4(0.8f, 0.8f, 0.8f, 1.0f),
			"   suspects %s: %d",
			name.c_str(),
			suspect.score
		);
	}
	ImGui::PopID();
}

// a button with the character's name, which selects it
static
auto impl_app_character_button(
	csim::App const & app,
	entt::entity const character,
	std::optional<entt::entity> & select
) -> void
{
	ImGui::PushID(static_cast<int>(entt::to_integral(character)));
	std::string const label = impl_app_character_label(app, character);
	if (ImGui::SmallButton(label.c_str())) { select = character; }
	ImGui::PopID();
}

// buttons forwarding to the next step of a crime
static
auto impl_app_crimes_jump(csim::App & app) -> void
{
	ImGui::SeparatorText("jump to next");
	ImGui::Checkbox("only the selected person", &app.crimesSelectedOnly);
	if (app.forwardCrime) {
		ImGui::SameLine();
		if (ImGui::Button("cancel")) { impl_app_forward_stop(app); }
	}
	if (ImGui::Button("any event")) {
		impl_app_forward_crime(app, std::nullopt);
	}

	// -- one for each, a kind per line
	using Step = csim::CrimeStep;
	struct Group { char const * name; Step first; Step last; };
	srat::array<Group, 4> const groups {{
		{ "finding", Step::Tailing, Step::LearnedAddress },
		{ "casing", Step::WatchingHouse, Step::AskedAround },
		{ "robbing", Step::PickedTime, Step::GaveUp },
		{ "fallout", Step::SeenActingOddly, Step::Accused },
	}};
	for (Group const & group : groups) {
		ImGui::TextUnformatted(group.name);
		u8 const last = static_cast<u8>(group.last);
		for (u8 index = static_cast<u8>(group.first); index <= last; ++index) {
			Step const step = static_cast<Step>(index);
			std::string const name { csim::enum_name(step) };
			f32 const width = (
				ImGui::CalcTextSize(name.c_str()).x
				+ ImGui::GetStyle().FramePadding.x * 2.0f
				+ ImGui::GetStyle().ItemSpacing.x
			);
			bool const first = index == static_cast<u8>(group.first);
			if (!first) { ImGui::SameLine(); }
			if (!first && ImGui::GetContentRegionAvail().x < width) {
				ImGui::NewLine();
			}
			if (ImGui::SmallButton(name.c_str())) {
				impl_app_forward_crime(app, step);
			}
		}
	}
}

static
auto impl_app_presence_color(csim::HousePresence const presence) -> ImU32
{
	switch (presence) {
		case csim::HousePresence::Unknown: return IM_COL32(70, 70, 78, 255);
		case csim::HousePresence::Home: return IM_COL32(220, 80, 70, 255);
		case csim::HousePresence::Asleep: return IM_COL32(90, 120, 230, 255);
		case csim::HousePresence::Out: return IM_COL32(80, 190, 100, 255);
	}
	return IM_COL32(70, 70, 78, 255);
}

// shows where a burglar expects everyone in the house to be, hour by hour
static
auto impl_app_house_belief(
	csim::App const & app,
	csim::HouseBelief const & belief,
	std::optional<entt::entity> & select
) -> void
{
	// -- what the colors mean
	srat::array<csim::HousePresence, 4> const kinds {{
		csim::HousePresence::Out,
		csim::HousePresence::Asleep,
		csim::HousePresence::Home,
		csim::HousePresence::Unknown,
	}};
	for (csim::HousePresence const kind : kinds) {
		std::string const name { csim::enum_name(kind) };
		if (kind != kinds[0]) { ImGui::SameLine(); }
		ImGui::PushStyleColor(ImGuiCol_Text, impl_app_presence_color(kind));
		ImGui::TextUnformatted(name.c_str());
		ImGui::PopStyleColor();
	}

	// -- a row for each resident, from this hour on
	u64 const hourTicks = csim::skCalendarTicksPerHour;
	csim::CalendarTimestamp const now = app.timestamp;
	csim::CalendarTimestamp const first { now.tick - now.tick % hourTicks };
	ImDrawList * const drawList = ImGui::GetWindowDrawList();
	ImVec2 const cell { 14.0f, 16.0f };
	for (entt::entity const resident : belief.residents()) {
		impl_app_character_button(app, resident, select);
		ImVec2 const start = ImGui::GetCursorScreenPos();
		for (u32 hour = 0u; hour < 24u; ++hour) {
			csim::CalendarTimestamp const begins = (
				first + csim::calendar_hours(hour)
			);
			csim::CalendarTimestamp const at = (
				hour == 0u ? now : begins + csim::calendar_minutes(15u)
			);
			csim::HouseExpectation const expected = (
				belief.expectedAt(resident, at)
			);
			ImVec2 const min = start + ImVec2(
				static_cast<f32>(hour) * cell.x,
				0.0f
			);
			ImVec2 const max = min + cell - ImVec2(1.0f, 1.0f);
			drawList->AddRectFilled(
				min,
				max,
				impl_app_presence_color(expected.presence)
			);
			if (!ImGui::IsMouseHoveringRect(min, max)) { continue; }
			std::string const presence { csim::enum_name(expected.presence) };
			std::string const source { csim::enum_name(expected.source) };
			u32 const clock = csim::calendar_date(begins).hour;
			if (expected.presence == csim::HousePresence::Unknown) {
				ImGui::SetTooltip("%02u:00 unknown", clock);
				continue;
			}
			ImGui::SetTooltip(
				"%02u:00 %s\n%s, going by %u days",
				clock,
				presence.c_str(),
				source.c_str(),
				expected.days
			);
		}
		ImGui::Dummy(ImVec2(cell.x * 24.0f, cell.y));
	}

	// -- and how it knows
	if (!ImGui::TreeNode("how it knows")) { return; }
	std::vector<csim::HouseSighting> const & all = belief.sightings();
	for (usize index = all.size(); index > 0u; --index) {
		csim::HouseSighting const & sighting = all[index - 1u];
		std::string const name = (
			impl_app_character_label(app, sighting.resident)
		);
		std::string const presence { csim::enum_name(sighting.presence) };
		std::string const source { csim::enum_name(sighting.source) };
		std::string const text = std::format(
			"{} {}, {} to {} ({})",
			name,
			presence,
			impl_app_time_text(sighting.from),
			impl_app_time_text(sighting.to),
			source
		);
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::TreePop();
}

// returns where a step of a plan leads, as text
static
auto impl_app_crime_plan_target(u8 const index) -> std::string
{
	if (index == csim::skCrimePlanDone) { return "done"; }
	if (index == csim::skCrimePlanAbandon) { return "panic"; }
	return std::format("{}", index + 1u);
}

// shows a thief's plan, step by step, with the one under way marked
static
auto impl_app_crime_plan(
	csim::App const & app,
	csim::CharacterComponentBurglar const & burglar
) -> void
{
	csim::CrimePlan const & plan = burglar.plan;
	if (plan.steps.empty()) { return; }
	u32 const confidence = csim::crime_plan_confidence(
		burglar.belief,
		app.timestamp
	);
	ImGui::Text(
		"plan, sure %u of the %u it needs",
		confidence,
		static_cast<u32>(plan.needed)
	);
	for (usize index = 0u; index < plan.steps.size(); ++index) {
		csim::CrimePlanStep const & step = plan.steps[index];
		std::string const kind { csim::enum_name(step.kind) };
		std::string const text = std::format(
			"{} {}. {}, then {}, else {}{}",
			index == plan.current ? ">" : " ",
			index + 1u,
			kind,
			impl_app_crime_plan_target(step.next),
			impl_app_crime_plan_target(step.otherwise),
			step.confidence > 0u
			? std::format(" (when {} sure)", step.confidence)
			: std::string {}
		);
		if (index == plan.current) {
			ImVec4 const current { 1.0f, 0.85f, 0.4f, 1.0f };
			ImGui::TextColored(current, "%s", text.c_str());
			continue;
		}
		ImGui::TextUnformatted(text.c_str());
	}
}

// returns what a kind of crime is called
static
auto impl_app_crime_kind_name(csim::CrimeKind const kind) -> std::string_view
{
	switch (kind) {
		case csim::CrimeKind::Burglary: return "burglary";
		case csim::CrimeKind::Shoplifting: return "shoplifting";
		case csim::CrimeKind::PorchPiracy: return "porch piracy";
	}
	return "?";
}

// every kind of crime, in the order the panel lists them
static constexpr srat::array<csim::CrimeKind, 3> skImplAppCrimeKinds {{
	csim::CrimeKind::Burglary,
	csim::CrimeKind::Shoplifting,
	csim::CrimeKind::PorchPiracy,
}};

// returns whether the crimes panel shows a kind of crime
static
auto impl_app_crime_kind_shown(
	csim::App const & app,
	csim::CrimeKind const kind
) -> bool
{
	return app.crimesShowKind[static_cast<usize>(kind)];
}

// lets the crimes panel show only some kinds of crime
static
auto impl_app_crimes_filter(csim::App & app) -> void
{
	for (csim::CrimeKind const kind : skImplAppCrimeKinds) {
		std::string const name { impl_app_crime_kind_name(kind) };
		if (kind != skImplAppCrimeKinds[0]) { ImGui::SameLine(); }
		ImGui::Checkbox(
			name.c_str(),
			&app.crimesShowKind[static_cast<usize>(kind)]
		);
	}
}

// shows everyone up to something, and all they know
static
auto impl_app_crimes_burglars(
	csim::App const & app,
	std::optional<entt::entity> & select
) -> void
{
	ImGui::SeparatorText("up to something");
	auto const view = (
		app.registry.view<csim::CharacterComponentBurglar const>()
	);
	srat::slice<csim::Crime const> const all = csim::crimes();
	bool any = false;
	for (auto const [character, burglar] : view.each()) {
		if (burglar.stage == csim::BurglarStage::None) { continue; }
		// filtered by kind once its crime is on record
		csim::Crime const * const crime = (
			burglar.crime < all.size() ? &all[burglar.crime] : nullptr
		);
		bool const hidden = (
			crime
			&& crime->thief == character
			&& crime->victim == burglar.target
			&& !impl_app_crime_kind_shown(app, crime->kind)
		);
		if (hidden) { continue; }
		any = true;
		ImGui::PushID(static_cast<int>(entt::to_integral(character)));
		std::string const stage { csim::enum_name(burglar.stage) };
		std::string const title = std::format(
			"{}, {}###burglar",
			impl_app_character_label(app, character),
			stage
		);
		if (!ImGui::TreeNode(title.c_str())) {
			ImGui::PopID();
			continue;
		}
		impl_app_character_button(app, character, select);
		ImGui::SameLine();
		ImGui::TextUnformatted("after");
		ImGui::SameLine();
		impl_app_character_button(app, burglar.target, select);
		ImGui::Text(
			"inclination %d, visits %u, tries %u",
			csim::character_inclination(app.registry, character),
			burglar.visits,
			burglar.tries
		);
		impl_app_crime_plan(app, burglar);
		bool const knows = csim::world_site_valid(burglar.belief.site);
		if (knows) { impl_app_house_belief(app, burglar.belief, select); }
		ImGui::TreePop();
		ImGui::PopID();
	}
	if (!any) { ImGui::TextDisabled("nobody"); }
}

// most steps listed
static constexpr usize skImplAppCrimeStepsMax = 60u;

// lists the latest steps of every crime
static
auto impl_app_crimes_log(
	csim::App const & app,
	std::optional<entt::entity> & select
) -> void
{
	if (!ImGui::CollapsingHeader("log")) { return; }
	srat::slice<csim::CrimeLogEntry const> const log = csim::crime_log();
	usize const shown = std::min(log.size(), skImplAppCrimeStepsMax);
	for (usize offset = 1u; offset <= shown; ++offset) {
		csim::CrimeLogEntry const & entry = log[log.size() - offset];
		ImGui::PushID(static_cast<int>(offset));
		std::string const when = impl_app_time_text(entry.timestamp);
		ImGui::TextDisabled("%s", when.c_str());
		ImGui::SameLine();
		impl_app_character_button(app, entry.who, select);
		ImGui::SameLine();
		ImGui::TextUnformatted(impl_app_crime_step_label(entry.step));
		if (app.registry.valid(entry.about)) {
			ImGui::SameLine();
			impl_app_character_button(app, entry.about, select);
		}
		ImGui::PopID();
	}
}

// returns how the thief is said to go about a kind of crime
static
auto impl_app_crime_kind_verb(csim::CrimeKind const kind) -> std::string_view
{
	switch (kind) {
		case csim::CrimeKind::Burglary: return "robs";
		case csim::CrimeKind::Shoplifting: return "steals from a store, for";
		case csim::CrimeKind::PorchPiracy: return "takes a parcel left for";
	}
	return "?";
}

// shows every crime as it really happened, next to what people make of it
static
auto impl_app_panel_crimes(csim::App & app) -> void
{
	if (!ImGui::Begin("Crimes")) {
		ImGui::End();
		return;
	}
	std::optional<entt::entity> select {};
	impl_app_crimes_jump(app);
	impl_app_crimes_filter(app);
	impl_app_crimes_burglars(app, select);
	impl_app_crimes_log(app, select);
	ImGui::SeparatorText("cases");

	// -- a crime on demand
	bool const able = (
		app.selected
		&& app.registry.valid(*app.selected)
		&& app.registry.all_of<
			csim::CharacterComponentBurglar,
			csim::CharacterComponentMemory,
			csim::CharacterComponentHousehold
		>(*app.selected)
	);
	ImGui::BeginDisabled(!able);
	if (ImGui::Button("have the selected rob who they like least") && able) {
		entt::entity const victim = (
			csim::crime_victim_pick(app.registry, *app.selected)
		);
		auto const * const home = (
			app.registry.valid(victim)
			? app.registry.try_get<csim::CharacterComponentHousehold>(victim)
			: nullptr
		);
		if (home) {
			csim::character_inclination_shift(app.registry, *app.selected, 100);
			(void)csim::crime_plan(
				app.registry,
				*app.selected,
				victim,
				csim::household_home(home->household),
				app.timestamp
			);
		}
	}
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip("gives them the address, and no scruples");
	}
	ImGui::EndDisabled();

	// -- how many of each kind, and how many came off
	srat::slice<csim::Crime const> const all = csim::crimes();
	for (csim::CrimeKind const kind : skImplAppCrimeKinds) {
		if (!impl_app_crime_kind_shown(app, kind)) { continue; }
		u32 count = 0u;
		u32 done = 0u;
		for (csim::Crime const & crime : all) {
			if (crime.kind != kind) { continue; }
			count += 1u;
			done += crime.status == csim::CrimeStatus::Done ? 1u : 0u;
		}
		ImGui::Text(
			"%s: %u, %u done",
			impl_app_crime_kind_name(kind).data(),
			count,
			done
		);
	}

	// -- latest first
	if (all.empty()) { ImGui::TextDisabled("nothing yet"); }
	for (usize index = all.size(); index > 0u; --index) {
		csim::Crime const & crime = all[index - 1u];
		if (!impl_app_crime_kind_shown(app, crime.kind)) { continue; }
		ImGui::PushID(static_cast<int>(index));
		std::string_view const status = csim::enum_name(crime.status);
		std::string const title = std::format(
			"{}, {}, {}###crime",
			impl_app_crime_kind_name(crime.kind),
			status,
			impl_app_time_text(crime.planned)
		);
		bool const open = ImGui::CollapsingHeader(title.c_str());
		if (!open || !app.registry.valid(crime.thief)) {
			ImGui::PopID();
			continue;
		}

		// -- the truth
		ImGui::PushID("truth");
		impl_app_entity_button(app, crime.thief, select);
		ImGui::SameLine();
		auto const & burglar = (
			app.registry.get<csim::CharacterComponentBurglar>(crime.thief)
		);
		bool const active = (
			burglar.stage != csim::BurglarStage::None
			&& burglar.crime + 1u == index
		);
		std::string const stage { csim::enum_name(burglar.stage) };
		ImGui::Text(
			"%s %s",
			active ? stage.c_str() : "",
			impl_app_crime_kind_verb(crime.kind).data()
		);
		ImGui::SameLine();
		ImGui::PushID("victim");
		impl_app_entity_button(app, crime.victim, select);
		ImGui::PopID();
		ImGui::PopID();
		if (active && burglar.stage == csim::BurglarStage::Set) {
			std::string const when = impl_app_time_text(burglar.slot);
			ImGui::Text("plans to at %s", when.c_str());
		}
		if (app.registry.valid(crime.caughtBy)) {
			ImGui::TextUnformatted("caught by");
			ImGui::SameLine();
			ImGui::PushID("caught");
			impl_app_entity_button(app, crime.caughtBy, select);
			ImGui::PopID();
		}

		// -- who saw anything
		std::string const witnesses = "witnesses###witnesses";
		if (ImGui::TreeNode(witnesses.c_str())) {
			auto const view = (
				app.registry.view<csim::CharacterComponentWitness const>()
			);
			for (auto const [character, witness] : view.each()) {
				for (csim::CrimeNotice const & notice : witness.notices) {
					if (notice.crime + 1u != index) { continue; }
					ImGui::PushID(static_cast<int>(entt::to_integral(character)));
					ImGui::PushID(
						static_cast<int>(entt::to_integral(notice.entity))
					);
					impl_app_entity_button(app, character, select);
					ImGui::SameLine();
					std::string const text = std::format(
						"saw {} {}{}",
						(
							notice.name
							? csim::character_name_text(*notice.name)
							: csim::render_traits_text(notice.traits)
						),
						notice.inside ? "inside" : "nearby",
						notice.entity == crime.thief ? " (the thief)" : ""
					);
					ImGui::TextUnformatted(text.c_str());
					ImGui::PopID();
					ImGui::PopID();
				}
			}
			ImGui::TreePop();
		}

		// -- and what the victims make of it
		auto const victims = (
			app.registry.view<csim::CharacterComponentInvestigation const>()
		);
		for (auto const [character, component] : victims.each()) {
			for (
				csim::CrimeInvestigation const & investigation
				: component.cases
			) {
				if (investigation.crime + 1u != index) { continue; }
				impl_app_crime_investigation(
					app,
					character,
					crime,
					investigation,
					select
				);
			}
		}
		ImGui::PopID();
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

// lists everyone who is after someone else
static
auto impl_app_panel_stalking(csim::App & app) -> void
{
	if (!ImGui::Begin("Stalking")) {
		ImGui::End();
		return;
	}
	std::vector<ImplAppStalking> all = impl_app_stalking(app);
	if (all.empty()) { ImGui::TextDisabled("nobody is after anyone"); }

	// -- those at it right now first
	std::ranges::stable_sort(
		all,
		std::greater {},
		[](ImplAppStalking const & stalking) {
			return stalking.following ? 2 : stalking.lurking ? 1 : 0;
		}
	);
	std::optional<entt::entity> select {};
	if (
		!all.empty()
		&& ImGui::BeginTable("stalking", 5, skImplAppTableFlags)
	) {
		ImGui::TableSetupColumn("who");
		ImGui::TableSetupColumn("after");
		ImGui::TableSetupColumn("why");
		ImGui::TableSetupColumn("doing");
		ImGui::TableSetupColumn("since");
		ImGui::TableHeadersRow();
		for (ImplAppStalking const & stalking : all) {
			ImGui::TableNextRow();
			ImGui::PushID(static_cast<int>(entt::to_integral(stalking.stalker)));
			ImGui::PushID(stalking.cult ? "cult" : "quirk");
			ImGui::TableNextColumn();
			impl_app_entity_button(app, stalking.stalker, select);
			ImGui::TableNextColumn();
			ImGui::PushID("target");
			impl_app_entity_button(app, stalking.target, select);
			ImGui::PopID();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(stalking.cult ? "cult" : "stalker");
			ImGui::TableNextColumn();
			if (stalking.following) {
				ImGui::TextColored(
					ImVec4(1.0f, 0.5f, 0.4f, 1.0f),
					"following them"
				);
			} else if (stalking.lurking) {
				ImGui::TextColored(
					ImVec4(1.0f, 0.8f, 0.4f, 1.0f),
					"going where they might be"
				);
			} else {
				ImGui::TextDisabled("nothing right now");
			}
			ImGui::TableNextColumn();
			std::string const since = impl_app_time_text(stalking.since);
			ImGui::TextUnformatted(since.c_str());
			ImGui::PopID();
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

// draws one member, what it thinks of its cult and who it is after
static
auto impl_app_cult_member(
	csim::App & app,
	entt::entity const character,
	std::optional<entt::entity> & select
) -> void
{
	auto const & member = (
		app.registry.get<csim::CharacterComponentCult>(character)
	);
	ImGui::TableNextRow();
	ImGui::PushID(static_cast<int>(entt::to_integral(character)));
	ImGui::TableNextColumn();
	impl_app_entity_button(app, character, select);
	ImGui::TableNextColumn();
	ImGui::Text("%u", member.rank);
	ImGui::TableNextColumn();
	ImGui::Text("%u", member.devotion);

	// -- who it is after, and whether it is following them
	ImGui::TableNextColumn();
	if (app.registry.valid(member.target)) {
		ImGui::PushID("target");
		impl_app_entity_button(app, member.target, select);
		ImGui::PopID();
		bool const following = (
			csim::character_following(app.registry, character)
		);
		bool const ready = csim::character_cult_ready(
			app.registry,
			character,
			member.target
		);
		ImGui::SameLine();
		if (following) { ImGui::TextUnformatted("following"); }
		if (!following && ready) { ImGui::TextUnformatted("about to ask"); }
		if (!following && !ready) { ImGui::TextUnformatted("befriending"); }
	}

	// -- what it knows
	ImGui::TableNextColumn();
	ImGui::Text("%zu", member.fellows.size());
	ImGui::TableNextColumn();
	ImGui::Text("%zu", member.rivals.size());
	ImGui::TableNextColumn();
	if (!member.meeting) {
		ImGui::TextDisabled("doesn't know");
	} else if (member.attends) {
		ImGui::TextUnformatted(*member.attends ? "going" : "not going");
	} else {
		ImGui::TextUnformatted("knows");
	}
	ImGui::PopID();
}

// shows every cult, its members, and what happened lately
static
auto impl_app_panel_cults(csim::App & app) -> void
{
	if (!ImGui::Begin("Cults")) {
		ImGui::End();
		return;
	}
	if (csim::cults().empty()) { ImGui::TextDisabled("none"); }
	std::optional<entt::entity> select {};
	for (csim::Cult const cult : csim::cults()) {
		csim::CultData const & data = csim::cult_data(cult);
		ImGui::PushID(static_cast<int>(cult.id));
		std::string const title = std::format(
			"{}, of {} ({})###cult",
			data.name,
			csim::faith_name(data.faith),
			data.members.size()
		);
		bool const open = ImGui::CollapsingHeader(
			title.c_str(),
			ImGuiTreeNodeFlags_DefaultOpen
		);
		if (!open) {
			ImGui::PopID();
			continue;
		}
		csim::CalendarDate const meets = (
			csim::calendar_date(data.meeting.start)
		);
		std::string const church { csim::zone_region_name(data.church) };
		ImGui::Text(
			"meets at the %s, %s the %u. at %02u:%02u",
			church.c_str(),
			csim::calendar_weekday_name(meets.weekday),
			meets.day + 1u,
			meets.hour,
			meets.minute
		);
		ImGui::TextUnformatted("led by");
		ImGui::SameLine();
		impl_app_entity_button(app, data.leader, select);

		// -- members
		if (ImGui::BeginTable("members", 7, skImplAppTableFlags)) {
			ImGui::TableSetupColumn("member");
			ImGui::TableSetupColumn("rank");
			ImGui::TableSetupColumn("devotion");
			ImGui::TableSetupColumn("after");
			ImGui::TableSetupColumn("fellows known");
			ImGui::TableSetupColumn("rivals known");
			ImGui::TableSetupColumn("meeting");
			ImGui::TableHeadersRow();
			for (entt::entity const character : data.members) {
				impl_app_cult_member(app, character, select);
			}
			ImGui::EndTable();
		}

		// -- what happened, latest first
		if (ImGui::TreeNode("news")) {
			for (usize index = data.news.size(); index > 0u; --index) {
				csim::CultNews const & news = data.news[index - 1u];
				ImGui::PushID(static_cast<int>(index));
				std::string const time = impl_app_time_text(news.timestamp);
				ImGui::TextUnformatted(time.c_str());
				ImGui::SameLine();
				impl_app_entity_button(app, news.member, select);
				ImGui::SameLine();
				ImGui::TextUnformatted(news.text.c_str());
				if (app.registry.valid(news.other)) {
					ImGui::SameLine();
					ImGui::PushID("other");
					impl_app_entity_button(app, news.other, select);
					ImGui::PopID();
				}
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

// shows the last things the selected character heard, against what was said
static
auto impl_app_panel_hearing(csim::App & app) -> void
{
	if (!ImGui::Begin("Hearing")) {
		ImGui::End();
		return;
	}
	auto const * const hearing = (
		app.selected && app.registry.valid(*app.selected)
		? app.registry.try_get<csim::CharacterComponentHearing>(*app.selected)
		: nullptr
	);
	if (hearing == nullptr) {
		ImGui::TextDisabled("click a character to see what it hears");
		ImGui::End();
		return;
	}
	if (hearing->entries.empty()) { ImGui::TextDisabled("nothing yet"); }

	// -- newest first
	std::optional<entt::entity> select;
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = hearing->entries.size(); index > 0u; --index) {
		csim::CharacterHearingEntry const & entry = hearing->entries[index - 1u];
		if (entry.speech >= log.size()) { continue; }
		csim::SpeechAction const & action = log[entry.speech];
		bool const clear = (
			entry.clarity == csim::CharacterHearingClarity::Clear
		);
		bool const muffled = (
			entry.clarity == csim::CharacterHearingClarity::Muffled
		);

		// -- when, and who
		ImGui::PushID(static_cast<int>(entry.speech));
		std::string const when = impl_app_time_text(action.timestamp);
		std::string const who = impl_app_character_label(app, action.speaker);
		ImGui::TextDisabled("%s", when.c_str());
		ImGui::SameLine();
		bool const clicked = ImGui::SmallButton(who.c_str());
		if (clicked && app.registry.valid(action.speaker)) {
			select = action.speaker;
		}

		// -- what it heard
		std::string const said = impl_app_speech_line_text(action.content);
		std::string const heard = (
			muffled
			? std::string { "a muffled sound" }
			: clear
			? said
			: impl_app_speech_line_text(
				csim::character_hearing_distort(
					action.content,
					*app.selected,
					entry.speech
				)
			)
		);
		ImGui::TextColored(
			impl_app_clarity_color(entry.clarity),
			"%s",
			heard.c_str()
		);

		// -- and what was really said
		if (heard != said) { ImGui::TextDisabled("really: %s", said.c_str()); }
		ImGui::Spacing();
		ImGui::PopID();
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

// shows the next matches, and how each team is doing
static
auto impl_app_panel_matches(csim::App & app) -> void
{
	if (!ImGui::Begin("Matches")) {
		ImGui::End();
		return;
	}
	std::vector<csim::Team> teams = csim::teams();
	if (teams.empty()) {
		ImGui::TextDisabled("no teams here");
		ImGui::End();
		return;
	}

	// -- next matches
	u64 const today = csim::calendar_day_index(app.timestamp);
	ImGui::SeparatorText("next matches");
	u32 row = 0u;
	std::vector<csim::Match> coming {};
	for (u64 day = today; day < today + csim::skCalendarDaysPerWeek; ++day) {
		for (csim::Match const & match : csim::matches_on_day(day)) {
			if (match.end > app.timestamp) { coming.emplace_back(match); }
		}
	}
	for (csim::Match const & match : coming) {
		csim::CalendarDate const starts = csim::calendar_date(match.start);
		std::string const text = (
			std::format(
				"{} {:02}:{:02}  {} against {}",
				csim::calendar_weekday_name(starts.weekday),
				starts.hour,
				starts.minute,
				csim::team_data(match.home).name,
				csim::team_data(match.away).name
			)
		);
		ImGui::PushID(static_cast<int>(row));
		row += 1u;
		if (ImGui::SmallButton("go to")) {
			app.cameraGoToPlace = csim::ZonePosition {
				.zone = csim::zone_region_zone(match.field.pitch),
				.position = csim::zone_region_bounds(match.field.pitch).min,
			};
		}
		ImGui::SameLine();
		ImGui::TextUnformatted(text.c_str());
		ImGui::PopID();
	}

	// -- how many love and hate each
	std::unordered_map<u64, u32> fans {};
	std::unordered_map<u64, u32> haters {};
	auto const view = app.registry.view<csim::CharacterComponentMemory const>();
	for (auto const [character, memory] : view.each()) {
		for (csim::MemoryTie const & tie : memory.ties().ties()) {
			bool const own = (
				tie.from == csim::skMemoryPersonaSelf
				&& tie.to.kind == csim::MemorySubjectKind::Team
			);
			if (!own) { continue; }
			if (tie.strength >= 15) { fans[tie.to.id] += 1u; }
			if (tie.strength <= -15) { haters[tie.to.id] += 1u; }
		}
	}

	// -- teams, best first
	std::ranges::stable_sort(
		teams,
		std::greater {},
		[](csim::Team const team) { return csim::team_data(team).wins; }
	);
	ImGui::SeparatorText("teams");
	for (csim::Team const team : teams) {
		csim::TeamData const & data = csim::team_data(team);
		std::string const text = (
			std::format(
				"{}  {} won, {} lost, {} fans, {} haters",
				data.name,
				data.wins,
				data.losses,
				fans[team.id],
				haters[team.id]
			)
		);
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::End();
}

// shows every line, and who rides its vehicles
// returns what a courier is doing, in a few words
static
auto impl_app_courier_stage_text(
	csim::CourierStage const stage
) -> std::string_view
{
	switch (stage) {
		case csim::CourierStage::Idle: return "at the depot";
		case csim::CourierStage::ToVan: return "walking out to the van";
		case csim::CourierStage::Driving: return "driving";
		case csim::CourierStage::ToDoor: return "walking to a door";
		case csim::CourierStage::ToVanBack: return "walking back to the van";
	}
	return "?";
}

// lists every parcel depot with its orders and vans, and parcels left lying
static
auto impl_app_transit_deliveries(
	csim::App & app,
	std::optional<entt::entity> & select
) -> void
{
	ImGui::SeparatorText("deliveries");
	if (csim::delivery_depots().empty()) {
		ImGui::TextDisabled("no parcel depot here");
		return;
	}
	csim::DeliveryStats const stats = csim::delivery_stats();
	ImGui::Text(
		"%llu ordered, %llu handed over, %llu left outside, %llu taken back",
		static_cast<unsigned long long>(stats.ordered),
		static_cast<unsigned long long>(stats.handed),
		static_cast<unsigned long long>(stats.left),
		static_cast<unsigned long long>(stats.returned)
	);

	// -- depots, and each van's courier
	csim::Zone const streets = csim::delivery_streets_zone();
	for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
		csim::DeliveryDepotCreateInfo const & info = (
			csim::delivery_depot_info(depot)
		);
		std::string const header = std::format(
			"{}  {} orders waiting###depot{}",
			info.name,
			csim::delivery_orders(depot).size(),
			depot.id
		);
		if (!ImGui::TreeNodeEx(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
			continue;
		}
		if (ImGui::SmallButton("go to depot")) {
			app.cameraGoToPlace = csim::ZonePosition {
				.zone = streets,
				.position = info.garage.at,
			};
		}
		for (csim::Vehicle const van : csim::delivery_depot_vans(depot)) {
			csim::VehicleData const & data = csim::vehicle_data(van);
			ImGui::PushID(static_cast<int>(van.id));
			if (ImGui::SmallButton(data.info.name.c_str())) {
				app.cameraGoToPlace = csim::ZonePosition {
					.zone = streets,
					.position = csim::delivery_van_position(van),
				};
			}
			ImGui::SameLine();
			entt::entity const driver = csim::delivery_van_driver(van);
			auto const * const courier = (
				app.registry.valid(driver)
				? app.registry.try_get<csim::CharacterComponentCourier>(driver)
				: nullptr
			);
			if (!courier) {
				ImGui::TextDisabled("in the garage");
				ImGui::PopID();
				continue;
			}
			impl_app_entity_button(app, driver, select);
			ImGui::SameLine();
			ImGui::Text(
				"%s, %zu stops left",
				impl_app_courier_stage_text(courier->stage).data(),
				courier->orders.size()
			);
			ImGui::PopID();
		}
		ImGui::TreePop();
	}

	// -- parcels nobody took in yet
	srat::slice<csim::Parcel const> const lying = csim::parcels();
	std::string const header = std::format(
		"{} parcels left outside###parcels",
		lying.size()
	);
	if (!ImGui::TreeNode(header.c_str())) { return; }
	for (csim::Parcel const parcel : lying) {
		csim::ParcelData const & data = csim::parcel_data(parcel);
		ImGui::PushID(static_cast<int>(parcel.id));
		if (ImGui::SmallButton("go to")) { app.cameraGoToPlace = data.tile; }
		ImGui::SameLine();
		ImGui::Text(
			"for %s, since %s",
			std::string { csim::world_site_name(data.to) }.c_str(),
			impl_app_time_text(data.placed).c_str()
		);
		ImGui::PopID();
	}
	ImGui::TreePop();
}

static
auto impl_app_panel_transit(csim::App & app) -> void
{
	if (!ImGui::Begin("Transit")) {
		ImGui::End();
		return;
	}
	std::optional<entt::entity> select;
	impl_app_transit_deliveries(app, select);
	if (csim::transit_lines().empty()) {
		ImGui::TextDisabled("no transit here");
		if (select) { app.selected = select; }
		ImGui::End();
		return;
	}
	ImGui::SeparatorText("lines");

	// -- how it is doing
	csim::CharactersTransitStats const stats = csim::characters_transit_stats();
	ImGui::Text(
		"%llu rides, %llu gave up waiting, %llu found it full",
		static_cast<unsigned long long>(stats.boarded),
		static_cast<unsigned long long>(stats.gaveUp),
		static_cast<unsigned long long>(stats.leftBehind)
	);

	// -- everyone riding, by zone, and how many wait for each line
	std::unordered_map<u64, std::vector<entt::entity>> riders {};
	std::unordered_map<u64, u32> waiting {};
	auto const view = app.registry.view<
		csim::CharacterComponentTransit const,
		csim::CharacterComponentPosition const
	>();
	for (auto const [character, transit, position] : view.each()) {
		if (csim::transit_vehicle_of_zone(position.value.zone)) {
			riders[position.value.zone.id].emplace_back(character);
		}
		if (transit.waitingSince && !transit.rides.empty()) {
			waiting[transit.rides.front().line.id] += 1u;
		}
	}

	// -- lines
	for (csim::TransitLine const line : csim::transit_lines()) {
		csim::TransitLineCreateInfo const & info = csim::transit_line_info(line);
		csim::TransitLineStatus const status = csim::transit_line_status(line);
		std::string const header = std::format(
			"{}  {} of {} out, wants {}, lap {} min, {} waiting###{}",
			info.name,
			status.running,
			info.vehicleCount,
			status.wanted,
			status.lap.ticks / csim::skCalendarTicksPerMinute,
			waiting[line.id],
			line.id
		);
		if (!ImGui::TreeNode(header.c_str())) { continue; }

		// -- vehicles
		for (
			csim::TransitVehicle const vehicle
			: csim::transit_line_vehicles(line)
		) {
			csim::TransitVehicleData const & data = (
				csim::transit_vehicle_data(vehicle)
			);
			csim::VehicleData const & moving = csim::vehicle_data(data.vehicle);
			std::vector<entt::entity> const & aboard = riders[moving.inside.id];
			std::string const name { csim::zone_name(moving.inside) };
			ImGui::PushID(name.c_str());
			if (ImGui::SmallButton(name.c_str())) {
				app.cameraGoToPlace = csim::ZonePosition {
					.zone = info.zone,
					.position = (
						csim::transit_line_car_position(line, moving.cursor, 0u)
					),
				};
			}
			ImGui::SameLine();
			if (app.registry.valid(data.driver)) {
				ImGui::PushID("driver");
				impl_app_entity_button(app, data.driver, select);
				ImGui::PopID();
				ImGui::SameLine();
				ImGui::TextUnformatted("drives,");
			} else if (csim::transit_line_service(line).depot) {
				ImGui::TextDisabled("no driver,");
			}
			ImGui::SameLine();
			bool const homeward = data.nextCall >= info.calls.size();
			if (data.parked) {
				ImGui::TextDisabled("in the depot");
			} else {
				ImGui::Text(
					"%zu / %u, %s %s",
					aboard.size(),
					info.seats,
					data.call ? "at" : "to",
					homeward ? "depot" : info.calls[data.nextCall].name.c_str()
				);
			}
			for (usize index = 0u; index < aboard.size(); ++index) {
				if (index % 8u != 0u) { ImGui::SameLine(); }
				impl_app_entity_button(app, aboard[index], select);
			}
			ImGui::PopID();
		}
		ImGui::TreePop();
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

static
auto impl_app_panel_conversations(csim::App & app) -> void
{
	if (!ImGui::Begin("Conversations")) {
		ImGui::End();
		return;
	}

	srat::slice<csim::Conversation const> const active = (
		csim::conversations_active()
	);
	ImGui::Text("%zu active", active.size());

	// -- one row per conversation
	std::optional<entt::entity> select;
	if (ImGui::BeginTable("conversations", 6, skImplAppTableFlags)) {
		ImGui::TableSetupColumn("kind");
		ImGui::TableSetupColumn("participants");
		ImGui::TableSetupColumn("footprint");
		ImGui::TableSetupColumn("speaker");
		ImGui::TableSetupColumn("turns");
		ImGui::TableSetupColumn("next turn");
		ImGui::TableHeadersRow();

		for (csim::Conversation const conversation : active) {
			ImGui::TableNextRow();
			ImGui::PushID(static_cast<int>(conversation.id));

			// -- columns
			ImGui::TableNextColumn();
			csim::ConversationKind const kind = (
				csim::conversation_kind(conversation)
			);
			std::string const kindName { csim::enum_name(kind) };
			if (kind == csim::ConversationKind::Argument) {
				ImGui::TextColored(
					ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
					"%s",
					kindName.c_str()
				);
			} else {
				ImGui::TextUnformatted(kindName.c_str());
			}
			ImGui::TableNextColumn();
			ImGui::PushID("participants");
			for (
				entt::entity const participant
				: csim::conversation_participants(conversation)
			) {
				impl_app_entity_button(app, participant, select);
				ImGui::SameLine();
			}
			ImGui::PopID();
			ImGui::TableNextColumn();
			i32bbox2 const bounds = (
				csim::conversation_footprint(conversation).bounds
			);
			ImGui::Text(
				"%d, %d - %d, %d",
				bounds.min.x,
				bounds.min.y,
				bounds.max.x,
				bounds.max.y
			);
			ImGui::TableNextColumn();
			ImGui::PushID("speaker");
			impl_app_entity_button(
				app,
				csim::conversation_turn_speaker(conversation),
				select
			);
			ImGui::PopID();
			ImGui::TableNextColumn();
			ImGui::Text("%u", csim::conversation_turn_count(conversation));
			ImGui::TableNextColumn();
			csim::CalendarTimestamp const due = (
				csim::conversation_turn_due(conversation)
			);
			u64 const waiting = (
				due > app.timestamp ? (due - app.timestamp).ticks : 0u
			);
			ImGui::Text("%llus", static_cast<unsigned long long>(waiting));

			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

// counts someone who knows of an event, and everyone below them in the rumor
//   tree, as shown
static
auto impl_app_rumor_hide(
	std::vector<ImplAppRumor> const & rumors,
	std::vector<bool> & shown,
	usize const index
) -> void
{
	shown[index] = true;
	for (usize other = 0u; other < rumors.size(); ++other) {
		std::vector<entt::entity> const & tellers = rumors[other].tellers;
		if (shown[other] || tellers.empty()) { continue; }
		if (tellers.front() != rumors[index].character) { continue; }
		impl_app_rumor_hide(rumors, shown, other);
	}
}

// a tree node for someone who knows of an event, holding everyone they were
//   the first to tell, red when they got it wrong
static
auto impl_app_rumor_node(
	csim::App & app,
	std::vector<ImplAppRumor> const & rumors,
	std::vector<bool> & shown,
	usize const index,
	std::optional<entt::entity> & select
) -> void
{
	// -- header
	ImplAppRumor const & rumor = rumors[index];
	shown[index] = true;
	auto const & memory = (
		app.registry.get<csim::CharacterComponentMemory>(rumor.character)
	);
	std::string header = (
		std::format(
			"{} {} {}: {}  {}%",
			impl_app_character_label(app, rumor.character),
			rumor.tellers.empty() ? "saw" : "heard",
			impl_app_time_text(rumor.timestamp),
			csim::render_memory_claim_text(rumor.claim, memory.personas()),
			rumor.confidence
		)
	);

	// -- others who told it too
	for (usize other = 1u; other < rumor.tellers.size(); ++other) {
		header += other == 1u ? ", also from " : " and ";
		header += impl_app_character_label(app, rumor.tellers[other]);
	}

	// -- everyone they told first
	std::vector<usize> listeners {};
	for (usize other = 0u; other < rumors.size(); ++other) {
		std::vector<entt::entity> const & tellers = rumors[other].tellers;
		if (shown[other] || tellers.empty()) { continue; }
		if (tellers.front() == rumor.character) { listeners.emplace_back(other); }
	}

	// -- node
	ImGui::PushID(static_cast<int>(index));
	impl_app_entity_button(app, rumor.character, select);
	ImGui::SameLine();
	ImVec4 const known = (
		rumor.tellers.empty()
		? ImVec4(0.5f, 1.0f, 0.6f, 1.0f)
		: ImVec4(1.0f, 0.9f, 0.4f, 1.0f)
	);
	ImGui::PushStyleColor(
		ImGuiCol_Text,
		rumor.mistaken ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f) : known
	);
	bool const open = (
		ImGui::TreeNodeEx(
			"rumor",
			ImGuiTreeNodeFlags_DefaultOpen
				| (listeners.empty() ? ImGuiTreeNodeFlags_Leaf : 0),
			"%s",
			header.c_str()
		)
	);
	ImGui::PopStyleColor();
	for (usize const listener : listeners) {
		if (shown[listener]) { continue; }
		// closed branches still count as shown
		if (open) {
			impl_app_rumor_node(app, rumors, shown, listener, select);
		} else {
			impl_app_rumor_hide(rumors, shown, listener);
		}
	}
	if (open) { ImGui::TreePop(); }
	ImGui::PopID();
}

// shows what really happened in the selected event, and how word of it spread
static
auto impl_app_event_detail(
	csim::App & app,
	std::optional<entt::entity> & select
) -> void
{
	csim::MemoryEvent const event = app.selectedEvent;
	if (event.id == 0u || !csim::memory_event_valid(event)) {
		ImGui::TextDisabled("select an event");
		return;
	}

	// -- what really happened
	csim::MemoryEventCreateInfo const & info = csim::memory_event_info(event);
	std::string const truth = (
		csim::render_memory_event_text(
			app.registry,
			event
		)
	);
	std::string const when = (
		std::format(
			"{}{}",
			impl_app_time_text(info.timestamp),
			impl_app_site_text(csim::world_site_at(info.place))
		)
	);
	ImGui::TextWrapped("%s", truth.c_str());
	ImGui::TextUnformatted(when.c_str());
	ImGui::PushID("actors");
	for (u32 actor = 0u; actor < info.actorCount; ++actor) {
		if (actor > 0u) { ImGui::SameLine(); }
		ImGui::PushID(static_cast<int>(actor));
		impl_app_entity_button(app, info.actors[actor], select);
		ImGui::PopID();
	}
	ImGui::PopID();
	if (ImGui::Button("go to place")) { app.cameraGoToPlace = info.place; }

	// -- how it spread, from those who saw it
	ImGui::SeparatorText("rumor");
	ImGui::PushID("rumor");
	std::vector<ImplAppRumor> const rumors = impl_app_event_rumors(app, event);
	if (rumors.empty()) { ImGui::TextDisabled("nobody knows"); }
	std::vector<bool> shown(rumors.size(), false);
	for (usize index = 0u; index < rumors.size(); ++index) {
		if (!rumors[index].tellers.empty()) { continue; }
		impl_app_rumor_node(app, rumors, shown, index, select);
	}

	// -- from those who have forgotten it since
	bool const orphans = std::ranges::find(shown, false) != shown.end();
	if (orphans) { ImGui::SeparatorText("from someone who forgot"); }
	for (usize index = 0u; index < rumors.size(); ++index) {
		if (shown[index]) { continue; }
		impl_app_rumor_node(app, rumors, shown, index, select);
	}
	ImGui::PopID();
}

// how many know of an event
struct ImplAppEventCounts {
	u32 saw;
	u32 heard;
	u32 mistaken;
};

// returns how many know of each event, by event id
static
auto impl_app_event_counts(
	csim::App const & app
) -> std::unordered_map<u64, ImplAppEventCounts>
{
	std::unordered_map<u64, ImplAppEventCounts> counts {};
	auto const view = app.registry.view<csim::CharacterComponentMemory const>();
	for (auto const [character, memory] : view.each()) {
		// -- counts, with who gets it wrong
		auto const count = [&](
			csim::MemoryEvent const event,
			csim::MemoryClaim const & claim,
			bool const saw
		) {
			if (!csim::memory_event_valid(event)) { return; }
			bool const mistaken = (
				csim::render_memory_claim_mistaken(
					app.registry,
					claim,
					memory.personas(),
					character,
					csim::memory_event_info(event)
				)
			);
			ImplAppEventCounts & counted = counts[event.id];
			counted.saw += saw ? 1u : 0u;
			counted.heard += saw ? 0u : 1u;
			counted.mistaken += mistaken ? 1u : 0u;
		};
		std::vector<csim::MemoryEvent> seen {};
		for (csim::MemoryEpisode const & episode : memory.episodes()) {
			count(episode.event, episode.claim, true);
			seen.emplace_back(episode.event);
		}

		// -- hearsay, the first account of each
		for (csim::MemoryHearsay const & hearsay : memory.hearsay()) {
			if (std::ranges::contains(seen, hearsay.event)) { continue; }
			count(hearsay.event, hearsay.claim, false);
			seen.emplace_back(hearsay.event);
		}
	}
	return counts;
}

// a row of the events table, which selects the event
static
auto impl_app_event_row(
	csim::App & app,
	csim::MemoryEvent const event,
	ImplAppEventCounts const count
) -> void
{
	csim::MemoryEventCreateInfo const & info = csim::memory_event_info(event);
	std::string const when = impl_app_time_text(info.timestamp);
	std::string const what = (
		std::format(
			"{}{}",
			csim::render_memory_event_text(app.registry, event),
			impl_app_site_text(csim::world_site_at(info.place))
		)
	);
	ImGui::TableNextRow();
	ImGui::PushID(static_cast<int>(event.id));

	// -- columns
	ImGui::TableNextColumn();
	bool const clicked = (
		ImGui::Selectable(
			when.c_str(),
			event == app.selectedEvent,
			ImGuiSelectableFlags_SpanAllColumns
		)
	);
	if (clicked) { app.selectedEvent = event; }
	ImGui::TableNextColumn();
	ImGui::TextUnformatted(what.c_str());
	ImGui::TableNextColumn();
	ImGui::Text("%u", count.saw);
	ImGui::TableNextColumn();
	ImGui::Text("%u", count.heard);
	ImGui::TableNextColumn();
	if (count.mistaken > 0u) {
		ImGui::TextColored(
			ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
			"%u",
			count.mistaken
		);
	} else {
		ImGui::TextUnformatted("0");
	}
	ImGui::PopID();
}

// lists everything that really happened, against how it is remembered
static
auto impl_app_panel_events(csim::App & app) -> void
{
	if (!ImGui::Begin("Events")) {
		ImGui::End();
		return;
	}
	std::optional<entt::entity> select;
	srat::slice<csim::MemoryEvent const> const events = csim::memory_events();
	ImGui::Text("%zu events", events.size());

	// -- one row per event, newest first
	ImGuiTableFlags const flags = (
		skImplAppTableFlags | ImGuiTableFlags_ScrollY
	);
	f32 const listHeight = ImGui::GetContentRegionAvail().y * 0.5f;
	ImVec2 const listSize { 0.0f, listHeight };
	if (ImGui::BeginTable("events", 5, flags, listSize)) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("when");
		ImGui::TableSetupColumn("what");
		ImGui::TableSetupColumn("saw");
		ImGui::TableSetupColumn("heard");
		ImGui::TableSetupColumn("wrong");
		ImGui::TableHeadersRow();
		std::unordered_map<u64, ImplAppEventCounts> const counts = (
			impl_app_event_counts(app)
		);
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(events.size()));
		while (clipper.Step()) {
			for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
				usize const index = events.size() - 1u - static_cast<usize>(row);
				csim::MemoryEvent const event = events[index];
				auto const found = counts.find(event.id);
				ImplAppEventCounts const count = (
					found == counts.end() ? ImplAppEventCounts {} : found->second
				);
				impl_app_event_row(app, event, count);
			}
		}
		ImGui::EndTable();
	}

	// -- selected event
	ImGui::BeginChild("event");
	impl_app_event_detail(app, select);
	ImGui::EndChild();
	if (select) { app.selected = select; }

	ImGui::End();
}

static
auto impl_app_panel_speech(csim::App & app) -> void
{
	if (!ImGui::Begin("Speech")) {
		ImGui::End();
		return;
	}

	// -- filter
	ImGui::Checkbox("selected character only", &app.speechSelectedOnly);
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	ImGui::Text("%zu actions", log.size());

	// -- rows that pass the filter, newest first
	std::vector<u32> rows;
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		bool const involvesSelected = (
			app.selected
			&& (action.speaker == *app.selected
				|| action.addressee == *app.selected)
		);
		if (app.speechSelectedOnly && !involvesSelected) { continue; }
		rows.emplace_back(static_cast<u32>(index - 1u));
	}

	// -- table
	std::optional<entt::entity> select;
	ImGuiTableFlags const flags = (
		skImplAppTableFlags | ImGuiTableFlags_ScrollY
	);
	if (ImGui::BeginTable("speech", 5, flags)) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("time");
		ImGui::TableSetupColumn("speaker");
		ImGui::TableSetupColumn("action");
		ImGui::TableSetupColumn("to");
		ImGui::TableSetupColumn("at");
		ImGui::TableHeadersRow();

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(rows.size()));
		while (clipper.Step()) {
			for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
				csim::SpeechAction const & action = (
					log[rows[static_cast<usize>(row)]]
				);
				csim::CalendarDate const date = (
					csim::calendar_date(action.timestamp)
				);
				std::string_view const kind = csim::enum_name(action.content.kind);
				ImGui::TableNextRow();
				ImGui::PushID(row);

				// -- columns
				ImGui::TableNextColumn();
				ImGui::Text(
					"%02u:%02u:%02u",
					date.hour,
					date.minute,
					date.second
				);
				ImGui::TableNextColumn();
				impl_app_entity_button(app, action.speaker, select);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(kind.data(), kind.data() + kind.size());
				if (action.content.kind == csim::CommunicationKind::Gossip) {
					std::string const told = (
						csim::render_memory_report_text(action.content.report)
					);
					ImGui::SameLine();
					ImGui::TextUnformatted(told.c_str());
				}
				bool const question = (
					action.content.kind == csim::CommunicationKind::Question
					|| action.content.kind == csim::CommunicationKind::Answer
					|| action.content.kind == csim::CommunicationKind::Account
				);
				if (question) {
					std::string const said = (
						csim::render_memory_question_text(action.content)
					);
					ImGui::SameLine();
					ImGui::TextUnformatted(said.c_str());
				}
				if (action.content.kind == csim::CommunicationKind::Opinion) {
					std::string const thinks = (
						csim::render_memory_opinion_text(
							action.content.report,
							action.content.opinion
						)
					);
					ImGui::SameLine();
					ImGui::TextUnformatted(thinks.c_str());
				}
				ImGui::TableNextColumn();
				impl_app_entity_button(app, action.addressee, select);
				ImGui::TableNextColumn();
				ImGui::Text(
					"%d %d",
					action.position.position.x,
					action.position.position.y
				);

				ImGui::PopID();
			}
		}
		ImGui::EndTable();
	}
	if (select) { app.selected = select; }

	ImGui::End();
}

// pauses with space, and picks a speed with the number keys
static
auto impl_app_keys(csim::App & app) -> void
{
	if (ImGui::GetIO().WantTextInput) { return; }

	// -- pause, which also stops forwarding
	if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
		app.paused = app.forwardTarget ? true : !app.paused;
		impl_app_forward_stop(app);
	}

	// -- speed, which also runs
	srat::array<ImGuiKey, 4> const keys {{
		ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4,
	}};
	for (usize index = 0u; index < keys.size(); ++index) {
		if (!ImGui::IsKeyPressed(keys[index], false)) { continue; }
		app.speedIndex = index;
		app.paused = false;
		impl_app_forward_stop(app);
	}
}

// -----------------------------------------------------------------------------
// -- frame
// -----------------------------------------------------------------------------

// how far above the feet labels float, in meters
static constexpr f32 skImplAppPlayHeadLift = 2.0f;

// returns who the viewer is talking to, with tint 1, and who they are watching
//   or following, with tint 2
static
auto impl_app_viewer_focus(
	csim::App const & app,
	entt::entity const viewer
) -> std::vector<std::pair<entt::entity, u8>>
{
	std::vector<std::pair<entt::entity, u8>> focus;
	auto const add = [&](entt::entity const other, u8 const tint) -> void {
		if (other == entt::null || other == viewer) { return; }
		if (!app.registry.valid(other)) { return; }
		for (auto const & entry : focus) {
			if (entry.first == other) { return; }
		}
		focus.emplace_back(other, tint);
	};
	auto const * const conversation = (
		app.registry.try_get<csim::CharacterComponentConversation>(viewer)
	);
	if (conversation != nullptr && conversation->conversation.id != 0u) {
		for (
			entt::entity const other
			: csim::conversation_participants(conversation->conversation)
		) {
			add(other, 1u);
		}
	}
	auto const * const watch = (
		app.registry.try_get<csim::CharacterComponentWatch>(viewer)
	);
	if (watch != nullptr) { add(watch->subject, 2u); }
	auto const * const follow = (
		app.registry.try_get<csim::CharacterComponentFollow>(viewer)
	);
	if (follow != nullptr) { add(follow->target, 2u); }
	return focus;
}

// returns what the viewer is doing, and meaning to do
static
auto impl_app_viewer_status(
	csim::App const & app,
	entt::entity const viewer
) -> std::string
{
	// every action on the one line, the main one first
	std::string doing = csim::render_character_actions_text(
		app.registry, viewer
	);
	std::ranges::replace(doing, '\n', ' ');
	std::string const plan = impl_app_action_summary(app, viewer);
	if (doing.empty()) { return plan; }
	return std::format("{}  |  {}", doing, plan);
}

// returns what the viewer is saying right now, empty when quiet
static
auto impl_app_viewer_say(
	csim::App const & app,
	entt::entity const viewer
) -> std::string
{
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > skImplAppSpeechLongestTicks) { break; }
		if (age > action.duration.ticks || action.speaker != viewer) {
			continue;
		}
		return impl_app_speech_line_text(action.content);
	}
	return {};
}

// returns the speech and bubbles floating over characters in the viewport
static
auto impl_app_play_labels(
	csim::App const & app,
	std::optional<entt::entity> const viewer,
	std::optional<entt::entity> const focused
) -> std::vector<csim::ViewportLabel>
{
	std::vector<csim::ViewportLabel> labels;
	// a viewer only hears what reached them, and sees who they can see
	auto const * const hearing = (
		viewer
		? app.registry.try_get<csim::CharacterComponentHearing>(*viewer)
		: nullptr
	);
	auto const * const perception = (
		viewer
		? app.registry.try_get<csim::CharacterComponentPerception>(*viewer)
		: nullptr
	);
	// from above, only those on the viewed floor, which a viewer's own eyes
	//   and ears decide for itself
	auto const elsewhere = [&](entt::entity const character) -> bool {
		if (viewer) { return false; }
		i32 const level = csim::zone_level(
			app.registry.get<csim::CharacterComponentPosition>(character)
				.value.zone
		);
		return level != app.viewLevel;
	};
	auto const unseen = [&](entt::entity const character) -> bool {
		if (elsewhere(character)) { return true; }
		if (!viewer) { return false; }
		if (character == *viewer) { return true; }
		return perception == nullptr || !perception->sees(character);
	};
	f32 const head = skImplAppPlayHeadLift;
	f32 const size = csim::skTileSizeMeters;
	std::vector<std::pair<entt::entity, u8>> const focus = (
		focused ? impl_app_viewer_focus(app, *focused)
		: std::vector<std::pair<entt::entity, u8>> {}
	);
	auto const tintOf = [&](entt::entity const character) -> u8 {
		for (auto const & entry : focus) {
			if (entry.first == character) { return entry.second; }
		}
		return 0u;
	};

	// -- lines still being said
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	std::vector<entt::entity> said;
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = app.timestamp.tick - action.timestamp.tick;
		if (age > skImplAppSpeechLongestTicks) { break; }
		if (age > action.duration.ticks) { continue; }
		bool const noise = (
			action.content.kind == csim::CommunicationKind::Greet
			|| action.content.kind == csim::CommunicationKind::MakeWay
		);
		if (noise) { continue; }
		if (std::ranges::contains(said, action.speaker)) { continue; }

		// -- as heard by the viewer, in what they make of it
		std::string text = impl_app_speech_line_text(action.content);
		if (viewer && action.speaker != *viewer) {
			std::optional<csim::CharacterHearingEntry> heard;
			if (hearing != nullptr) {
				for (auto const & entry : hearing->entries) {
					if (entry.speech == index - 1u) { heard = entry; }
				}
			}
			if (!heard) { continue; }
			text = impl_app_heard_text(*viewer, *heard);
		}
		said.emplace_back(action.speaker);
		if (!app.registry.valid(action.speaker)) { continue; }
		if (elsewhere(action.speaker)) { continue; }
		csim::ViewportActor const actor = csim::play_actor_compose(
			app.registry, action.speaker, app.tickFraction
		);
		labels.push_back(
			csim::ViewportLabel {
				.position = actor.position,
				.lift = head,
				.text = std::move(text),
				.radius = 0.0f,
				.alpha = 1.0f,
				.tint = tintOf(action.speaker),
			}
		);
	}

	// -- what anyone is up to, under their feet
	auto const activities = (
		app.registry.view<csim::CharacterComponentActivity const>()
	);
	for (auto const [character, activity] : activities.each()) {
		if (unseen(character)) { continue; }
		std::string text = csim::render_character_actions_text(
			app.registry, character
		);
		if (text.empty()) { continue; }
		csim::ViewportActor const actor = csim::play_actor_compose(
			app.registry, character, app.tickFraction
		);
		labels.push_back(
			csim::ViewportLabel {
				.position = actor.position,
				.lift = 0.0f,
				.text = std::move(text),
				.radius = 0.0f,
				.alpha = 1.0f,
				.below = true,
				.tint = tintOf(character),
			}
		);
	}

	// -- bubbles rising from anyone who had too much to drink
	f32 const time = (
		static_cast<f32>(app.timestamp.tick % 1000u) + app.tickFraction
	) / skImplAppBubbleRise;
	auto const view = (
		app.registry.view<csim::CharacterComponentIntoxication const>()
	);
	for (auto const [character, intoxication] : view.each()) {
		if (unseen(character)) { continue; }
		u32 const count = intoxication.level / 10u / skImplAppBubbleDrunk;
		if (count == 0u) { continue; }
		csim::ViewportActor const actor = csim::play_actor_compose(
			app.registry, character, app.tickFraction
		);
		for (u32 bubble = 0u; bubble < count; ++bubble) {
			f32 const offset = static_cast<f32>(bubble) / static_cast<f32>(count);
			f32 const phase = time + offset;
			f32 const rise = phase - std::floor(phase);
			f32 const sway = std::sin(phase * 5.0f) * 0.15f;
			f32 const side = (bubble % 2u == 0u) ? 0.15f : -0.15f;
			f32v3 position = actor.position;
			position.x += (side + sway) * size;
			labels.push_back(
				csim::ViewportLabel {
					.position = position,
					.lift = head + rise * 0.9f * size,
					.text = {},
					.radius = (0.06f + 0.08f * rise) * size,
					.alpha = 1.0f - rise,
				}
			);
		}
	}
	return labels;
}

// the viewport's graphics options
static
auto impl_app_panel_graphics(csim::App & app) -> void
{
	if (app.viewport == nullptr) { return; }
	if (!ImGui::Begin("Graphics")) {
		ImGui::End();
		return;
	}
	bool fog = csim::viewport_fog(*app.viewport);
	if (ImGui::Checkbox("Fog", &fog)) {
		csim::viewport_fog_set(*app.viewport, fog);
	}

	// -- 1 sample is no multisampling, up to what the GPU supports
	i32 const samples = csim::viewport_samples(*app.viewport);
	i32 const samplesMax = csim::viewport_samples_max(*app.viewport);
	std::string const current = (
		samples > 1 ? std::format("{}x", samples) : std::string("Off")
	);
	if (ImGui::BeginCombo("MSAA", current.c_str())) {
		for (i32 option = 1; option <= samplesMax && option <= 8; option *= 2) {
			std::string const text = (
				option > 1 ? std::format("{}x", option) : std::string("Off")
			);
			if (ImGui::Selectable(text.c_str(), option == samples)) {
				csim::viewport_samples_set(*app.viewport, option);
			}
		}
		ImGui::EndCombo();
	}

	// -- sun shadows
	csim::ViewportShadow shadow = csim::viewport_shadow(*app.viewport);
	ImGui::Checkbox("Shadows", &shadow.enabled);
	if (shadow.enabled) {
		std::string const sizeText = std::format("{}", shadow.size);
		if (ImGui::BeginCombo("Shadow resolution", sizeText.c_str())) {
			for (i32 option = 512; option <= 4096; option *= 2) {
				std::string const text = std::format("{}", option);
				if (ImGui::Selectable(text.c_str(), option == shadow.size)) {
					shadow.size = option;
				}
			}
			ImGui::EndCombo();
		}
		static constexpr char const * skSoftNames[] = {
			"Hard", "8 taps", "16 taps"
		};
		if (ImGui::BeginCombo("Shadow filter", skSoftNames[shadow.soft])) {
			for (i32 option = 0; option < 3; option += 1) {
				bool const chosen = option == shadow.soft;
				if (ImGui::Selectable(skSoftNames[option], chosen)) {
					shadow.soft = option;
				}
			}
			ImGui::EndCombo();
		}
		if (shadow.soft > 0) {
			ImGui::SliderFloat(
				"Shadow softness", &shadow.radius, 0.5f, 6.0f, "%.1f texels"
			);
		}
		ImGui::SliderFloat(
			"Shadow bias", &shadow.bias, 0.0002f, 0.01f, "%.4f",
			ImGuiSliderFlags_Logarithmic
		);
	}
	csim::viewport_shadow_set(*app.viewport, shadow);

	// -- wet ground
	f32 wet = csim::viewport_wet(*app.viewport);
	if (ImGui::SliderFloat("Wet ground", &wet, 0.0f, 1.0f, "%.2f")) {
		csim::viewport_wet_set(*app.viewport, wet);
	}
	ImGui::End();
}

// lists the people the one looking through the first person view can see, and
//   what they know of each
static
auto impl_app_panel_in_view(csim::App & app) -> void
{
	ImGui::SetNextWindowBgAlpha(0.7f);
	if (!ImGui::Begin("In view")) {
		ImGui::End();
		return;
	}
	entt::entity const viewer = *app.cameraLock;
	auto const * const perception = (
		app.registry.try_get<csim::CharacterComponentPerception>(viewer)
	);
	auto const * const memory = (
		app.registry.try_get<csim::CharacterComponentMemory>(viewer)
	);
	if (perception == nullptr || perception->visibleCharacters().empty()) {
		ImGui::TextDisabled("nobody in sight");
	}
	std::optional<entt::entity> select;
	if (perception != nullptr && memory != nullptr) {
		for (entt::entity const seen : perception->visibleCharacters()) {
			std::optional<csim::MemoryPersona> const persona = (
				memory->personas().believedPersona(seen)
			);
			ImGui::PushID(static_cast<int>(entt::to_integral(seen)));
			if (persona) {
				impl_app_memory_persona_node(app, *memory, *persona, select);
			}
			else {
				ImGui::TextDisabled("someone not known yet");
			}
			ImGui::PopID();
		}
	}
	if (select) { app.selected = select; }
	ImGui::End();
}

// shows the world in the isometric viewport
static
auto impl_app_panel_play(csim::App & app) -> void
{
	impl_app_camera_resolve(app);
	if (app.viewport == nullptr) { return; }

	// -- the buildings only change along with the zones
	u64 const version = csim::zones_version();
	if (version != app.viewportZonesVersion || !app.viewportZonesSet) {
		std::vector<csim::Zone> const zones = (
			csim::scenario_zones(app.scenario)
		);
		std::vector<csim::ViewportBox> const boxes = (
			csim::play_boxes_compose({ zones.data(), zones.size() })
		);
		csim::viewport_scene_set(
			*app.viewport, { boxes.data(), boxes.size() }
		);
		app.viewportZonesVersion = version;
		app.viewportZonesSet = true;
	}

	csim::viewport_level_height_set(*app.viewport, csim::skPlayLevelHeight);
	u64 const tickOfDay = app.timestamp.tick % csim::skCalendarTicksPerDay;
	f32 dayFraction = static_cast<f32>(tickOfDay) / static_cast<f32>(
		csim::skCalendarTicksPerDay
	);

	// -- debug hooks to render a still image and quit, for checking the look
	char const * const dumpPath = std::getenv("CSIM_VIEWPORT_DUMP");
	if (dumpPath != nullptr) {
		char const * const time = std::getenv("CSIM_VIEWPORT_TIME");
		if (time != nullptr) { dayFraction = std::strtof(time, nullptr); }
		char const * const level = std::getenv("CSIM_VIEWPORT_LEVEL");
		if (level != nullptr) {
			app.viewLevel = static_cast<i32>(std::strtol(level, nullptr, 10));
		}
		if (std::getenv("CSIM_VIEWPORT_FIRST") != nullptr) {
			auto const walkers = app.registry.view<
				csim::CharacterComponentMovement
			>();
			if (!app.cameraLock && walkers.begin() != walkers.end()) {
				app.cameraLock = *walkers.begin();
			}
		}
		// -- through the numbered cctv camera, at lunch when shops are busy
		char const * const cctvIndex = std::getenv("CSIM_VIEWPORT_CCTV");
		srat::slice<csim::Camera const> const cameras = csim::cameras();
		if (cctvIndex != nullptr && !app.computers.camera && !cameras.empty()) {
			u64 const lunch = csim::calendar_timestamp_at(0u, 12u, 30u).tick;
			if (app.timestamp.tick < lunch) {
				impl_app_step(
					app,
					static_cast<u32>(lunch - app.timestamp.tick)
				);
			}
			// a number, or busy for the one with the most people in view
			usize index = std::strtoul(cctvIndex, nullptr, 10) % cameras.size();
			if (std::string_view { cctvIndex } == "busy") {
				usize most = 0u;
				u64 const now = impl_app_cctv_now(app);
				for (usize each = 0u; each < cameras.size(); ++each) {
					usize const count = (
						csim::footage_frame(cameras[each], { now }).size()
					);
					if (count > most) {
						most = count;
						index = each;
					}
				}
			}
			impl_app_cctv_open(app, cameras[index]);
		}
		app.viewportDumpFrames += 1u;
		if (app.viewportDumpFrames == 60u) {
			csim::viewport_capture_request(
				*app.viewport, dumpPath,
				std::getenv("CSIM_VIEWPORT_FIRST") != nullptr
					|| cctvIndex != nullptr
			);
		}
		if (csim::viewport_capture_done(*app.viewport)) { std::exit(0); }
	}
	csim::viewport_time_set(*app.viewport, dayFraction);

	bool const watching = (
		app.cameraLock && app.registry.valid(*app.cameraLock)
		&& csim::viewport_first_active(*app.viewport)
	);
	// the isometric view follows whoever is selected, or else watched
	std::optional<entt::entity> focused;
	if (watching) { focused = app.cameraLock; }
	else if (app.selected && app.registry.valid(*app.selected)) {
		focused = app.selected;
	}
	std::vector<csim::ViewportHighlight> highlights;
	std::string status;
	std::string say;
	if (focused) {
		for (auto const & entry : impl_app_viewer_focus(app, *focused)) {
			highlights.push_back({
				static_cast<u32>(entry.first), entry.second
			});
		}
		status = impl_app_viewer_status(app, *focused);
		say = impl_app_viewer_say(app, *focused);
	}
	csim::viewport_highlights_set(
		*app.viewport, { highlights.data(), highlights.size() }
	);
	csim::viewport_status_set(*app.viewport, status, say);

	// -- characters move every frame
	std::vector<csim::ViewportActor> const actors = (
		csim::play_actors_compose(app.registry, app.tickFraction)
	);
	csim::viewport_actors_set(
		*app.viewport, { actors.data(), actors.size() }
	);
	std::vector<csim::ViewportBody> const bodies = (
		csim::play_bodies_compose(app.tickFraction)
	);
	csim::viewport_bodies_set(
		*app.viewport, { bodies.data(), bodies.size() }
	);
	std::vector<csim::ViewportLabel> const labels = (
		impl_app_play_labels(app, std::nullopt, focused)
	);
	csim::viewport_labels_set(
		*app.viewport, { labels.data(), labels.size() }
	);
	std::vector<csim::ViewportLabel> labelsFirst;
	if (watching) {
		labelsFirst = impl_app_play_labels(app, app.cameraLock, focused);
	}
	csim::viewport_labels_first_set(
		*app.viewport, { labelsFirst.data(), labelsFirst.size() }
	);
	bool const shared = app.grid.dim.x > 0u && app.grid.dim.y > 0u;
	f32 const tile = csim::skTileSizeMeters;
	f32v2 const origin = {
		static_cast<f32>(app.grid.worldOrigin.x),
		static_cast<f32>(app.grid.worldOrigin.y),
	};
	f32v3 before {};
	i32 levelBefore = 0;
	ImVec2 center {};
	if (shared) {
		// -- put the view where the world view is, if that moved
		ImVec2 const mid = ImVec2(
			static_cast<f32>(app.grid.dim.x) * 0.5f,
			static_cast<f32>(app.grid.dim.y) * 0.5f
		);
		center = app.cameraCenter.value_or(mid);
		bool const moved = (
			!app.cameraSynced
			|| center.x != app.cameraSyncCenter.x
			|| center.y != app.cameraSyncCenter.y
			|| app.viewLevel != app.cameraSyncLevel
			|| app.cameraLock.has_value()
		);
		if (moved) {
			csim::viewport_level_set(*app.viewport, app.viewLevel);
			csim::viewport_target_set(
				*app.viewport,
				f32v3 {
					(center.x + origin.x) * tile,
					static_cast<f32>(app.viewLevel) * csim::skPlayLevelHeight,
					(center.y + origin.y) * tile,
				}
			);
		}
		before = csim::viewport_target(*app.viewport);
		levelBefore = csim::viewport_level(*app.viewport);
	}
	std::optional<f32v3> selectedFeet;
	if (app.selected && app.registry.valid(*app.selected)) {
		selectedFeet = csim::play_actor_compose(
			app.registry, *app.selected, app.tickFraction
		).position;
	}
	csim::viewport_selected_set(*app.viewport, selectedFeet);
	csim::viewport_panel_isometric(*app.viewport);

	// -- the first person view looks through the cctv camera open, or else
	//   whoever the camera is locked to
	csim::ViewportView view;
	std::optional<csim::Camera> const cctv = impl_app_cctv_locked(app);
	std::vector<csim::ViewportActor> recorded {};
	std::vector<csim::ViewportLabel> recordedLabels {};
	if (cctv) {
		csim::CameraData const & data = csim::camera_data(*cctv);
		csim::Zone const zone = data.position.zone;
		f32 const level = (
			static_cast<f32>(csim::zone_level(zone)) * csim::skPlayLevelHeight
		);
		auto const ground = [&](i32v2 const position) {
			i32v2 const world = csim::zone_local_to_world(zone, position);
			return f32v3 {
				(static_cast<f32>(world.x) + 0.5f) * tile,
				level,
				(static_cast<f32>(world.y) + 0.5f) * tile,
			};
		};
		view = csim::ViewportView {
			.kind = csim::ViewportViewKind::Camera,
			.position = ground(data.position.position),
			.facing = data.facing,
			.level = csim::zone_level(zone),
			.actor = std::nullopt,
			.height = std::min(2.3f, csim::skPlayLevelHeight - 0.25f),
			.tilt = skImplAppCctvTilt,
			.fov = skImplAppCctvFov,
		};

		// -- what it recorded, in the place of everyone as they are
		for (
			csim::FootageFrameFigure const & figure
			: csim::footage_frame(*cctv, { app.computers.at })
		) {
			ColorRgba8 const color = (
				impl_app_cctv_figure_color(figure.sample.features)
			);
			recorded.emplace_back(
				csim::ViewportActor {
					.position = ground(figure.sample.position),
					.facing = {
						static_cast<f32>(figure.sample.facingX),
						static_cast<f32>(figure.sample.facingY),
					},
					.color = {
						static_cast<f32>(color.r) / 255.0f,
						static_cast<f32>(color.g) / 255.0f,
						static_cast<f32>(color.b) / 255.0f,
					},
					.id = skImplAppCctvActorBit | figure.track,
				}
			);
			recordedLabels.emplace_back(
				csim::ViewportLabel {
					.position = ground(figure.sample.position),
					.lift = 2.0f,
					.text = std::format("#{}", figure.track),
					.radius = 0.0f,
					.alpha = (
						app.computers.highlight == figure.track ? 1.0f : 0.6f
					),
					.tint = static_cast<u8>(
						app.computers.highlight == figure.track ? 2u : 0u
					),
				}
			);
		}

		// -- and what was just said, over where it was said from
		u64 const at = app.computers.at;
		for (csim::FootageLine const & line : csim::footage_lines(*cctv)) {
			bool const recent = (
				line.at.tick <= at
				&& line.at.tick + skImplAppCctvLineTicks > at
			);
			if (!recent) { continue; }
			recordedLabels.emplace_back(
				csim::ViewportLabel {
					.position = ground(line.from),
					.lift = 2.4f,
					.text = impl_app_cctv_line_text(line).first,
					.radius = 0.0f,
					.alpha = 1.0f,
				}
			);
		}
		csim::viewport_actors_set(
			*app.viewport, { recorded.data(), recorded.size() }
		);
		csim::viewport_bodies_set(*app.viewport, {});
		csim::viewport_labels_first_set(
			*app.viewport, { recordedLabels.data(), recordedLabels.size() }
		);
	}
	else if (app.cameraLock && app.registry.valid(*app.cameraLock)) {
		csim::ViewportActor const actor = csim::play_actor_compose(
			app.registry, *app.cameraLock, app.tickFraction
		);
		view = csim::ViewportView {
			.kind = csim::ViewportViewKind::Person,
			.position = actor.position,
			.facing = actor.facing,
			.level = static_cast<i32>(
				std::lround(actor.position.y / csim::skPlayLevelHeight)
			),
			.actor = static_cast<u32>(*app.cameraLock),
		};
	}
	csim::viewport_view_set(*app.viewport, view);
	csim::viewport_panel_firstperson(*app.viewport);
	if (watching) { impl_app_panel_in_view(app); }

	// -- and the other way, which lets go of a lock
	if (shared) {
		f32v3 const after = csim::viewport_target(*app.viewport);
		i32 const levelAfter = csim::viewport_level(*app.viewport);
		if (after.x != before.x || after.z != before.z) {
			app.cameraCenter = ImVec2(
				after.x / tile - origin.x, after.z / tile - origin.y
			);
			app.cameraLock.reset();
		}
		if (levelAfter != levelBefore) {
			app.viewLevel = levelAfter;
			app.cameraLock.reset();
		}
		app.cameraSyncCenter = app.cameraCenter.value_or(center);
		app.cameraSyncLevel = app.viewLevel;
		app.cameraSynced = true;
	}

	// -- hovering a person says who they are
	std::optional<u32> const hovered = csim::viewport_hovered(*app.viewport);
	if (hovered) {
		entt::entity const entity = static_cast<entt::entity>(*hovered);
		if (app.registry.valid(entity)) {
			impl_app_character_tooltip(app, entity);
		}
	}

	// -- a right click on a person selects them, anywhere else clears it
	if (csim::viewport_clicked_take(*app.viewport)) {
		std::optional<u32> const picked = (
			csim::viewport_picked_take(*app.viewport)
		);
		app.selected.reset();
		if (picked) {
			entt::entity const entity = static_cast<entt::entity>(*picked);
			if (app.registry.valid(entity)) { app.selected = entity; }
		}
	}
}

// lists every computer, where it is, and how many cameras it can see through
static
auto impl_app_panel_computers(csim::App & app) -> void
{
	if (!ImGui::Begin("Computers")) {
		ImGui::End();
		return;
	}
	srat::slice<csim::Computer const> const computers = csim::computers();
	ImGui::Text(
		"%zu computers, %zu networks, %zu cameras",
		computers.size(),
		csim::computer_networks().size(),
		csim::cameras().size()
	);
	if (computers.empty()) {
		ImGui::TextDisabled("none in this scenario");
		ImGui::End();
		return;
	}
	if (!ImGui::BeginTable("computers", 4, skImplAppTableFlags)) {
		ImGui::End();
		return;
	}
	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("computer");
	ImGui::TableSetupColumn("where");
	ImGui::TableSetupColumn(
		"cameras",
		ImGuiTableColumnFlags_WidthFixed,
		ImGui::GetFontSize() * 4.0f
	);
	ImGui::TableSetupColumn(
		"##go",
		ImGuiTableColumnFlags_WidthFixed,
		ImGui::GetFontSize() * 2.5f
	);
	ImGui::TableHeadersRow();
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(computers.size()));
	while (clipper.Step()) {
		for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
			csim::Computer const computer = computers[static_cast<usize>(row)];
			csim::ComputerData const & data = csim::computer_data(computer);
			ImGui::PushID(row);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			bool const open = app.computers.open == computer;
			if (ImGui::Selectable(data.name.c_str(), open)) {
				app.computers.open = computer;
				app.computers.focus = true;
			}
			ImGui::TableNextColumn();
			std::optional<std::string_view> const address = (
				csim::address_of_site(data.site)
			);
			std::string_view const where = (
				address ? *address : csim::world_site_name(data.site)
			);
			ImGui::Text("%.*s", static_cast<int>(where.size()), where.data());
			ImGui::TableNextColumn();
			ImGui::Text("%zu", csim::computer_cameras(computer).size());
			ImGui::TableNextColumn();
			if (ImGui::SmallButton("go")) {
				app.cameraGoToPlace = data.position;
			}
			ImGui::PopID();
		}
	}
	ImGui::EndTable();
	ImGui::End();
}

// shows the open computer: its network, and the cameras it can see through
static
auto impl_app_panel_computer(csim::App & app) -> void
{
	if (!app.computers.open || !csim::computer_valid(*app.computers.open)) {
		app.computers.open.reset();
		return;
	}
	csim::Computer const computer = *app.computers.open;
	csim::ComputerData const & data = csim::computer_data(computer);
	if (app.computers.focus) {
		ImGui::SetNextWindowFocus();
		app.computers.focus = false;
	}
	bool open = true;
	std::string const title = std::format("{}###computer", data.name);
	if (!ImGui::Begin(title.c_str(), &open)) {
		ImGui::End();
		if (!open) { app.computers.open.reset(); }
		return;
	}

	// -- where it is
	std::string_view const site = csim::world_site_name(data.site);
	ImGui::Text("in %.*s", static_cast<int>(site.size()), site.data());
	std::optional<std::string_view> const address = (
		csim::address_of_site(data.site)
	);
	if (address) {
		ImGui::TextDisabled(
			"%.*s",
			static_cast<int>(address->size()),
			address->data()
		);
	}
	if (ImGui::SmallButton("go to it")) {
		app.cameraGoToPlace = data.position;
	}

	// -- the network
	if (data.network) {
		csim::ComputerNetworkData const & network = (
			csim::computer_network_data(*data.network)
		);
		ImGui::SeparatorText(network.name.c_str());
		for (csim::Computer const other : network.computers) {
			std::string const & name = csim::computer_data(other).name;
			if (other == computer) {
				ImGui::BulletText("%s (this one)", name.c_str());
				continue;
			}
			ImGui::Bullet();
			ImGui::SameLine();
			ImGui::PushID(static_cast<int>(other.id));
			if (ImGui::SmallButton(name.c_str())) {
				app.computers.open = other;
			}
			ImGui::PopID();
		}
	}

	// -- the cameras
	std::vector<csim::Camera> const cameras = csim::computer_cameras(computer);
	std::string const label = std::format("cameras ({})", cameras.size());
	ImGui::SeparatorText(label.c_str());
	if (cameras.empty()) { ImGui::TextDisabled("none"); }
	bool const table = (
		!cameras.empty()
		&& ImGui::BeginTable("cameras", 4, skImplAppTableFlags)
	);
	if (table) {
		ImGui::TableSetupColumn("camera");
		ImGui::TableSetupColumn("quality");
		ImGui::TableSetupColumn("range");
		ImGui::TableSetupColumn("##go");
		ImGui::TableHeadersRow();
		std::optional<csim::Camera> view {};
		for (csim::Camera const camera : cameras) {
			csim::CameraData const & seen = csim::camera_data(camera);
			ImGui::PushID(static_cast<int>(camera.id));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(seen.name.c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%.0f%%", seen.quality * 100.0f);
			ImGui::TableNextColumn();
			ImGui::Text("%d tiles", seen.range);
			ImGui::TableNextColumn();
			if (ImGui::SmallButton("go")) {
				app.cameraGoToPlace = seen.position;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("view")) { view = camera; }
			ImGui::PopID();
		}
		ImGui::EndTable();
		if (view) { impl_app_cctv_open(app, *view); }
	}
	ImGui::End();
	if (!open) { app.computers.open.reset(); }
}

// opens the camera's footage, live, the world view locked to it
static
auto impl_app_cctv_open(csim::App & app, csim::Camera const camera) -> void
{
	auto & cctv = app.computers;
	if (cctv.camera != camera) { cctv.highlight.reset(); }
	cctv.camera = camera;
	cctv.cameraFocus = true;
	cctv.live = true;
	cctv.playing = false;
	cctv.at = impl_app_cctv_now(app);
	cctv.lockView = true;
}

// draws a chip for each feature a camera can make out: bright if made out
//   then, dim if only some other time on the track, dark if never
static
auto impl_app_cctv_features(u32 const now, u32 const ever) -> void
{
	f32 const size = ImGui::GetFontSize() * 0.7f;
	for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
		u32 const bit = 1u << index;
		u32 const shown = csim::skFootageVisualMask | csim::skFootageEarMask;
		if ((shown & bit) == 0u) { continue; }
		if (index > 0u) { ImGui::SameLine(0.0f, 2.0f); }
		ImGui::PushID(static_cast<int>(index));
		ImGui::InvisibleButton("feature", ImVec2(size, size));
		ImVec2 const min = ImGui::GetItemRectMin();
		ImVec2 const max = ImGui::GetItemRectMax();
		ImU32 const color = (
			(now & bit) ? IM_COL32(120, 230, 140, 255)
			: (ever & bit) ? IM_COL32(60, 110, 70, 255)
			: IM_COL32(50, 50, 50, 255)
		);
		ImGui::GetWindowDrawList()->AddRectFilled(min, max, color, 2.0f);
		if (ImGui::IsItemHovered()) {
			std::string const name {
				csim::enum_name(static_cast<csim::CharacterTrait>(index))
			};
			ImGui::SetTooltip(
				"%s: %s",
				name.c_str(),
				(now & bit) ? "made out" : (ever & bit) ? "made out before"
					: "not made out"
			);
		}
		ImGui::PopID();
	}
}

// the speeds footage plays at, in ticks a second
static constexpr srat::array<u32, 4> skImplAppCctvSpeeds {{ 1u, 4u, 16u, 60u }};

// shows the open camera's footage: a scrubber over what it holds, and who it
//   had in view then
static
auto impl_app_panel_cctv(csim::App & app) -> void
{
	auto & cctv = app.computers;
	if (!cctv.camera || !csim::camera_valid(*cctv.camera)) {
		cctv.camera.reset();
		return;
	}
	csim::Camera const camera = *cctv.camera;
	csim::CameraData const & data = csim::camera_data(camera);
	u64 const now = impl_app_cctv_now(app);

	// -- playing on, until it catches up
	if (!cctv.live && cctv.playing) {
		cctv.carry += (
			static_cast<f64>(skImplAppCctvSpeeds[cctv.speed])
			* static_cast<f64>(ImGui::GetIO().DeltaTime)
		);
		u64 const step = static_cast<u64>(cctv.carry);
		cctv.carry -= static_cast<f64>(step);
		cctv.at += step;
	}
	if (cctv.at >= now) {
		cctv.live = true;
		cctv.playing = false;
	}
	if (cctv.live) { cctv.at = now; }

	if (cctv.cameraFocus) {
		ImGui::SetNextWindowFocus();
		cctv.cameraFocus = false;
	}
	bool open = true;
	std::string const title = std::format("{}###cctv", data.name);
	if (!ImGui::Begin(title.c_str(), &open)) {
		ImGui::End();
		if (!open) { cctv.camera.reset(); }
		return;
	}

	// -- the camera
	ImGui::Text(
		"quality %.0f%%, sees %d tiles, footage takes %.1f KB",
		data.quality * 100.0f,
		data.range,
		static_cast<f64>(csim::footage_bytes(camera)) / 1024.0
	);
	ImGui::Checkbox("view through camera", &cctv.lockView);
	ImGui::SameLine();
	ImGui::Checkbox("reveal who", &cctv.revealTruth);

	// -- the scrubber, over what it holds
	std::optional<std::pair<csim::CalendarTimestamp, csim::CalendarTimestamp>>
		const span = csim::footage_span(camera);
	u64 const first = span ? std::min(span->first.tick, now) : now;
	std::string const when = impl_app_time_text({ cctv.at });
	if (ImGui::Button(cctv.live ? "live" : "go live")) {
		cctv.live = true;
		cctv.playing = false;
	}
	ImGui::SameLine();
	if (ImGui::Button(cctv.playing ? "pause" : "play")) {
		if (cctv.live) {
			cctv.live = false;
			cctv.at = first;
		}
		cctv.playing = !cctv.playing;
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
	std::string const speed = (
		std::format("{}x", skImplAppCctvSpeeds[cctv.speed])
	);
	if (ImGui::BeginCombo("##speed", speed.c_str())) {
		for (usize index = 0u; index < skImplAppCctvSpeeds.size(); ++index) {
			std::string const label = (
				std::format("{}x", skImplAppCctvSpeeds[index])
			);
			if (ImGui::Selectable(label.c_str(), index == cctv.speed)) {
				cctv.speed = index;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::TextUnformatted(when.c_str());

	// -- a strip of when anyone was in view, to click or drag along
	ImVec2 const stripSize {
		std::max(ImGui::GetContentRegionAvail().x, 1.0f),
		ImGui::GetFontSize() * 1.6f,
	};
	ImGui::InvisibleButton("strip", stripSize);
	ImVec2 const stripMin = ImGui::GetItemRectMin();
	ImVec2 const stripMax = ImGui::GetItemRectMax();
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(stripMin, stripMax, IM_COL32(30, 30, 30, 255));
	f64 const length = static_cast<f64>(std::max(now - first, u64 { 1u }));
	auto const x = [&](u64 const tick) {
		f64 const t = static_cast<f64>(tick - std::min(tick, first)) / length;
		return stripMin.x + static_cast<f32>(t) * stripSize.x;
	};
	for (csim::FootageTrack const & track : csim::footage_tracks(camera)) {
		ImU32 const color = (
			cctv.highlight == track.number
			? IM_COL32(250, 220, 90, 200)
			: IM_COL32(120, 230, 140, 50)
		);
		draw->AddRectFilled(
			{ x(track.first.tick), stripMin.y + 3.0f },
			{ std::max(x(track.last.tick + 1u), x(track.first.tick) + 1.0f),
				stripMax.y - 3.0f },
			color
		);
	}
	for (csim::FootageLine const & line : csim::footage_lines(camera)) {
		ImU32 const color = impl_app_cctv_line_text(line).second;
		f32 const at = x(line.at.tick);
		draw->AddLine(
			{ at, stripMax.y - 5.0f },
			{ at, stripMax.y },
			color
		);
	}
	f32 const cursor = x(cctv.at);
	draw->AddLine(
		{ cursor, stripMin.y },
		{ cursor, stripMax.y },
		IM_COL32(255, 90, 90, 255),
		2.0f
	);
	if (ImGui::IsItemActive()) {
		f32 const t = std::clamp(
			(ImGui::GetIO().MousePos.x - stripMin.x) / stripSize.x,
			0.0f,
			1.0f
		);
		cctv.at = first + static_cast<u64>(t * static_cast<f32>(length));
		cctv.live = cctv.at >= now;
		cctv.playing = false;
	}
	ImGui::TextDisabled(
		"holds from %s",
		impl_app_time_text({ first }).c_str()
	);

	// -- who it had in view then
	std::vector<csim::FootageFrameFigure> const figures = (
		csim::footage_frame(camera, { cctv.at })
	);
	std::string const label = std::format("in view ({})", figures.size());
	ImGui::SeparatorText(label.c_str());
	if (figures.empty()) { ImGui::TextDisabled("nobody"); }
	bool const table = (
		!figures.empty()
		&& ImGui::BeginTable(
			"figures",
			cctv.revealTruth ? 4 : 3,
			skImplAppTableFlags
		)
	);
	if (table) {
		ImGui::TableSetupColumn(
			"figure",
			ImGuiTableColumnFlags_WidthFixed,
			ImGui::GetFontSize() * 4.0f
		);
		ImGui::TableSetupColumn(
			"doing",
			ImGuiTableColumnFlags_WidthFixed,
			ImGui::GetFontSize() * 5.0f
		);
		ImGui::TableSetupColumn("made out");
		if (cctv.revealTruth) { ImGui::TableSetupColumn("really"); }
		ImGui::TableHeadersRow();
		for (csim::FootageFrameFigure const & figure : figures) {
			csim::FootageTrack const * const track = (
				csim::footage_track(camera, figure.track)
			);
			ImGui::PushID(static_cast<int>(figure.track));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			std::string const name = std::format("#{}", figure.track);
			bool const lit = cctv.highlight == figure.track;
			if (
				ImGui::Selectable(
					name.c_str(),
					lit,
					ImGuiSelectableFlags_SpanAllColumns
					| ImGuiSelectableFlags_AllowOverlap
				)
			) {
				cctv.highlight = (
					lit ? std::nullopt : std::optional { figure.track }
				);
			}
			ImGui::TableNextColumn();
			std::string const doing { csim::enum_name(figure.sample.activity) };
			ImGui::TextUnformatted(doing.c_str());
			ImGui::TableNextColumn();
			impl_app_cctv_features(
				figure.sample.features,
				track ? track->features : figure.sample.features
			);
			if (cctv.revealTruth && track) {
				ImGui::TableNextColumn();
				std::string const real = (
					app.registry.valid(track->truth)
					? impl_app_character_label(app, track->truth)
					: std::string { "gone" }
				);
				if (ImGui::SmallButton(real.c_str())) {
					app.selected = track->truth;
				}
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	// -- what it picked up, latest first, up to the moment shown
	srat::slice<csim::FootageLine const> const lines = (
		csim::footage_lines(camera)
	);
	ImGui::SeparatorText("heard");
	usize shown = 0u;
	for (usize index = lines.size(); index > 0u && shown < 12u; --index) {
		csim::FootageLine const & line = lines[index - 1u];
		if (line.at.tick > cctv.at) { continue; }
		shown += 1u;
		auto const [text, color] = impl_app_cctv_line_text(line);
		std::string const who = (
			line.track != 0u
			? std::format("#{}", line.track)
			: std::string { "off camera" }
		);
		std::string const time = impl_app_time_text(line.at);
		ImGui::TextDisabled("%s %s", time.c_str(), who.c_str());
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Text, color);
		ImGui::TextWrapped("%s", text.c_str());
		ImGui::PopStyleColor();
		if (ImGui::IsItemClicked() && line.track != 0u) {
			cctv.highlight = line.track;
		}
	}
	if (shown == 0u) { ImGui::TextDisabled("nothing"); }
	ImGui::End();
	if (!open) { cctv.camera.reset(); }
}

// the case list and the evidence board
static
auto impl_app_panel_police(csim::App & app) -> void
{
	std::optional<entt::entity> select {};
	csim::AppPolicePanelInfo const info {
		.registry = app.registry,
		.now = app.timestamp,
		.state = app.police,
		.select = select,
	};
	csim::app_panel_cases(info);
	csim::app_panel_evidence(info);
	if (select) { app.selected = select; }
}

auto csim::app_frame(App & app) -> void
{
	// -- real time passed since the last frame
	auto const now = std::chrono::steady_clock::now();
	std::chrono::duration<f64> const elapsed = now - app.lastFrame;
	app.lastFrame = now;

	// -- nothing but the build while the scenario is being built
	if (app.scenarioBuild) {
		impl_app_scenario_build(app);
		return;
	}
	impl_app_keys(app);

	// -- perf of the previous frame's ticks
	impl_app_perf_update(app, elapsed.count());

	// -- forward as far as the frame rate allows
	app.frameTickMilliseconds = 0.0;
	if (app.forwardTarget) {
		if (app.timestamp < *app.forwardTarget) {
			u64 const left = (*app.forwardTarget - app.timestamp).ticks;
			impl_app_step_budgeted(app, left);
		}
		bool const over = (
			app.forwardTarget && app.timestamp >= *app.forwardTarget
		);
		if (over && app.forwardCharacter) {
			app.forwardResult = "nothing in a day";
		}
		if (over && app.forwardCrime) {
			app.forwardResult = "nothing in ten days";
		}
		if (over) { impl_app_forward_stop(app); }
	}

	// -- run the ticks owed at the current speed
	if (!app.paused && !app.forwardTarget) {
		f64 const speed = static_cast<f64>(skImplAppSpeeds[app.speedIndex]);
		app.tickDebt = (
			std::min(
				app.tickDebt + elapsed.count() * speed,
				skImplAppTicksPerFrameMax
			)
		);
		f64 const whole = std::floor(app.tickDebt);
		app.tickDebt -= whole;
		// ticks that don't fit are dropped, running slower instead
		if (whole > 0.0) {
			impl_app_step_budgeted(app, static_cast<u64>(whole));
		}

		// -- play out the last tick until the next one is due
		app.tickFraction = static_cast<f32>(app.tickDebt);
	}

	// -- panels
	impl_app_panel_clock(app);
	impl_app_panel_controls(app);

	// -- a new scenario was picked: the old one is gone, so nothing more of it
	//   is drawn, and the build takes over from the next frame
	if (app.scenarioBuild) { return; }
	impl_app_panel_world(app);
	impl_app_panel_systems(app);
	impl_app_panel_perf(app);
	impl_app_panel_character(app);
	impl_app_panel_speech(app);
	impl_app_panel_conversations(app);
	impl_app_panel_events(app);
	impl_app_panel_venues(app);
	impl_app_panel_transit(app);
	impl_app_panel_matches(app);
	impl_app_panel_hearing(app);
	impl_app_panel_cults(app);
	impl_app_panel_stalking(app);
	impl_app_panel_crimes(app);
	impl_app_panel_police(app);
	impl_app_panel_computers(app);
	impl_app_panel_computer(app);
	impl_app_panel_cctv(app);
	impl_app_panel_comms(app);
	impl_app_panel_households(app);
	impl_app_panel_lore(app);
	impl_app_panel_layers(app);
	impl_app_panel_workplaces(app);
	impl_app_panel_jobs(app);
	impl_app_panel_people(app);
	impl_app_panel_stats(app);
	impl_app_panel_play(app);
	impl_app_panel_graphics(app);
	std::optional<i32v2> const cityClicked = (
		csim::app_city_lab_panel(app.scenario)
	);
	if (cityClicked) {
		app.cameraGoToPlace = csim::ZonePosition {
			.zone = csim::scenario_zone(app.scenario),
			.position = *cityClicked,
		};
	}
}

auto csim::app_viewport_set(App & app, Viewport * const viewport) -> void
{
	app.viewport = viewport;
}

auto csim::app_frame_end(App & app) -> void
{
	// -- time spent on everything but ticks
	std::chrono::duration<f64, std::milli> const spent = (
		std::chrono::steady_clock::now() - app.lastFrame
	);
	app.frameOtherMilliseconds = (
		std::max(
			spent.count() - app.frameTickMilliseconds,
			app.frameOtherMilliseconds * skImplAppFrameWorstDecay
		)
	);
}
