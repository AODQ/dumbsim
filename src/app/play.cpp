#include <app/play.hpp>

#include <render/characters.hpp>
#include <render/transit.hpp>
#include <render/vehicle.hpp>
#include <sim/character.hpp>
#include <sim/delivery.hpp>
#include <sim/door.hpp>
#include <sim/parcel.hpp>

#include <cmath>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// thickness of the slab each floor has, in meters
static constexpr f32 skImplPlayLevelHeight = csim::skPlayLevelHeight;
static constexpr f32 skImplPlaySlab = 0.15f;
// fraction of a level that waist high tiles, sills and glass start and end at
static constexpr f32 skImplPlayWaist = 0.45f;
static constexpr f32 skImplPlayHeader = 0.8f;
// strength of the light a window of the ground floor spills outside
static constexpr f32 skImplPlayWindowEmit = 0.7f;
// share of a van's length, from the front, that is its windowed cab
static constexpr f32 skImplPlayVanCabin = 0.35f;

// returns the color the material is drawn in
static
auto impl_play_color(csim::TileMaterial const material) -> f32v3
{
	switch (material) {
		case csim::TileMaterial::Asphalt: return { 0.24f, 0.24f, 0.26f };
		case csim::TileMaterial::Concrete: return { 0.58f, 0.58f, 0.57f };
		case csim::TileMaterial::Wood: return { 0.60f, 0.42f, 0.24f };
		case csim::TileMaterial::Brick: return { 0.63f, 0.28f, 0.22f };
		case csim::TileMaterial::Glass: return { 0.55f, 0.75f, 0.86f };
		case csim::TileMaterial::Grass: return { 0.31f, 0.55f, 0.27f };
		case csim::TileMaterial::Crosswalk: return { 0.80f, 0.80f, 0.78f };
		case csim::TileMaterial::Lawn: return { 0.38f, 0.62f, 0.30f };
		case csim::TileMaterial::Hedge: return { 0.18f, 0.40f, 0.18f };
		case csim::TileMaterial::Chainlink: return { 0.66f, 0.68f, 0.70f };
		case csim::TileMaterial::Soil: return { 0.45f, 0.33f, 0.21f };
		case csim::TileMaterial::Water: return { 0.25f, 0.45f, 0.75f };
		case csim::TileMaterial::Parking: return { 0.30f, 0.30f, 0.32f };
		case csim::TileMaterial::Plaster: return { 0.86f, 0.82f, 0.72f };
		case csim::TileMaterial::Stone: return { 0.62f, 0.62f, 0.58f };
		case csim::TileMaterial::Steel: return { 0.45f, 0.53f, 0.63f };
		case csim::TileMaterial::Carpet: return { 0.40f, 0.42f, 0.58f };
		case csim::TileMaterial::Tiles: return { 0.74f, 0.78f, 0.76f };
	}
	return { 1.0f, 0.0f, 1.0f };
}

// returns how tall the solid part of the tile is above its level, in meters,
//   or zero when it is open or out of the zone
static
auto impl_play_solid(
	csim::Zone const zone,
	i32v2 const local
) -> f32
{
	if (!csim::zone_contains(zone, local)) { return 0.0f; }
	csim::Tile const tile = csim::zone_tile(zone, local);
	switch (tile.kind) {
		case csim::TileKind::Wall: {
			// -- water lies flat
			if (tile.height == csim::TileHeight::Flat) { return 0.0f; }
			bool const waist = tile.height == csim::TileHeight::Waist;
			return skImplPlayLevelHeight * (waist ? skImplPlayWaist : 1.0f);
		}
		case csim::TileKind::Floor: {
			switch (tile.height) {
				case csim::TileHeight::Flat: return 0.0f;
				case csim::TileHeight::Waist:
					return skImplPlayLevelHeight * skImplPlayWaist;
				case csim::TileHeight::Full: return skImplPlayLevelHeight;
			}
			return 0.0f;
		}
		default: return 0.0f;
	}
}

