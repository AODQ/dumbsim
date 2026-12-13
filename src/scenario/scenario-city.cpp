#include <scenario/scenario-impl.hpp>

#include <city/city-plan.hpp>
#include <sim/address.hpp>
#include <sim/sampler.hpp>
#include <sim/zone-region.hpp>
#include <sim/zone.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// lays the roads of the plan, sidewalks first so roads meet at crossings
static
auto impl_scenario_city_roads_lay(
	ImplScenarioData & data,
	csim::CityRoads const & roads
) -> void
{
	csim::Tile const concrete {
		.kind = csim::TileKind::Floor,
		.material = csim::TileMaterial::Concrete,
		.height = csim::TileHeight::Flat,
	};
	csim::Tile const asphalt {
		.kind = csim::TileKind::Floor,
		.material = csim::TileMaterial::Asphalt,
		.height = csim::TileHeight::Flat,
	};
	auto const fill = [&](i32bbox2 const box, csim::Tile const & tile) {
		for (i32 y = box.min.y; y <= box.max.y; ++y) {
			for (i32 x = box.min.x; x <= box.max.x; ++x) {
				csim::zone_tile_set(data.zone, { x, y }, tile);
			}
		}
	};

	// -- paving, then the roads within it
	for (csim::CityRoad const & road : roads.roads) {
		if (road.laid) { fill(road.paving, concrete); }
	}
	for (csim::CityRoad const & road : roads.roads) {
		if (road.laid) { fill(road.asphalt, asphalt); }
	}

	// -- trees along the avenues
	for (i32v2 const tree : roads.trees) {
		csim::zone_tile_set(
			data.zone,
			tree,
			csim::Tile {
				.kind = csim::TileKind::Wall,
				.material = csim::TileMaterial::Hedge,
				.height = csim::TileHeight::Full,
			}
		);
	}

	// -- crosswalks, painted or only where vehicles take turns
	for (csim::CityCrosswalk const & crosswalk : roads.crosswalks) {
		if (crosswalk.painted) {
			impl_scenario_crosswalk_create(data, crosswalk.bounds);
		} else {
			impl_scenario_crosswalk_add(data, crosswalk.bounds);
		}
	}
}

// returns the zone the floor of a building is on, the ground by default
static
auto impl_scenario_city_zone(
	ImplScenarioData const & data,
	std::vector<csim::Zone> const & floors,
	i32 const floor
) -> csim::Zone
{
	if (floor == csim::skCityFloorGround) { return data.zone; }
	return floors[static_cast<usize>(floor)];
}

