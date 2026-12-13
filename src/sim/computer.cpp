#include <sim/computer.hpp>

#include <sim/door.hpp>
#include <sim/workplace.hpp>
#include <sim/zone-region.hpp>
#include <sim/zone.hpp>

#include <algorithm>
#include <cmath>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplComputers {
	// each kind by id, which is its index plus one
	std::vector<csim::ComputerNetwork> networks;
	std::vector<csim::ComputerNetworkData> networkData;
	std::vector<csim::Computer> computers;
	std::vector<csim::ComputerData> computerData;
	std::vector<csim::Camera> cameras;
	std::vector<csim::CameraData> cameraData;
};

static
auto impl_computers() -> ImplComputers &
{
	static ImplComputers sComputers {};
	return sComputers;
}

static
auto impl_index(u64 const id, usize const count) -> usize
{
	SRAT_ASSERT(id > 0u && id <= count);
	return static_cast<usize>(id - 1u);
}

static
auto impl_network_create(std::string name) -> csim::ComputerNetwork
{
	ImplComputers & all = impl_computers();
	csim::ComputerNetwork const network { all.networks.size() + 1u };
	all.networks.emplace_back(network);
	all.networkData.emplace_back(
		csim::ComputerNetworkData { .name = std::move(name), .computers = {} }
	);
	return network;
}

static
auto impl_computer_create(
	std::string name,
	csim::WorldSite const site,
	csim::ZonePosition const position,
	csim::ComputerNetwork const network
) -> csim::Computer
{
	ImplComputers & all = impl_computers();
	csim::Computer const computer { all.computers.size() + 1u };
	all.computers.emplace_back(computer);
	all.computerData.emplace_back(
		csim::ComputerData {
			.name = std::move(name),
			.site = site,
			.position = position,
			.network = network,
			.devices = {},
		}
	);
	all.networkData[impl_index(network.id, all.networks.size())]
		.computers.emplace_back(computer);
	return computer;
}

static
auto impl_camera_create(csim::CameraData data) -> csim::Camera
{
	ImplComputers & all = impl_computers();
	csim::Camera const camera { all.cameras.size() + 1u };
	all.cameras.emplace_back(camera);
	usize const owner = impl_index(data.computer.id, all.computers.size());
	all.computerData[owner].devices.emplace_back(
		csim::ComputerDevice {
			.kind = csim::ComputerDeviceKind::Camera,
			.id = camera.id,
		}
	);
	all.cameraData.emplace_back(std::move(data));
	return camera;
}

// returns true if something can stand on the tile, and it is in the region
static
auto impl_tile_fits(
	csim::ZoneRegion const region,
	csim::ZonePosition const & tile
) -> bool
{
	return (
		csim::zone_region_contains(region, tile)
		&& csim::tile_standable(csim::zone_tile(tile.zone, tile.position))
		&& !csim::door_at(tile)
	);
}

// returns the first tile something can stand on in the region, row by row
static
auto impl_region_first_tile(
	csim::ZoneRegion const region
) -> std::optional<csim::ZonePosition>
{
	csim::Zone const zone = csim::zone_region_zone(region);
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			csim::ZonePosition const tile { zone, { x, y } };
			if (impl_tile_fits(region, tile)) { return tile; }
		}
	}
	return std::nullopt;
}

static
auto impl_area_tiles(csim::ZoneRegion const region) -> i32
{
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	return (
		(bounds.max.x - bounds.min.x + 1) * (bounds.max.y - bounds.min.y + 1)
	);
}

// the corner of an area a camera hangs in, and where it looks
struct ImplMount {
	csim::ZonePosition position;
	f32v2 facing;
	i32 range;
};

// returns the corner of the area furthest from the point, a little in if the
//   corner itself is taken, looking at the middle of the area
static
auto impl_mount(
	csim::ZoneRegion const region,
	i32v2 const awayFrom
) -> std::optional<ImplMount>
{
	csim::Zone const zone = csim::zone_region_zone(region);
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	std::array<i32v2, 4u> corners {{
		bounds.min,
		{ bounds.max.x, bounds.min.y },
		{ bounds.min.x, bounds.max.y },
		bounds.max,
	}};
	auto const distance = [&](i32v2 const corner) {
		i32v2 const offset = corner - awayFrom;
		return offset.x * offset.x + offset.y * offset.y;
	};
	std::ranges::stable_sort(corners, std::greater {}, distance);
	f32v2 const middle {
		static_cast<f32>(bounds.min.x + bounds.max.x) * 0.5f,
		static_cast<f32>(bounds.min.y + bounds.max.y) * 0.5f,
	};
	for (i32v2 const corner : corners) {
		i32v2 const inward {
			corner.x == bounds.min.x ? 1 : -1,
			corner.y == bounds.min.y ? 1 : -1,
		};
		for (i32 step = 0; step < 3; ++step) {
			csim::ZonePosition const tile {
				zone,
				corner + inward * i32v2 { step, step },
			};
			if (!impl_tile_fits(region, tile)) { continue; }
			f32v2 const toward = middle - f32v2 {
				static_cast<f32>(tile.position.x),
				static_cast<f32>(tile.position.y),
			};
			f32 const length = (
				std::sqrt(toward.x * toward.x + toward.y * toward.y)
			);
			f32v2 const facing = (
				length > 0.0f
				? toward / length
				: f32v2 {
					static_cast<f32>(inward.x) * 0.70710678f,
					static_cast<f32>(inward.y) * 0.70710678f,
				}
			);
			i32 const across = std::max(
				bounds.max.x - bounds.min.x,
				bounds.max.y - bounds.min.y
			);
			return ImplMount {
				.position = tile,
				.facing = facing,
				.range = std::min(across + 2, csim::skCameraRangeMax),
			};
		}
	}
	return std::nullopt;
}