// returns true if the tile has nothing to stand on
static
auto impl_play_void(
	csim::Zone const zone,
	i32v2 const local
) -> bool
{
	if (!csim::zone_contains(zone, local)) { return true; }
	return csim::zone_tile(zone, local).kind == csim::TileKind::Gap;
}

// what a tile is to the walls around it
enum class ImplPlayClass : u8 {
	Wall,
	Indoor,
	Outdoor,
};

static
auto impl_play_class(
	csim::Zone const zone,
	i32v2 const local
) -> ImplPlayClass
{
	if (!csim::zone_contains(zone, local)) { return ImplPlayClass::Outdoor; }
	csim::Tile const tile = csim::zone_tile(zone, local);
	switch (tile.kind) {
		case csim::TileKind::Wall:
		case csim::TileKind::Door:
		case csim::TileKind::Window:
			return ImplPlayClass::Wall;
		case csim::TileKind::Floor:
			return (
				csim::tile_material_indoor(tile.material)
				? ImplPlayClass::Indoor
				: ImplPlayClass::Outdoor
			);
		default: return ImplPlayClass::Outdoor;
	}
}

static constexpr i32v2 skImplPlaySides[4] = {
	{ -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 },
};
// faces of the sides in the order of the sides
static constexpr u8 skImplPlaySideBits[4] = { 0x01, 0x02, 0x10, 0x20 };

// returns the direction a wall faces out of its building, of length one, or
//   zero when it has a room on both sides or none
static
auto impl_play_outward(
	csim::Zone const zone,
	i32v2 const local
) -> f32v2
{
	f32v2 sum { 0.0f, 0.0f };
	for (u32 side = 0u; side < 4u; ++side) {
		i32v2 const step = skImplPlaySides[side];
		ImplPlayClass const kind = impl_play_class(
			zone, { local.x + step.x, local.y + step.y }
		);
		f32 const sign = (
			kind == ImplPlayClass::Outdoor ? 1.0f
			: kind == ImplPlayClass::Indoor ? -1.0f
			: 0.0f
		);
		sum.x += sign * static_cast<f32>(step.x);
		sum.y += sign * static_cast<f32>(step.y);
	}
	f32 const length = std::hypot(sum.x, sum.y);
	if (length < 0.001f) { return { 0.0f, 0.0f }; }
	return { sum.x / length, sum.y / length };
}

// adds a box over the tile from one height to another, leaving out side faces
//   that sit against something solid at least as tall. walls are cut away by
//   the way they face, and faces against a room or glass are lit from inside
static
auto impl_play_box(
	std::vector<csim::ViewportBox> & out,
	csim::Zone const zone,
	i32v2 const local,
	f32 const base,
	f32 const low,
	f32 const high,
	f32v3 const color,
	bool const top,
	bool const wall,
	bool const glass = false
) -> void
{
	// -- sides, in the order of the viewport's faces
	u8 faces = top ? csim::skViewportFaceTop : 0x00;
	u8 indoor = (
		impl_play_class(zone, local) == ImplPlayClass::Indoor
		? csim::skViewportFaceTop : 0x00
	);
	for (u32 side = 0u; side < 4u; ++side) {
		i32v2 const step = skImplPlaySides[side];
		i32v2 const across { local.x + step.x, local.y + step.y };
		f32 const solid = base + impl_play_solid(zone, across);
		bool const gap = low < 0.0f && impl_play_void(zone, across);
		if (solid < base + high || gap) { faces |= skImplPlaySideBits[side]; }
		if (impl_play_class(zone, across) == ImplPlayClass::Indoor) {
			indoor |= skImplPlaySideBits[side];
		}
	}
	if (glass) { indoor = csim::skViewportFacesAll; }
	if (faces == 0x00) { return; }

	// -- tile corner in the world
	i32v2 const origin = csim::zone_world_origin(zone);
	f32 const size = csim::skTileSizeMeters;
	f32 const x = static_cast<f32>(origin.x + local.x) * size;
	f32 const z = static_cast<f32>(origin.y + local.y) * size;
	out.push_back(
		csim::ViewportBox {
			.min = { x, base + low, z },
			.max = { x + size, base + high, z + size },
			.color = color,
			.faces = faces,
			.wall = wall,
			.outward = wall ? impl_play_outward(zone, local) : f32v2 {},
			.indoor = indoor,
			.building = 0u,
			.emit = (
				glass && csim::zone_level(zone) == 0 ? skImplPlayWindowEmit : 0.0f
			),
			.glass = glass,
		}
	);
}