// builds a planned building in the world, moving people into its homes
static
auto impl_scenario_city_building_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	csim::CityBuilding const & building,
	std::string const & address,
	std::vector<ImplScenarioCityResidents> & residents
) -> void
{
	// -- the ground
	for (csim::CityPaint const & paint : building.ground) {
		for (i32 y = paint.bounds.min.y; y <= paint.bounds.max.y; ++y) {
			for (i32 x = paint.bounds.min.x; x <= paint.bounds.max.x; ++x) {
				if (!csim::zone_contains(data.zone, { x, y })) { continue; }
				csim::zone_tile_set(data.zone, { x, y }, paint.tile);
			}
		}
	}

	// -- floors above and below it
	std::vector<csim::Zone> floors {};
	for (csim::CityFloor const & floor : building.floors) {
		i32v2 const size = floor.bounds.max - floor.bounds.min + i32v2 { 1, 1 };
		csim::Zone const zone = csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = floor.name.c_str(),
				.worldOrigin = floor.bounds.min,
				.level = floor.level,
				.dim = { static_cast<u32>(size.x), static_cast<u32>(size.y) },
				.fill = floor.fill,
			}
		);
		data.floors.emplace_back(zone);
		floors.emplace_back(zone);
		for (csim::CityPaint const & paint : floor.paints) {
			for (i32 y = paint.bounds.min.y; y <= paint.bounds.max.y; ++y) {
				for (i32 x = paint.bounds.min.x; x <= paint.bounds.max.x; ++x) {
					if (!csim::zone_contains(zone, { x, y })) { continue; }
					csim::zone_tile_set(zone, { x, y }, paint.tile);
				}
			}
		}
	}
	for (csim::CityStairs const & stairs : building.stairs) {
		csim::zone_connect(
			csim::ZoneConnectInfo {
				.kind = csim::ZoneLinkKind::Stairs,
				.zoneA = impl_scenario_city_zone(data, floors, stairs.floorA),
				.positionA = stairs.positionA,
				.zoneB = impl_scenario_city_zone(data, floors, stairs.floorB),
				.positionB = stairs.positionB,
			}
		);
	}

	// -- sites, and the areas of each
	std::vector<csim::WorldSite> sites {};
	std::vector<std::optional<csim::ZoneRegion>> firstAreas(
		building.sites.size()
	);
	for (csim::CitySite const & site : building.sites) {
		csim::WorldSite const created = csim::world_site_create(
			csim::WorldSiteCreateInfo {
				.name = site.name.c_str(),
				.kind = site.kind,
			}
		);
		csim::address_set(created, address);
		data.sites.emplace_back(created);
		sites.emplace_back(created);
	}
	for (csim::CityArea const & area : building.areas) {
		csim::ZoneRegion const region = csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = area.name.c_str(),
				.zone = impl_scenario_city_zone(data, floors, area.floor),
				.bounds = area.bounds,
			}
		);
		data.regions.emplace_back(region);
		csim::world_site_area_add(
			sites[area.site],
			{ .region = region, .role = area.role }
		);
		if (!firstAreas[area.site]) { firstAreas[area.site] = region; }
	}

	// -- open ground for matches and strolls
	std::optional<csim::ZoneRegion> pitch {};
	std::optional<csim::ZoneRegion> stands {};
	std::optional<csim::ZoneRegion> cell {};
	std::optional<csim::ZoneRegion> release {};
	for (csim::CityRegion const & planned : building.regions) {
		csim::ZoneRegion const region = csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = planned.name.c_str(),
				.zone = data.zone,
				.bounds = planned.bounds,
			}
		);
		data.regions.emplace_back(region);
		switch (planned.purpose) {
			case csim::CityRegionPurpose::Pitch: pitch = region; break;
			case csim::CityRegionPurpose::Stands: stands = region; break;
			case csim::CityRegionPurpose::Cell: cell = region; break;
			case csim::CityRegionPurpose::Release: release = region; break;
			case csim::CityRegionPurpose::Stroll:
				data.strollSpots.emplace_back(region);
				break;
		}
	}
	if (pitch && stands) {
		csim::match_field_add(
			csim::MatchField { .pitch = *pitch, .stands = *stands }
		);
	}

	// -- what each site is for
	std::optional<csim::Workplace> farm {};
	std::vector<usize> homes {};
	for (usize index = 0u; index < building.sites.size(); ++index) {
		csim::CitySite const & site = building.sites[index];
		std::optional<csim::ZoneRegion> const region = firstAreas[index];
		if (!region) { continue; }
		switch (site.purpose) {
			case csim::CitySitePurpose::Home:
				if (site.residents > 0u) { homes.emplace_back(index); }
				break;
			case csim::CitySitePurpose::Office: {
				csim::Workplace const workplace = csim::workplace_create(
					csim::WorkplaceCreateInfo {
						.name = site.name.c_str(),
						.site = sites[index],
					}
				);
				data.workplaces.emplace_back(workplace);
				if (building.use == csim::CityUse::Farm) { farm = workplace; }
				break;
			}
			case csim::CitySitePurpose::Venue:
				impl_scenario_venue_create(
					data,
					site.venue,
					*region,
					site.venueSize
				);
				break;
			case csim::CitySitePurpose::Church:
				csim::faith_church_add(site.faith, sites[index]);
				data.churches.emplace_back(
					ImplScenarioChurch { .faith = site.faith, .region = *region }
				);
				break;
			case csim::CitySitePurpose::ParcelDepot:
				data.parcelDepots.emplace_back(sites[index]);
				break;
			case csim::CitySitePurpose::Police:
				// -- staffed with the town's other services
				if (data.police || !cell || !release) { break; }
				data.police = ImplScenarioPolice {
					.site = sites[index],
					.desks = *region,
					.cell = *cell,
					.release = *release,
				};
				break;
			case csim::CitySitePurpose::CityHall:
				// -- staffed with the town's other services
				if (data.cityHall) { break; }
				data.cityHall = ImplScenarioCityHall {
					.site = sites[index],
					.desks = *region,
				};
				break;
			case csim::CitySitePurpose::Store:
			case csim::CitySitePurpose::Place:
				break;
		}
	}

	// -- households moving into the homes
	for (usize const index : homes) {
		// -- some left empty, by the population
		u64 const key = (static_cast<u64>(building.lot) << 8u) ^ index;
		if (impl_scenario_home_vacant(createInfo, key)) { continue; }
		csim::ZoneRegion const home = *firstAreas[index];
		u32 const number = static_cast<u32>(data.households.size()) + 1u;
		usize const first = data.characters.size();
		impl_scenario_town_household_create(
			data,
			createInfo,
			home,
			number,
			building.sites[index].residents
		);
		i32bbox2 const bounds = csim::zone_region_bounds(home);
		i32v2 const middle {
			(bounds.min.x + bounds.max.x) / 2,
			(bounds.min.y + bounds.max.y) / 2,
		};
		residents.emplace_back(
			ImplScenarioCityResidents {
				.home = csim::zone_local_to_world(
					csim::zone_region_zone(home),
					middle
				),
				.first = first,
				.end = data.characters.size(),
				.farm = farm,
			}
		);
	}
}

