#include <render/characters.hpp>

#include <render/transit.hpp>
#include <render/vehicle.hpp>
#include <sim/character-facing.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static constexpr ColorRgba8 skImplRenderCharacterBlocked { 150, 30, 30, 255 };
static constexpr ColorRgba8 skImplRenderCharacterClear { 0, 0, 0, 0 };

auto csim::render_character_color(
	entt::entity const character
) -> ColorRgba8
{
	// -- hue from the id, fixed saturation and value
	u64 const hash = csim::hash_u64(entt::to_integral(character));
	u32 const hue = static_cast<u32>(hash % 1536u);
	u32 const sector = hue / 256u;
	u8 const rising = static_cast<u8>(hue % 256u);
	u8 const falling = static_cast<u8>(255u - rising);

	// -- hue to rgb, lifted so dark hues stay readable
	ColorRgba8 const pure = [&]() -> ColorRgba8 {
		switch (sector) {
			case 0u: return { 255, rising, 0, 255 };
			case 1u: return { falling, 255, 0, 255 };
			case 2u: return { 0, 255, rising, 255 };
			case 3u: return { 0, falling, 255, 255 };
			case 4u: return { rising, 0, 255, 255 };
			default: return { 255, 0, falling, 255 };
		}
	}();
	auto const lift = [](u8 const channel) {
		return static_cast<u8>(80u + channel * 175u / 255u);
	};
	return { lift(pure.r), lift(pure.g), lift(pure.b), 255 };
}

static
auto impl_render_character_world(
	csim::ZonePosition const & position,
	f32 const tickFraction
) -> f32v2
{
	// -- aboard a vehicle
	std::optional<csim::TransitVehicle> const vehicle = (
		csim::transit_vehicle_of_zone(position.zone)
	);
	if (vehicle) {
		return csim::render_transit_inside(
			*vehicle,
			position.position,
			tickFraction
		);
	}

	// -- or any other, such as a van
	std::optional<csim::Vehicle> const car = (
		csim::vehicle_of_zone(position.zone)
	);
	if (car) {
		return csim::render_vehicle_inside(
			*car,
			position.position,
			tickFraction
		);
	}

	// -- or on the ground
	i32v2 const world = (
		csim::zone_local_to_world(position.zone, position.position)
	);
	return { static_cast<f32>(world.x), static_cast<f32>(world.y) };
}

// returns which of a tick's steps is being taken partway through it
static
auto impl_render_character_step(
	f32 const tickFraction,
	usize const stepCount
) -> usize
{
	f32 const along = (
		std::clamp(tickFraction, 0.0f, 1.0f) * static_cast<f32>(stepCount)
	);
	return std::min(static_cast<usize>(along), stepCount - 1u);
}

// returns true if a floor above the place, up to the one viewed, covers it
static
auto impl_render_character_covered(
	csim::RenderCharactersComposeInfo const & composeInfo,
	csim::RenderCharacterPlace const & place
) -> bool
{
	i32v2 const world {
		static_cast<i32>(std::floor(place.world.x + 0.5f)),
		static_cast<i32>(std::floor(place.world.y + 0.5f)),
	};
	csim::RenderCellGrid const & grid = composeInfo.grid;
	i32v2 const cell = world - grid.worldOrigin;
	bool const inside = (
		cell.x >= 0 && cell.x < static_cast<i32>(grid.dim.x)
		&& cell.y >= 0 && cell.y < static_cast<i32>(grid.dim.y)
	);
	if (!inside) { return false; }
	usize const index = (
		static_cast<usize>(cell.y) * grid.dim.x + static_cast<usize>(cell.x)
	);
	return grid.levels[index] > csim::zone_level(place.zone);
}

// -----------------------------------------------------------------------------
// -- characters
// -----------------------------------------------------------------------------