// returns true if a zone on the level has something to stand on at the tile
static
auto impl_play_covered(
	srat::slice<csim::Zone const> const zones,
	i32 const level,
	i32v2 const world
) -> bool
{
	for (usize index = 0u; index < zones.size(); ++index) {
		csim::Zone const zone = zones[index];
		if (csim::zone_level(zone) != level) { continue; }
		i32v2 const local = csim::zone_world_to_local(zone, world);
		if (!csim::zone_contains(zone, local)) { continue; }
		if (csim::zone_tile(zone, local).kind != csim::TileKind::Gap) {
			return true;
		}
	}
	return false;
}

// returns true if a zone on the level has a wall as tall as the level at the
//   tile
static
auto impl_play_walled(
	srat::slice<csim::Zone const> const zones,
	i32 const level,
	i32v2 const world
) -> bool
{
	for (usize index = 0u; index < zones.size(); ++index) {
		csim::Zone const zone = zones[index];
		if (csim::zone_level(zone) != level) { continue; }
		i32v2 const local = csim::zone_world_to_local(zone, world);
		if (!csim::zone_contains(zone, local)) { continue; }
		if (impl_play_solid(zone, local) >= skImplPlayLevelHeight) {
			return true;
		}
	}
	return false;
}

// returns the color of a roof over a room floored with the material
static
auto impl_play_roof_color(csim::TileMaterial const material) -> f32v3
{
	switch (material) {
		// -- clay tiles over homes and taverns
		case csim::TileMaterial::Wood: return { 0.55f, 0.27f, 0.20f };
		// -- slate over offices and hotels
		case csim::TileMaterial::Carpet: return { 0.28f, 0.31f, 0.38f };
		// -- green copper over shops
		case csim::TileMaterial::Tiles: return { 0.30f, 0.48f, 0.42f };
		default: break;
	}
	return { 0.36f, 0.22f, 0.20f };
}

// returns the floor of the room under a roof tile: the tile's own, or for a
//   wall, that of a room beside it
static
auto impl_play_roof_floor(
	csim::Zone const zone,
	i32v2 const local
) -> csim::TileMaterial
{
	csim::TileMaterial const own = csim::zone_tile(zone, local).material;
	if (csim::tile_material_indoor(own)) { return own; }
	srat::array<i32v2, 4> const steps {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	}};
	for (i32v2 const step : steps) {
		i32v2 const beside = local + step;
		if (!csim::zone_contains(zone, beside)) { continue; }
		csim::TileMaterial const floor = csim::zone_tile(zone, beside).material;
		if (csim::tile_material_indoor(floor)) { return floor; }
	}
	return own;
}