// lays the planned tram lines
static
auto impl_scenario_city_transit_create(
	ImplScenarioData & data,
	csim::CityPlan const plan
) -> void
{
	srat::slice<csim::CityTransitLine const> const lines = (
		csim::city_plan_transit(plan)
	);
	if (lines.empty()) { return; }
	csim::CommsChannel const channel = csim::comms_channel_create(
		csim::CommsChannelCreateInfo { .name = "trams" }
	);
	data.channels.emplace_back(channel);
	for (csim::CityTransitLine const & line : lines) {
		if (line.stations.empty()) { continue; }
		bool const suspended = line.kind == csim::CityTransitKind::Suspended;
		impl_scenario_tram_line_create(
			data,
			ImplScenarioTramCreateInfo {
				.name = line.name.c_str(),
				.layout = (
					suspended
					? impl_scenario_tram_suspended()
					: impl_scenario_tram_underground()
				),
				.origin = line.origin,
				.level = suspended ? 1 : -1,
				.length = line.length,
				.down = line.down,
				.stations = line.stations,
				.channel = channel,
			}
		);
	}
}

// how far from home counts as close to work
static constexpr i32 skImplScenarioCityCommute = 240;

// gives teams to every field, players from the people living nearest it, and
//   a job to everyone else: on their farm, close to home, or anywhere
static
auto impl_scenario_city_people_settle(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	std::vector<ImplScenarioCityResidents> const & residents
) -> void
{
	entt::registry & registry = createInfo.registry;
	std::vector<csim::Workplace> const offices = data.workplaces;

	// -- teams, from those living closest to each field
	srat::slice<csim::MatchField const> const fields = csim::match_fields();
	std::vector<std::vector<entt::entity>> locals(fields.size());
	std::vector<i32v2> pitches {};
	for (csim::MatchField const & field : fields) {
		i32bbox2 const bounds = csim::zone_region_bounds(field.pitch);
		pitches.emplace_back(
			i32v2 {
				(bounds.min.x + bounds.max.x) / 2,
				(bounds.min.y + bounds.max.y) / 2
			}
		);
	}
	for (ImplScenarioCityResidents const & home : residents) {
		if (pitches.empty()) { break; }
		if (home.farm) { continue; }
		usize nearest = 0u;
		for (usize index = 1u; index < pitches.size(); ++index) {
			bool const closer = (
				csim::city_distance(home.home, pitches[index])
				< csim::city_distance(home.home, pitches[nearest])
			);
			if (closer) { nearest = index; }
		}
		for (usize resident = home.first; resident < home.end; ++resident) {
			locals[nearest].emplace_back(data.characters[resident]);
		}
	}
	for (usize index = 0u; index < fields.size(); ++index) {
		u32 const teams = 2u * (
			1u + static_cast<u32>(
				locals[index].size()
			) / skImplScenarioPeoplePerTeams
		);
		if (locals[index].size() < teams * csim::skTeamPlayers * 2u) { continue; }
		impl_scenario_teams_create(
			data,
			registry,
			createInfo.worldSeed,
			{ locals[index].data(), locals[index].size() },
			fields[index],
			teams
		);
	}

	// -- work, for everyone without it
	std::vector<i32v2> places {};
	for (csim::Workplace const workplace : offices) {
		csim::WorldSiteArea const & area = csim::world_site_areas(
			csim::workplace_site(workplace)
		)[0];
		i32bbox2 const bounds = csim::zone_region_bounds(area.region);
		i32v2 const middle {
			(bounds.min.x + bounds.max.x) / 2,
			(bounds.min.y + bounds.max.y) / 2,
		};
		places.emplace_back(
			csim::zone_local_to_world(csim::zone_region_zone(area.region), middle)
		);
	}
	for (ImplScenarioCityResidents const & home : residents) {
		std::vector<csim::Workplace> nearby {};
		for (usize index = 0u; index < offices.size(); ++index) {
			if (
				csim::city_distance(
					home.home,
					places[index]
				) <= skImplScenarioCityCommute
			) {
				nearby.emplace_back(offices[index]);
			}
		}
		if (nearby.empty()) { nearby = offices; }
		for (usize resident = home.first; resident < home.end; ++resident) {
			csim::SampleStream stream = csim::SampleStream::create(
				csim::SampleStreamCreateInfo {
					.worldSeed = createInfo.worldSeed,
					.time = 0u,
					.entity = resident,
					.tag = csim::hash_tag("scenario-city-commute"),
				}
			);
			bool const commutes = stream.nextChance(skImplScenarioCommuteChance);
			std::vector<csim::Workplace> const farmWork = (
				home.farm ? std::vector<csim::Workplace> {
					*home.farm
				} : std::vector<csim::Workplace> {}
			);
			std::vector<csim::Workplace> const & choice = (
				home.farm ? farmWork : commutes ? offices : nearby
			);
			impl_scenario_town_job_assign(
				registry,
				createInfo.worldSeed,
				data.characters[resident],
				static_cast<u32>(resident),
				{ choice.data(), choice.size() }
			);
		}
	}
}