// the smallest room worth a camera, in tiles of its bounds, and the size past
//   which a room gets a second camera in the other corner
static constexpr i32 skImplCameraAreaLeast = 12;
static constexpr i32 skImplCameraAreaSecond = 120;

// returns the order rooms are watched in: the way in first, then the biggest
static
auto impl_area_priority(csim::WorldSiteAreaRole const role) -> i32
{
	switch (role) {
		case csim::WorldSiteAreaRole::Entrance: return 0;
		case csim::WorldSiteAreaRole::General: return 1;
		case csim::WorldSiteAreaRole::Desks: return 2;
		case csim::WorldSiteAreaRole::Stairwell:
		case csim::WorldSiteAreaRole::Bedroom:
			break;
	}
	return -1;
}

// gives the building a computer, on a network of its own, and cameras
static
auto impl_install(
	csim::WorldSite const site,
	std::string_view const name
) -> void
{
	srat::slice<csim::WorldSiteArea const> const areas = (
		csim::world_site_areas(site)
	);
	if (areas.empty()) { return; }

	// -- the computer, at the desks if there are any
	csim::ZoneRegion desk = areas[0].region;
	for (csim::WorldSiteArea const & area : areas) {
		if (area.role == csim::WorldSiteAreaRole::Desks) {
			desk = area.region;
			break;
		}
	}
	std::optional<csim::ZonePosition> const spot = (
		impl_region_first_tile(desk)
	);
	if (!spot) { return; }
	csim::ComputerNetwork const network = (
		impl_network_create(std::format("{} network", name))
	);
	csim::Computer const computer = impl_computer_create(
		std::format("{} computer", name),
		site,
		*spot,
		network
	);

	// -- the rooms to watch, the way in first, then the biggest
	std::vector<csim::WorldSiteArea> watched {};
	for (csim::WorldSiteArea const & area : areas) {
		if (impl_area_priority(area.role) < 0) { continue; }
		if (impl_area_tiles(area.region) < skImplCameraAreaLeast) { continue; }
		watched.emplace_back(area);
	}
	std::ranges::stable_sort(
		watched,
		[](csim::WorldSiteArea const & a, csim::WorldSiteArea const & b) {
			i32 const pa = impl_area_priority(a.role);
			i32 const pb = impl_area_priority(b.role);
			if (pa != pb) { return pa < pb; }
			return impl_area_tiles(a.region) > impl_area_tiles(b.region);
		}
	);

	// -- a camera in the corner of each, looking back at the door
	srat::slice<csim::Door const> const doors = csim::site_doors(site);
	u32 count = 0u;
	auto const mount = [&](
		csim::WorldSiteArea const & area,
		i32v2 const awayFrom
	) -> std::optional<i32v2> {
		if (count >= csim::skCamerasPerBuildingMax) { return std::nullopt; }
		std::optional<ImplMount> const at = impl_mount(area.region, awayFrom);
		if (!at || csim::camera_at(at->position)) { return std::nullopt; }
		count += 1u;
		(void)impl_camera_create(
			csim::CameraData {
				.name = std::format("{} camera {}", name, count),
				.computer = computer,
				.site = site,
				.position = at->position,
				.facing = at->facing,
				.fieldOfView = csim::skCameraFieldOfView,
				.range = at->range,
			}
		);
		return at->position.position;
	};
	for (csim::WorldSiteArea const & area : watched) {
		i32bbox2 const bounds = csim::zone_region_bounds(area.region);
		i32v2 door = bounds.min;
		for (csim::Door const each : doors) {
			csim::ZonePosition const & tile = csim::door_data(each).tile;
			if (tile.zone.id == csim::zone_region_zone(area.region).id) {
				door = tile.position;
				break;
			}
		}
		std::optional<i32v2> const first = mount(area, door);
		if (first && impl_area_tiles(area.region) >= skImplCameraAreaSecond) {
			(void)mount(area, *first);
		}
	}
}