// adds an opaque roof over each room tile that has no floor above it
static
auto impl_play_roofs(
	std::vector<csim::ViewportBox> & out,
	srat::slice<csim::Zone const> const zones,
	csim::Zone const zone
) -> void
{
	i32 const level = csim::zone_level(zone);
	u32v2 const dim = csim::zone_dim(zone);
	i32v2 const origin = csim::zone_world_origin(zone);
	f32 const size = csim::skTileSizeMeters;
	f32 const base = static_cast<f32>(level + 1) * skImplPlayLevelHeight;
	for (i32 y = 0; y < static_cast<i32>(dim.y); ++y) {
		for (i32 x = 0; x < static_cast<i32>(dim.x); ++x) {
			i32v2 const local { x, y };
			if (csim::zone_tile(zone, local).kind == csim::TileKind::Gap) {
				continue;
			}
			bool const room = (
				impl_play_class(zone, local) != ImplPlayClass::Outdoor
			);
			if (!room) { continue; }
			i32v2 const world { origin.x + x, origin.y + y };
			if (impl_play_covered(zones, level + 1, world)) { continue; }
			f32v3 const color = (
				impl_play_roof_color(impl_play_roof_floor(zone, local))
			);
			f32 const px = static_cast<f32>(world.x) * size;
			f32 const pz = static_cast<f32>(world.y) * size;
			out.push_back(
				csim::ViewportBox {
					.min = { px, base, pz },
					.max = { px + size, base + skImplPlaySlab, pz + size },
					.color = color,
					.faces = csim::skViewportFaceTop,
					.wall = false,
					.outward = {},
					.indoor = 0x00,
					.building = 0u,
					.emit = 0.0f,
					.glass = false,
				}
			);
		}
	}
}

// returns the key of a tile of the world
static
auto impl_play_key(i32v2 const world) -> u64
{
	return (
		(static_cast<u64>(world.x + 100000) << 32)
		| static_cast<u64>(world.y + 100000)
	);
}

static
auto impl_play_root(
	std::unordered_map<u64, u64> & parent,
	u64 const key
) -> u64
{
	u64 root = key;
	while (parent[root] != root) { root = parent[root]; }
	u64 at = key;
	while (parent[at] != root) {
		u64 const next = parent[at];
		parent[at] = root;
		at = next;
	}
	return root;
}

// returns the building of each tile that is a room or the wall around one,
//   tiles that touch inside a zone, or that share a tile on any floor,
//   being the same building. ids start at one
static
auto impl_play_buildings(
	srat::slice<csim::Zone const> const zones
) -> std::unordered_map<u64, u32>
{
	std::unordered_map<u64, u64> parent;
	for (usize index = 0u; index < zones.size(); ++index) {
		csim::Zone const zone = zones[index];
		u32v2 const dim = csim::zone_dim(zone);
		i32v2 const origin = csim::zone_world_origin(zone);
		for (i32 y = 0; y < static_cast<i32>(dim.y); ++y) {
			for (i32 x = 0; x < static_cast<i32>(dim.x); ++x) {
				csim::Tile const tile = csim::zone_tile(zone, { x, y });
				if (tile.kind == csim::TileKind::Gap) { continue; }
				if (impl_play_class(zone, { x, y }) == ImplPlayClass::Outdoor) {
					continue;
				}
				bool const fence = (
					tile.kind == csim::TileKind::Wall
					&& tile.height == csim::TileHeight::Waist
				);
				if (fence) { continue; }
				u64 const key = impl_play_key({ origin.x + x, origin.y + y });
				parent.emplace(key, key);
			}
		}
	}
	// -- tiles join their neighbors within a zone, and floors that share a
	//    tile; rooms of different zones that only touch stay apart
	for (usize index = 0u; index < zones.size(); ++index) {
		csim::Zone const zone = zones[index];
		u32v2 const dim = csim::zone_dim(zone);
		i32v2 const origin = csim::zone_world_origin(zone);
		for (i32 y = 0; y < static_cast<i32>(dim.y); ++y) {
			for (i32 x = 0; x < static_cast<i32>(dim.x); ++x) {
				u64 const key = impl_play_key({ origin.x + x, origin.y + y });
				if (!parent.contains(key)) { continue; }
				for (u32 side = 0u; side < 4u; ++side) {
					i32v2 const step = skImplPlaySides[side];
					i32v2 const local { x + step.x, y + step.y };
					if (
						local.x < 0 || local.y < 0
						|| local.x >= static_cast<i32>(dim.x)
						|| local.y >= static_cast<i32>(dim.y)
					) { continue; }
					csim::Tile const tile = csim::zone_tile(zone, local);
					if (tile.kind == csim::TileKind::Gap) { continue; }
					u64 const other = impl_play_key(
						{ origin.x + local.x, origin.y + local.y }
					);
					if (!parent.contains(other)) { continue; }
					if (
						impl_play_class(zone, local) == ImplPlayClass::Outdoor
					) { continue; }
					if (
						tile.kind == csim::TileKind::Wall
						&& tile.height == csim::TileHeight::Waist
					) { continue; }
					parent[impl_play_root(parent, key)] = (
						impl_play_root(parent, other)
					);
				}
			}
		}
	}
	std::vector<u64> keys;
	for (auto const & entry : parent) { keys.push_back(entry.first); }
	std::unordered_map<u64, u32> ids;
	std::unordered_map<u64, u32> result;
	for (u64 const key : keys) {
		u64 const root = impl_play_root(parent, key);
		auto const found = ids.emplace(root, static_cast<u32>(ids.size()) + 1u);
		result[key] = found.first->second;
	}
	return result;
}