// -----------------------------------------------------------------------------
// -- city
// -----------------------------------------------------------------------------

auto impl_scenario_city_begin(
	ImplScenarioData & data,
	csim::CityPlanCreateInfo const & planInfo
) -> void
{
	// -- the plan, and the ground it is built on
	csim::CityPlan const plan = csim::city_plan_create(planInfo);
	data.cityPlan = plan;
	data.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "city",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = planInfo.dim,
			.fill = csim::Tile {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Grass,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	impl_scenario_city_roads_lay(data, csim::city_plan_roads(plan));
}

auto impl_scenario_city_building_count(ImplScenarioData const & data) -> usize
{
	return csim::city_plan_buildings(*data.cityPlan).size();
}

auto impl_scenario_city_building_add(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	usize const index,
	std::vector<ImplScenarioCityResidents> & residents
) -> void
{
	csim::CityPlan const plan = *data.cityPlan;
	csim::CityBuilding const & building = csim::city_plan_buildings(plan)[index];
	impl_scenario_city_building_create(
		data,
		createInfo,
		building,
		csim::city_plan_address_text(plan, building.lot),
		residents
	);
}

auto impl_scenario_city_finish(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	std::vector<ImplScenarioCityResidents> const & residents
) -> void
{
	if (data.strollSpots.empty()) {
		data.strollSpots.emplace_back(data.regions.front());
	}

	// -- faiths, cults, teams, work and trams
	impl_scenario_faiths_assign(data, createInfo.registry, createInfo.worldSeed);
	impl_scenario_cults_create(
		data,
		createInfo.registry,
		createInfo.worldSeed,
		data.characters.size() > 1500u ? 3u : 2u
	);
	impl_scenario_city_people_settle(data, createInfo, residents);
	impl_scenario_city_transit_create(data, *data.cityPlan);
	impl_scenario_town_systems_add(data, createInfo);
}
