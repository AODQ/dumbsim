#pragma once

#include <scenario/scenario.hpp>

#include <city/city-plan.hpp>

#include <sim/comms.hpp>
#include <sim/crosswalk.hpp>
#include <sim/faith.hpp>
#include <sim/household.hpp>
#include <sim/match.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- scenario impl
// -----------------------------------------------------------------------------
// what the hand-built towns and the generated ones share while being built

struct ImplScenarioChurch {
	csim::Faith faith;
	csim::ZoneRegion region;
};

// where the police station stands, and the rooms in it
struct ImplScenarioPolice {
	csim::WorldSite site;
	csim::ZoneRegion desks;
	csim::ZoneRegion cell;
	csim::ZoneRegion release;
};

// people who live somewhere, as they were moved in
struct ImplScenarioCityResidents {
	// world tile in the middle of their home
	i32v2 home;
	usize first;
	usize end;
	// the farm they work on, if any
	std::optional<csim::Workplace> farm;
};

// where city hall stands, and its desks
struct ImplScenarioCityHall {
	csim::WorldSite site;
	csim::ZoneRegion desks;
};

struct ImplScenarioData {
	csim::ScenarioKind kind;
	entt::registry * registry;
	// the ground the scenario takes place on
	csim::Zone zone;
	// further zones, such as the upper floors of buildings
	std::vector<csim::Zone> floors;
	std::vector<csim::ZoneRegion> regions;
	std::vector<entt::entity> characters;
	std::vector<csim::CommsChannel> channels;
	std::vector<csim::Household> households;
	std::vector<csim::Workplace> workplaces;
	std::vector<csim::WorldSite> sites;
	std::vector<csim::Venue> venues;
	// places to stroll between
	std::vector<csim::ZoneRegion> strollSpots;
	std::vector<csim::Crosswalk> crosswalks;
	std::vector<csim::TransitLine> transitLines;
	std::vector<ImplScenarioChurch> churches;
	// buildings parcels are taken out from, staffed once everyone has a job
	std::vector<csim::WorldSite> parcelDepots {};
	// the plan a generated town was built from
	std::optional<csim::CityPlan> cityPlan {};
	// the police station, staffed once everyone has a job
	std::optional<ImplScenarioPolice> police {};
	// city hall, staffed once everyone has a job
	std::optional<ImplScenarioCityHall> cityHall {};
};

// how a kind of tram line is laid out, as if running across: a track along
//   each side of the platforms, with stairs up or down to the ground
struct ImplScenarioTramLayout {
	csim::TransitKind kind;
	i32 width;
	// tops of the tracks, which trams go out on and come back on
	i32 near;
	i32 far;
	// a station, from its left end
	i32bbox2 platform;
	i32bbox2 waiting;
	// stairs on the platform, and where on the ground each comes out
	std::vector<i32> stairRows;
	std::vector<i32> groundRows;
	// tunnels are dug out of solid ground, rails hang in the open
	csim::Tile around;
	csim::Tile track;
	u32 cars;
	u32 seats;
};

struct ImplScenarioTramCreateInfo {
	char const * name;
	ImplScenarioTramLayout layout;
	// top left tile in the world
	i32v2 origin;
	i32 level;
	i32 length;
	// runs down rather than across
	bool down;
	// where each station's stairs are, along the line from the origin
	std::vector<i32> stations;
	// where lap times are posted
	csim::CommsChannel channel;
};

// chance of working anywhere in town rather than close to home
static constexpr f32 skImplScenarioCommuteChance = 0.3f;

// people of a district to each further pair of teams it has
static constexpr u32 skImplScenarioPeoplePerTeams = 400u;

// returns true if the home is left empty, by the scenario's population, the
//   key telling homes apart
[[nodiscard]]
auto impl_scenario_home_vacant(
	csim::ScenarioCreateInfo const & createInfo,
	u64 const key
) -> bool;

auto impl_scenario_town_systems_add(
	ImplScenarioData const & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void;

auto impl_scenario_faiths_assign(
	ImplScenarioData const & data,
	entt::registry & registry,
	u64 const worldSeed
) -> void;

auto impl_scenario_cults_create(
	ImplScenarioData const & data,
	entt::registry & registry,
	u64 const worldSeed,
	u32 const faithCount
) -> void;

auto impl_scenario_teams_create(
	ImplScenarioData & data,
	entt::registry & registry,
	u64 const worldSeed,
	srat::slice<entt::entity const> const residents,
	csim::MatchField const & field,
	u32 const teamCount
) -> void;

auto impl_scenario_town_household_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	csim::ZoneRegion const home,
	u32 const number,
	u32 const residentCount
) -> void;

auto impl_scenario_venue_create(
	ImplScenarioData & data,
	csim::VenueKind const kind,
	csim::ZoneRegion const region,
	u32 const size = 1u
) -> void;

auto impl_scenario_crosswalk_create(
	ImplScenarioData & data,
	i32bbox2 const bounds
) -> void;

auto impl_scenario_crosswalk_add(
	ImplScenarioData & data,
	i32bbox2 const bounds
) -> void;

auto impl_scenario_tram_line_create(
	ImplScenarioData & data,
	ImplScenarioTramCreateInfo const & tramInfo
) -> void;

auto impl_scenario_tram_suspended() -> ImplScenarioTramLayout;

auto impl_scenario_tram_underground() -> ImplScenarioTramLayout;

auto impl_scenario_town_job_assign(
	entt::registry & registry,
	u64 const worldSeed,
	entt::entity const resident,
	u32 const residentIndex,
	srat::slice<csim::Workplace const> const workplaces
) -> void;

auto impl_scenario_match_field_create(
	ImplScenarioData & data,
	i32bbox2 const lawn
) -> void;

auto impl_scenario_site_create(
	ImplScenarioData & data,
	char const * const name,
	csim::WorldSiteKind const kind,
	csim::ZoneRegion const region
) -> csim::WorldSite;

auto impl_scenario_staff_create(ImplScenarioData & data) -> void;

auto impl_scenario_parcel_depots_create(ImplScenarioData & data) -> void;

auto impl_scenario_hours_post(ImplScenarioData & data) -> void;

// a generated town is built in steps: the plan and its ground, each of its
//   buildings with the people living in them, then the rest of the town
auto impl_scenario_city_begin(
	ImplScenarioData & data,
	csim::CityPlanCreateInfo const & planInfo
) -> void;

[[nodiscard]]
auto impl_scenario_city_building_count(ImplScenarioData const & data) -> usize;

auto impl_scenario_city_building_add(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	usize const index,
	std::vector<ImplScenarioCityResidents> & residents
) -> void;

auto impl_scenario_city_finish(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	std::vector<ImplScenarioCityResidents> const & residents
) -> void;