// steps in a flight of stairs, and how much of a tile wide it is
static constexpr u32 skImplPlayStairSteps = 6u;
static constexpr f32 skImplPlayStairWidth = 0.5f;

// adds a narrow see through flight of steps over every stair tile of the zone
//   that leads up, rising to the floor above
static
auto impl_play_stairs(
	std::vector<csim::ViewportBox> & out,
	csim::Zone const zone
) -> void
{
	i32 const level = csim::zone_level(zone);
	f32 const base = static_cast<f32>(level) * skImplPlayLevelHeight;
	f32 const size = csim::skTileSizeMeters;
	f32 const rise = skImplPlayLevelHeight / static_cast<f32>(
		skImplPlayStairSteps
	);
	f32 const tread = size / static_cast<f32>(skImplPlayStairSteps);
	f32 const inset = size * (1.0f - skImplPlayStairWidth) * 0.5f;
	i32v2 const origin = csim::zone_world_origin(zone);
	for (csim::ZoneLink const & link : csim::zone_links(zone)) {
		bool const up = (
			link.kind == csim::ZoneLinkKind::Stairs
			&& csim::zone_level(link.target) > level
		);
		if (!up) { continue; }
		f32 const x = static_cast<f32>(origin.x + link.position.x) * size;
		f32 const z = static_cast<f32>(origin.y + link.position.y) * size;
		for (u32 step = 0u; step < skImplPlayStairSteps; ++step) {
			f32 const along = static_cast<f32>(step) * tread;
			f32 const top = static_cast<f32>(step + 1u) * rise;
			out.push_back(
				csim::ViewportBox {
					.min = { x + along, base + top - rise * 0.5f, z + inset },
					.max = { x + along + tread, base + top, z + size - inset },
					.color = { 0.85f, 0.80f, 0.70f },
					.faces = csim::skViewportFacesAll,
					.wall = false,
					.outward = {},
					.indoor = csim::skViewportFacesAll,
					.building = 0u,
					.emit = 0.0f,
					.glass = true,
				}
			);
		}
	}
}

// -----------------------------------------------------------------------------
// -- public
// -----------------------------------------------------------------------------