auto csim::render_character_place(
	entt::registry const & registry,
	entt::entity const character,
	f32 const tickFraction
) -> RenderCharacterPlace
{
	std::vector<ZonePosition> const & trail = (
		registry.get<CharacterComponentTrail>(character).positions
	);
	SRAT_ASSERT(!trail.empty());

	// -- check if it stayed in place
	usize const stepCount = trail.size() - 1u;
	if (stepCount == 0u) {
		return {
			.zone = trail[0].zone,
			.world = impl_render_character_world(trail[0], tickFraction),
		};
	}

	// -- find the step it is taking
	f32 const along = (
		std::clamp(tickFraction, 0.0f, 1.0f) * static_cast<f32>(stepCount)
	);
	usize const step = impl_render_character_step(tickFraction, stepCount);
	f32 const within = along - static_cast<f32>(step);
	ZonePosition const & from = trail[step];
	ZonePosition const & to = trail[step + 1u];

	// -- partway between, changing zone in the middle
	f32v2 const start = impl_render_character_world(from, tickFraction);
	f32v2 const end = impl_render_character_world(to, tickFraction);
	return {
		.zone = within < 0.5f ? from.zone : to.zone,
		.world = start + (end - start) * within,
	};
}

auto csim::render_character_facing(
	entt::registry const & registry,
	entt::entity const character,
	f32 const tickFraction
) -> f32v2
{
	std::vector<ZonePosition> const & trail = (
		registry.get<CharacterComponentTrail>(character).positions
	);

	// -- along the step it is taking, within a zone
	usize const stepCount = trail.size() - 1u;
	if (stepCount > 0u) {
		usize const step = impl_render_character_step(tickFraction, stepCount);
		ZonePosition const & from = trail[step];
		ZonePosition const & to = trail[step + 1u];
		if (from.zone.id == to.zone.id) {
			i32v2 const direction = to.position - from.position;
			return {
				static_cast<f32>(direction.x),
				static_cast<f32>(direction.y),
			};
		}
	}

	// -- towards what it pays attention to
	i32v2 const direction = (
		registry.get<CharacterComponentFacing>(character).direction
	);
	return { static_cast<f32>(direction.x), static_cast<f32>(direction.y) };
}

auto csim::render_angle_turn(
	f32 const from,
	f32 const to,
	f32 const fraction
) -> f32
{
	f32 const full = 2.0f * std::numbers::pi_v<f32>;
	f32 const shortest = std::remainder(to - from, full);
	return from + shortest * fraction;
}

auto csim::render_characters_compose(
	RenderCharactersComposeInfo const & composeInfo
) -> std::vector<RenderCharacter>
{
	std::vector<RenderCharacter> characters {};
	std::unordered_set<u64> listed {};
	for (Zone const zone : composeInfo.zones) { listed.emplace(zone.id); }
	auto const view = (
		composeInfo.registry.view<
			CharacterComponentTrail const,
			CharacterComponentMovement const
		>()
	);
	for (auto const [character, trail, movement] : view.each()) {
		// -- check if it can be seen
		RenderCharacterPlace const place = (
			render_character_place(
				composeInfo.registry,
				character,
				composeInfo.tickFraction
			)
		);
		if (!listed.contains(place.zone.id)) { continue; }
		i32 const depth = composeInfo.level - zone_level(place.zone);
		if (depth < 0) { continue; }
		if (impl_render_character_covered(composeInfo, place)) { continue; }

		// -- draw
		i32v2 const origin = composeInfo.grid.worldOrigin;
		ColorRgba8 const background = (
			movement.blockedTicks > 0u
			? skImplRenderCharacterBlocked
			: skImplRenderCharacterClear
		);
		characters.emplace_back(
			RenderCharacter {
				.entity = character,
				.cell = {
					place.world.x - static_cast<f32>(origin.x),
					place.world.y - static_cast<f32>(origin.y),
				},
				.glyph = U'@',
				.foreground = render_cell_fade(
					render_character_color(character),
					depth
				),
				.background = render_cell_fade(background, depth),
			}
		);
	}
	return characters;
}