// -----------------------------------------------------------------------------
// -- install
// -----------------------------------------------------------------------------

auto csim::computers_install() -> void
{
	std::vector<WorldSite> done {};
	for (Workplace const workplace : workplaces()) {
		WorkplaceKind const kind = workplace_kind(workplace);
		bool const fitted = (
			kind == WorkplaceKind::Office
			|| kind == WorkplaceKind::Store
			|| kind == WorkplaceKind::Tavern
		);
		if (!fitted) { continue; }
		WorldSite const site = workplace_site(workplace);
		if (std::ranges::contains(done, site)) { continue; }
		done.emplace_back(site);
		impl_install(site, workplace_name(workplace));
	}
}

auto csim::computers_clear() -> void
{
	impl_computers() = {};
}

// -----------------------------------------------------------------------------
// -- networks
// -----------------------------------------------------------------------------

auto csim::computer_networks() -> srat::slice<ComputerNetwork const>
{
	std::vector<ComputerNetwork> const & all = impl_computers().networks;
	return { all.data(), all.size() };
}

auto csim::computer_network_data(
	ComputerNetwork const network
) -> ComputerNetworkData const &
{
	ImplComputers const & all = impl_computers();
	return all.networkData[impl_index(network.id, all.networks.size())];
}

// -----------------------------------------------------------------------------
// -- computers
// -----------------------------------------------------------------------------

auto csim::computers() -> srat::slice<Computer const>
{
	std::vector<Computer> const & all = impl_computers().computers;
	return { all.data(), all.size() };
}

auto csim::computer_valid(Computer const computer) -> bool
{
	return computer.id > 0u && computer.id <= impl_computers().computers.size();
}

auto csim::computer_data(Computer const computer) -> ComputerData const &
{
	ImplComputers const & all = impl_computers();
	return all.computerData[impl_index(computer.id, all.computers.size())];
}

auto csim::computer_at(
	ZonePosition const & position
) -> std::optional<Computer>
{
	ImplComputers const & all = impl_computers();
	for (usize index = 0u; index < all.computers.size(); ++index) {
		if (all.computerData[index].position == position) {
			return all.computers[index];
		}
	}
	return std::nullopt;
}

auto csim::computer_cameras(Computer const computer) -> std::vector<Camera>
{
	ComputerData const & data = computer_data(computer);
	std::vector<Computer> joined { computer };
	if (data.network) {
		joined = computer_network_data(*data.network).computers;
	}
	std::vector<Camera> found {};
	for (Computer const each : joined) {
		for (ComputerDevice const & device : computer_data(each).devices) {
			if (device.kind != ComputerDeviceKind::Camera) { continue; }
			found.emplace_back(Camera { device.id });
		}
	}
	return found;
}

// -----------------------------------------------------------------------------
// -- cameras
// -----------------------------------------------------------------------------

auto csim::cameras() -> srat::slice<Camera const>
{
	std::vector<Camera> const & all = impl_computers().cameras;
	return { all.data(), all.size() };
}

auto csim::camera_valid(Camera const camera) -> bool
{
	return camera.id > 0u && camera.id <= impl_computers().cameras.size();
}

auto csim::camera_data(Camera const camera) -> CameraData const &
{
	ImplComputers const & all = impl_computers();
	return all.cameraData[impl_index(camera.id, all.cameras.size())];
}

auto csim::camera_at(ZonePosition const & position) -> std::optional<Camera>
{
	ImplComputers const & all = impl_computers();
	for (usize index = 0u; index < all.cameras.size(); ++index) {
		if (all.cameraData[index].position == position) {
			return all.cameras[index];
		}
	}
	return std::nullopt;
}

auto csim::camera_quality_set(Camera const camera, f32 const quality) -> void
{
	ImplComputers & all = impl_computers();
	all.cameraData[impl_index(camera.id, all.cameras.size())].quality = (
		std::clamp(quality, 0.0f, 1.0f)
	);
}

auto csim::camera_covers(
	Camera const camera,
	ZonePosition const & tile
) -> bool
{
	CameraData const & data = camera_data(camera);
	if (tile.zone.id != data.position.zone.id) { return false; }
	i32v2 const offset = tile.position - data.position.position;
	if (offset.x == 0 && offset.y == 0) { return true; }
	f32 const x = static_cast<f32>(offset.x);
	f32 const y = static_cast<f32>(offset.y);
	f32 const length = std::sqrt(x * x + y * y);
	if (length > static_cast<f32>(data.range)) { return false; }
	f32 const along = (x * data.facing.x + y * data.facing.y) / length;
	return along >= std::cos(data.fieldOfView * 0.5f);
}