auto csim::play_boxes_compose(
	srat::slice<Zone const> const zones
) -> std::vector<ViewportBox>
{
	std::vector<ViewportBox> boxes;
	for (usize index = 0u; index < zones.size(); ++index) {
		Zone const zone = zones[index];
		u32v2 const dim = zone_dim(zone);
		f32 const base = static_cast<f32>(zone_level(zone)) * (
			skImplPlayLevelHeight
		);
		f32 const height = skImplPlayLevelHeight;
		for (i32 y = 0; y < static_cast<i32>(dim.y); ++y) {
			for (i32 x = 0; x < static_cast<i32>(dim.x); ++x) {
				i32v2 const local { x, y };
				Tile const tile = zone_tile(zone, local);
				f32v3 const color = impl_play_color(tile.material);
				f32 const solid = impl_play_solid(zone, local);
				if (tile.kind == TileKind::Gap) { continue; }

				// -- floor, a slab below the level's surface, or the solid; where
				//    floors stack on a wall, the one above leaves out its slab
				//    and the wall its top, which they would share
				i32v2 const world {
					zone_world_origin(zone).x + x, zone_world_origin(zone).y + y
				};
				bool const stacked = solid > 0.0f && impl_play_walled(
					zones, zone_level(zone) - 1, world
				);
				bool const capped = !(
					solid >= skImplPlayLevelHeight
					&& impl_play_covered(zones, zone_level(zone) + 1, world)
				);
				impl_play_box(
					boxes, zone, local, base, stacked ? 0.0f : -skImplPlaySlab,
					solid, color, capped, tile.kind == TileKind::Wall
				);

				// -- openings in a wall of a door or window
				if (tile.kind == TileKind::Door) {
					impl_play_box(
						boxes, zone, local, base, height * skImplPlayHeader,
						height, impl_play_color(TileMaterial::Wood), true, true
					);
				}
				if (tile.kind == TileKind::Window) {
					f32v3 const frame = impl_play_color(TileMaterial::Brick);
					impl_play_box(
						boxes, zone, local, base, 0.0f,
						height * skImplPlayWaist, frame, true, true
					);
					impl_play_box(
						boxes, zone, local, base, height * skImplPlayWaist,
						height * skImplPlayHeader, color, false, true, true
					);
					impl_play_box(
						boxes, zone, local, base, height * skImplPlayHeader,
						height, frame, true, true
					);
				}
			}
		}
		impl_play_roofs(boxes, zones, zone);
		impl_play_stairs(boxes, zone);
	}

	// -- the building of each box is the one over its tile
	std::unordered_map<u64, u32> const buildings = (
		impl_play_buildings(zones)
	);
	for (ViewportBox & box : boxes) {
		i32v2 const world {
			static_cast<i32>(std::floor(
				(box.min.x + 0.01f) / skTileSizeMeters
			)),
			static_cast<i32>(std::floor(
				(box.min.z + 0.01f) / skTileSizeMeters
			)),
		};
		auto const found = buildings.find(impl_play_key(world));
		if (found != buildings.end()) { box.building = found->second; }
	}
	return boxes;
}

auto csim::play_actor_compose(
	entt::registry const & registry,
	entt::entity const character,
	f32 const tickFraction
) -> ViewportActor
{
	RenderCharacterPlace const place = render_character_place(
		registry, character, tickFraction
	);
	ColorRgba8 const color = render_character_color(character);
	f32 const size = skTileSizeMeters;
	return ViewportActor {
		.position = {
			(place.world.x + 0.5f) * size,
			static_cast<f32>(zone_level(place.zone)) * skPlayLevelHeight,
			(place.world.y + 0.5f) * size,
		},
		.facing = render_character_facing(registry, character, tickFraction),
		.color = {
			static_cast<f32>(color.r) / 255.0f,
			static_cast<f32>(color.g) / 255.0f,
			static_cast<f32>(color.b) / 255.0f,
		},
		.id = static_cast<u32>(entt::to_integral(character)),
	};
}

auto csim::play_actors_compose(
	entt::registry const & registry,
	f32 const tickFraction
) -> std::vector<ViewportActor>
{
	std::vector<ViewportActor> actors;
	auto const view = registry.view<CharacterComponentMovement>();
	for (entt::entity const character : view) {
		actors.push_back(play_actor_compose(registry, character, tickFraction));
	}
	return actors;
}

