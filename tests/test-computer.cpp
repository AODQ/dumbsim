#include <scenario/scenario.hpp>
#include <sim/computer.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>
#include <sim/zone.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

TEST_CASE("computers [each store, tavern and office watched by its own]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::MediumTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// -- the buildings that should have one
	std::vector<csim::WorldSite> fitted {};
	for (csim::Workplace const workplace : csim::workplaces()) {
		csim::WorkplaceKind const kind = csim::workplace_kind(workplace);
		bool const wanted = (
			kind == csim::WorkplaceKind::Office
			|| kind == csim::WorkplaceKind::Store
			|| kind == csim::WorkplaceKind::Tavern
		);
		csim::WorldSite const site = csim::workplace_site(workplace);
		if (wanted && !std::ranges::contains(fitted, site)) {
			fitted.emplace_back(site);
		}
	}

	// check
	REQUIRE(!fitted.empty());
	CHECK(csim::computers().size() == fitted.size());
	CHECK(csim::computer_networks().size() == fitted.size());
	usize watched = 0u;
	for (csim::Computer const computer : csim::computers()) {
		csim::ComputerData const & data = csim::computer_data(computer);
		CAPTURE(data.name);

		// -- one to a building, inside it, on a network of its own
		CHECK(std::ranges::contains(fitted, data.site));
		CHECK(csim::world_site_contains(data.site, data.position));
		CHECK(csim::computer_at(data.position) == computer);
		REQUIRE(data.network.has_value());
		CHECK(
			csim::computer_network_data(*data.network).computers
				== std::vector<csim::Computer> { computer }
		);

		// -- its cameras inside too, each seeing where it looks
		std::vector<csim::Camera> const cameras = (
			csim::computer_cameras(computer)
		);
		CHECK(cameras.size() <= csim::skCamerasPerBuildingMax);
		watched += cameras.empty() ? 0u : 1u;
		for (csim::Camera const camera : cameras) {
			csim::CameraData const & seen = csim::camera_data(camera);
			CHECK(seen.computer == computer);
			CHECK(seen.quality == 1.0f);
			CHECK(csim::world_site_contains(data.site, seen.position));
			CHECK(seen.range > 0);
			csim::ZonePosition const ahead {
				seen.position.zone,
				{
					seen.position.position.x
						+ static_cast<i32>(std::round(seen.facing.x * 2.0f)),
					seen.position.position.y
						+ static_cast<i32>(std::round(seen.facing.y * 2.0f)),
				},
			};
			CHECK(csim::camera_covers(camera, ahead));
			csim::ZonePosition const behind {
				seen.position.zone,
				{
					seen.position.position.x
						- static_cast<i32>(std::round(seen.facing.x * 2.0f)),
					seen.position.position.y
						- static_cast<i32>(std::round(seen.facing.y * 2.0f)),
				},
			};
			CHECK(!csim::camera_covers(camera, behind));
		}
	}
	CHECK(watched * 10u >= csim::computers().size() * 9u);

	// -- and gone with the town
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(csim::computers().empty());
	CHECK(csim::cameras().empty());
}
