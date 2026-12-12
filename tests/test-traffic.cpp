#include <sim/traffic.hpp>
#include <sim/vehicle.hpp>

#include <doctest/doctest.h>

#include <vector>

// a straight road with nothing on it
struct TestRoad {
	csim::Zone zone;
	csim::VehicleRoute route;
};

static
auto test_road_create() -> TestRoad
{
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "road",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 200u, 40u },
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Asphalt,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	csim::VehicleRoute route { .tiles = {}, .loops = false };
	for (i32 x = 0; x < 190; ++x) { route.tiles.emplace_back(i32v2 { x, 10 }); }
	return { .zone = zone, .route = route };
}

static
auto test_vehicle(
	TestRoad const & road,
	csim::VehicleRoute const & route,
	u32 const cursor,
	u32 const braking
) -> csim::Vehicle
{
	csim::Vehicle const vehicle = csim::vehicle_create(
		csim::VehicleCreateInfo {
			.name = "car",
			.zone = road.zone,
			.cars = 1u,
			.topSpeed = 64u,
			.acceleration = 16u,
			.braking = braking,
		}
	);
	csim::vehicle_route_set(vehicle, route, cursor);
	csim::vehicle_store(vehicle, false);
	csim::vehicle_order_set(
		vehicle,
		csim::VehicleOrder { .speed = 64u, .stopAt = std::nullopt }
	);
	return vehicle;
}

static
auto test_drive(u64 const from, u64 const ticks) -> void
{
	for (u64 tick = from; tick < from + ticks; ++tick) {
		csim::traffic_drive(csim::TrafficDriveInfo { .timestamp = { tick } });
	}
}

static
auto test_road_destroy(
	TestRoad const & road,
	std::vector<csim::Vehicle> const & all
) -> void
{
	for (csim::Vehicle const vehicle : all) { csim::vehicle_destroy(vehicle); }
	csim::traffic_clear();
	csim::zone_destroy(road.zone);
}

TEST_CASE("traffic [speeds up, then brakes to stop where told]") {
	// arrange
	TestRoad const road = test_road_create();
	csim::Vehicle const car = test_vehicle(road, road.route, 0u, 16u);
	csim::vehicle_order_set(
		car,
		csim::VehicleOrder { .speed = 64u, .stopAt = 100u }
	);

	// act
	test_drive(0u, 1u);
	u32 const first = csim::vehicle_data(car).speed;
	test_drive(1u, 3u);
	u32 const later = csim::vehicle_data(car).speed;
	test_drive(4u, 100u);

	// check
	CHECK(first == 16u);
	CHECK(later == 64u);
	CHECK(csim::vehicle_data(car).cursor == 100u);
	CHECK(csim::vehicle_data(car).speed == 0u);
	CHECK(csim::traffic_contacts().empty());

	test_road_destroy(road, { car });
}

TEST_CASE("traffic [keeps clear of whatever stands ahead]") {
	// arrange
	TestRoad const road = test_road_create();
	csim::Vehicle const ahead = test_vehicle(road, road.route, 60u, 16u);
	csim::vehicle_order_set(ahead, csim::VehicleOrder { .speed = 0u });
	csim::Vehicle const behind = test_vehicle(road, road.route, 0u, 16u);

	// act
	test_drive(0u, 100u);

	// check
	u32 const gap = (
		csim::vehicle_data(ahead).cursor - csim::vehicle_data(behind).cursor
	);
	CHECK(gap >= static_cast<u32>(csim::skVehicleCarSize));
	CHECK(csim::vehicle_data(behind).speed == 0u);
	CHECK(csim::traffic_contacts().empty());

	// -- and goes on once it moves
	csim::vehicle_order_set(ahead, csim::VehicleOrder { .speed = 64u });
	u32 const waited = csim::vehicle_data(behind).cursor;
	test_drive(100u, 10u);
	CHECK(csim::vehicle_data(behind).cursor > waited);

	test_road_destroy(road, { ahead, behind });
}

TEST_CASE("traffic [runs into what it can't stop for]") {
	// arrange
	// -- up to speed with hardly any brakes
	TestRoad const road = test_road_create();
	csim::Vehicle const car = test_vehicle(road, road.route, 0u, 1u);
	test_drive(0u, 6u);
	REQUIRE(csim::vehicle_data(car).speed == 64u);

	// -- when something ends up right in front of it
	u32 const cursor = csim::vehicle_data(car).cursor;
	csim::Vehicle const parked = (
		test_vehicle(road, road.route, cursor + 10u, 16u)
	);
	csim::vehicle_order_set(parked, csim::VehicleOrder { .speed = 0u });

	// act
	test_drive(6u, 5u);

	// check
	REQUIRE_FALSE(csim::traffic_contacts().empty());
	csim::TrafficContact const & contact = csim::traffic_contacts().back();
	CHECK(contact.vehicle == car);
	CHECK(contact.other == parked);
	CHECK(contact.speed > 0u);

	test_road_destroy(road, { car, parked });
}

TEST_CASE("traffic [a broken down vehicle stops where it is]") {
	TestRoad const road = test_road_create();
	csim::Vehicle const car = test_vehicle(road, road.route, 0u, 16u);
	test_drive(0u, 5u);
	csim::vehicle_condition_set(car, csim::VehicleCondition::BrokenDown);
	test_drive(5u, 10u);
	u32 const stuck = csim::vehicle_data(car).cursor;
	test_drive(15u, 10u);
	CHECK(csim::vehicle_data(car).cursor == stuck);
	CHECK(csim::vehicle_data(car).speed == 0u);
	test_road_destroy(road, { car });
}

TEST_CASE("traffic [one vehicle at a time where routes cross]") {
	// arrange
	// -- one going across, the other down through the middle of it
	TestRoad const road = test_road_create();
	csim::VehicleRoute down { .tiles = {}, .loops = false };
	for (i32 y = 0; y < 36; ++y) { down.tiles.emplace_back(i32v2 { 60, y }); }
	csim::Vehicle const across = test_vehicle(road, road.route, 40u, 16u);
	csim::Vehicle const crossing = test_vehicle(road, down, 0u, 16u);

	// act
	// -- never both in the middle
	bool together = false;
	for (u64 tick = 0u; tick < 60u; ++tick) {
		test_drive(tick, 1u);
		auto const overlaps = [&](csim::Vehicle const vehicle) {
			i32v2 const at = csim::vehicle_car_position(
				vehicle,
				csim::vehicle_data(vehicle).cursor,
				0u
			);
			return (
				at.x + csim::skVehicleCarSize > 60
				&& at.x < 60 + csim::skVehicleCarSize
				&& at.y + csim::skVehicleCarSize > 10
				&& at.y < 10 + csim::skVehicleCarSize
			);
		};
		together = together || (overlaps(across) && overlaps(crossing));
	}

	// check
	CHECK_FALSE(together);
	CHECK(csim::traffic_contacts().empty());
	CHECK(csim::vehicle_data(across).cursor > 70u);
	CHECK(csim::vehicle_data(crossing).cursor > 20u);

	test_road_destroy(road, { across, crossing });
}