// adds every delivery van out on the road, partway between where it was a
//   tick ago and where it is
static
auto impl_play_vans_compose(
	std::vector<csim::ViewportBody> & bodies,
	f32 const tickFraction
) -> void
{
	csim::Zone const streets = csim::delivery_streets_zone();
	if (streets.id == 0u) { return; }
	f32 const base = static_cast<f32>(csim::zone_level(streets)) * (
		csim::skPlayLevelHeight
	);
	// as wide as the road, so that whoever sits inside stays inside
	f32 const meters = (
		static_cast<f32>(csim::skVehicleCarSize) * csim::skTileSizeMeters
	);
	for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
		for (csim::Vehicle const van : csim::delivery_depot_vans(depot)) {
			csim::RenderVehicleBody const body = (
				csim::render_vehicle_body(van, tickFraction)
			);
			if (body.hidden) { continue; }
			bodies.push_back(
				csim::ViewportBody {
					.position = {
						body.middle.x * csim::skTileSizeMeters,
						base,
						body.middle.y * csim::skTileSizeMeters,
					},
					.heading = body.heading,
					.size = {
						meters,
						csim::skPlayLevelHeight * 0.6f,
						meters * 0.95f,
					},
					.color = { 0.62f, 0.40f, 0.18f },
					.cabin = skImplPlayVanCabin,
				}
			);
		}
	}
}

// adds every parcel left lying, as a small box on its tile
static
auto impl_play_parcels_compose(
	std::vector<csim::ViewportBody> & bodies
) -> void
{
	for (csim::Parcel const parcel : csim::parcels()) {
		csim::ZonePosition const & tile = csim::parcel_data(parcel).tile;
		i32v2 const at = csim::zone_local_to_world(tile.zone, tile.position);
		f32 const base = static_cast<f32>(csim::zone_level(tile.zone)) * (
			csim::skPlayLevelHeight
		);
		f32 const side = csim::skTileSizeMeters * 0.45f;
		bodies.push_back(
			csim::ViewportBody {
				.position = {
					(static_cast<f32>(at.x) + 0.5f) * csim::skTileSizeMeters,
					base,
					(static_cast<f32>(at.y) + 0.5f) * csim::skTileSizeMeters,
				},
				.heading = { 1.0f, 0.0f },
				.size = { side, side * 0.8f, side },
				.color = { 0.78f, 0.60f, 0.36f },
			}
		);
	}
}

// how thick a door is, and its colour
static constexpr f32 skImplPlayDoorThickness = 0.08f;
static constexpr f32v3 skImplPlayDoorColor { 0.42f, 0.27f, 0.15f };

// returns true if the tile is part of a wall, a window or another door
static
auto impl_play_door_wall(
	csim::Zone const zone,
	i32v2 const local
) -> bool
{
	if (!csim::zone_contains(zone, local)) { return false; }
	csim::TileKind const kind = csim::zone_tile(zone, local).kind;
	return (
		kind == csim::TileKind::Wall
		|| kind == csim::TileKind::Window
		|| kind == csim::TileKind::Door
	);
}

// returns true if anyone stands in the doorway or right by it
static
auto impl_play_door_used(
	csim::Zone const zone,
	i32v2 const local
) -> bool
{
	srat::array<i32v2, 5> const around {{
		{ 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 },
	}};
	for (i32v2 const step : around) {
		csim::Occupant const occupant = csim::zone_occupant(zone, local + step);
		if (occupant != csim::skOccupantSentinel) {
			return true;
		}
	}
	return false;
}

// adds every door: shut across its doorway, or swung open into the room on
//   its hinge while anyone passes through
static
auto impl_play_doors_compose(
	std::vector<csim::ViewportBody> & bodies
) -> void
{
	f32 const tile = csim::skTileSizeMeters;
	f32 const thick = skImplPlayDoorThickness;
	for (csim::Door const door : csim::doors()) {
		csim::ZonePosition const & at = csim::door_data(door).tile;
		csim::Zone const zone = at.zone;
		i32v2 const local = at.position;
		i32v2 const world = csim::zone_local_to_world(zone, local);
		f32 const base = static_cast<f32>(csim::zone_level(zone)) * (
			csim::skPlayLevelHeight
		);
		f32v2 const middle {
			(static_cast<f32>(world.x) + 0.5f) * tile,
			(static_cast<f32>(world.y) + 0.5f) * tile,
		};

		// -- which way the wall runs, and which side is the room
		bool const acrossX = (
			impl_play_door_wall(zone, local + i32v2 { -1, 0 })
			|| impl_play_door_wall(zone, local + i32v2 { 1, 0 })
		);
		f32v2 const xAxis { 1.0f, 0.0f };
		f32v2 const zAxis { 0.0f, 1.0f };
		f32v2 const along = acrossX ? xAxis : zAxis;
		f32v2 const through = acrossX ? zAxis : xAxis;
		i32v2 const inward = (
			acrossX ? i32v2 { 0, 1 } : i32v2 { 1, 0 }
		);
		bool const roomAhead = (
			csim::zone_contains(zone, local + inward)
			&& csim::tile_material_indoor(
				csim::zone_tile(zone, local + inward).material
			)
		);
		f32 const into = roomAhead ? 1.0f : -1.0f;

		// -- shut, filling the doorway
		if (!impl_play_door_used(zone, local)) {
			bodies.push_back(
				csim::ViewportBody {
					.position = { middle.x, base, middle.y },
					.heading = along,
					.size = { tile, csim::skPlayLevelHeight, thick },
					.color = skImplPlayDoorColor,
				}
			);
			continue;
		}

		// -- or open, turned on its hinge at one end into the room
		f32v2 const hinge {
			middle.x - along.x * (tile - thick) * 0.5f,
			middle.y - along.y * (tile - thick) * 0.5f,
		};
		f32v2 const open {
			hinge.x + through.x * into * tile * 0.5f,
			hinge.y + through.y * into * tile * 0.5f,
		};
		bodies.push_back(
			csim::ViewportBody {
				.position = { open.x, base, open.y },
				.heading = through,
				.size = { tile, csim::skPlayLevelHeight, thick },
				.color = skImplPlayDoorColor,
			}
		);
	}
}

auto csim::play_bodies_compose(
	f32 const tickFraction
) -> std::vector<ViewportBody>
{
	std::vector<ViewportBody> bodies;
	srat::array<f32v3, 4> const colors {{
		{ 0.85f, 0.38f, 0.30f }, { 0.30f, 0.55f, 0.85f },
		{ 0.40f, 0.72f, 0.35f }, { 0.85f, 0.70f, 0.25f },
	}};
	u32 lineIndex = 0u;
	for (TransitLine const line : transit_lines()) {
		TransitLineCreateInfo const & info = transit_line_info(line);
		f32 const base = static_cast<f32>(zone_level(info.zone)) * (
			skPlayLevelHeight
		);
		f32 const size = static_cast<f32>(skTransitCarSize) * (
			skTileSizeMeters
		);
		f32v3 const color = colors[lineIndex % colors.size()];
		lineIndex += 1u;
		for (TransitVehicle const vehicle : transit_line_vehicles(line)) {
			if (transit_vehicle_data(vehicle).parked) { continue; }
			for (u32 car = 0u; car < info.cars; ++car) {
				RenderTransitCar const place = render_transit_car(
					vehicle, car, tickFraction
				);
				if (place.hidden) { continue; }
				bodies.push_back(
					ViewportBody {
						.position = {
							place.middle.x * skTileSizeMeters,
							base,
							place.middle.y * skTileSizeMeters,
						},
						.heading = place.heading,
						.size = { size, skPlayLevelHeight * 0.9f, size },
						.color = color,
						.cabin = 1.0f,
					}
				);
			}
		}
	}
	impl_play_vans_compose(bodies, tickFraction);
	impl_play_parcels_compose(bodies);
	impl_play_doors_compose(bodies);
	return bodies;
}
