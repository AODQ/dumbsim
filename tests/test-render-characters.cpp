#include <render/characters.hpp>

#include <sim/character-facing.hpp>
#include <sim/character.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

// a ground floor with a smaller floor over part of it, and a character on
//   the ground
struct TestRender {
	csim::Zone ground;
	csim::Zone upstairs;
	entt::registry registry;
	entt::entity character;
	csim::RenderCellGrid grid;
};

static
auto test_render_create(TestRender & render, i32v2 const position) -> void
{
	render.ground = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "ground",
			.worldOrigin = { -1, 2 },
			.level = 0,
			.dim = { 8u, 6u },
			.fill = skTestFloor,
		}
	);
	render.upstairs = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "upstairs",
			.worldOrigin = { 4, 2 },
			.level = 1,
			.dim = { 3u, 3u },
			.fill = skTestFloor,
		}
	);
	render.character = (
		csim::character_create(
			render.registry,
			csim::CharacterCreateInfo {
				.position = { .zone = render.ground, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
}

static
auto test_render_destroy(TestRender & render) -> void
{
	csim::character_destroy(render.registry, render.character);
	csim::zone_destroy(render.upstairs);
	csim::zone_destroy(render.ground);
}

static
auto test_render_compose(
	TestRender & render,
	i32 const level,
	f32 const tickFraction
) -> std::vector<csim::RenderCharacter>
{
	srat::array<csim::Zone, 2> const zones {{ render.ground, render.upstairs }};
	csim::render_cell_grid_compose(
		render.grid,
		csim::RenderCellGridComposeInfo {
			.zones = { zones.ptr(), zones.size() },
			.level = level,
		}
	);
	return csim::render_characters_compose(
		csim::RenderCharactersComposeInfo {
			.grid = render.grid,
			.zones = { zones.ptr(), zones.size() },
			.level = level,
			.registry = render.registry,
			.tickFraction = tickFraction,
		}
	);
}

static
auto test_trail_set(
	TestRender & render,
	std::vector<csim::ZonePosition> const & positions
) -> void
{
	render.registry.get<csim::CharacterComponentTrail>(
		render.character
	).positions = positions;
}

// -----------------------------------------------------------------------------
// -- movement
// -----------------------------------------------------------------------------

TEST_CASE("render characters [stand still within the grid]") {
	// arrange
	TestRender render;
	test_render_create(render, { 2, 3 });

	// act
	std::vector<csim::RenderCharacter> const characters = (
		test_render_compose(render, 0, 0.3f)
	);

	// check
	REQUIRE(characters.size() == 1u);
	CHECK(characters[0].entity == render.character);
	CHECK(characters[0].glyph == U'@');
	CHECK(characters[0].cell.x == doctest::Approx(2.0f));
	CHECK(characters[0].cell.y == doctest::Approx(3.0f));
	CHECK(characters[0].background.a == 0u);

	test_render_destroy(render);
}

TEST_CASE("render characters [slide along every step of a tick]") {
	// arrange
	// -- two steps in one tick, around a corner
	TestRender render;
	test_render_create(render, { 3, 4 });
	test_trail_set(
		render,
		{
			{ .zone = render.ground, .position = { 2, 3 } },
			{ .zone = render.ground, .position = { 3, 3 } },
			{ .zone = render.ground, .position = { 3, 4 } },
		}
	);

	// check
	auto const cellAt = [&](f32 const tickFraction) {
		return test_render_compose(render, 0, tickFraction)[0].cell;
	};
	CHECK(cellAt(0.0f).x == doctest::Approx(2.0f));
	CHECK(cellAt(0.0f).y == doctest::Approx(3.0f));
	CHECK(cellAt(0.25f).x == doctest::Approx(2.5f));
	CHECK(cellAt(0.25f).y == doctest::Approx(3.0f));
	CHECK(cellAt(0.5f).x == doctest::Approx(3.0f));
	CHECK(cellAt(0.5f).y == doctest::Approx(3.0f));
	CHECK(cellAt(0.75f).y == doctest::Approx(3.5f));
	CHECK(cellAt(1.0f).x == doctest::Approx(3.0f));
	CHECK(cellAt(1.0f).y == doctest::Approx(4.0f));

	test_render_destroy(render);
}

TEST_CASE("render characters [face along the step, then their facing]") {
	// arrange
	TestRender render;
	test_render_create(render, { 3, 4 });
	render.registry.get<csim::CharacterComponentFacing>(
		render.character
	).direction = { -5, 2 };
	auto const facingAt = [&](f32 const tickFraction) {
		return csim::render_character_facing(
			render.registry,
			render.character,
			tickFraction
		);
	};

	// check
	// -- standing still
	CHECK(facingAt(0.5f).x == doctest::Approx(-5.0f));
	CHECK(facingAt(0.5f).y == doctest::Approx(2.0f));

	// -- walking right then down
	test_trail_set(
		render,
		{
			{ .zone = render.ground, .position = { 2, 3 } },
			{ .zone = render.ground, .position = { 3, 3 } },
			{ .zone = render.ground, .position = { 3, 4 } },
		}
	);
	CHECK(facingAt(0.2f).x == doctest::Approx(1.0f));
	CHECK(facingAt(0.2f).y == doctest::Approx(0.0f));
	CHECK(facingAt(0.8f).x == doctest::Approx(0.0f));
	CHECK(facingAt(0.8f).y == doctest::Approx(1.0f));

	test_render_destroy(render);
}

TEST_CASE("render characters [angles turn the short way round]") {
	CHECK(csim::render_angle_turn(0.0f, 1.0f, 0.5f) == doctest::Approx(0.5f));
	CHECK(csim::render_angle_turn(0.0f, 1.0f, 1.0f) == doctest::Approx(1.0f));

	// -- across the half turn, where angles jump from positive to negative
	CHECK(csim::render_angle_turn(3.0f, -3.0f, 0.5f) > 3.0f);
	CHECK(csim::render_angle_turn(-3.0f, 3.0f, 0.5f) < -3.0f);
}

TEST_CASE("render characters [blocked ones are tinted]") {
	// arrange
	TestRender render;
	test_render_create(render, { 2, 3 });
	render.registry.get<csim::CharacterComponentMovement>(
		render.character
	).blockedTicks = 3u;

	// check
	CHECK(test_render_compose(render, 0, 1.0f)[0].background.a == 255u);

	test_render_destroy(render);
}

// -----------------------------------------------------------------------------
// -- floors
// -----------------------------------------------------------------------------

TEST_CASE("render characters [seen faded from the floor above]") {
	// arrange
	TestRender render;
	test_render_create(render, { 1, 1 });

	// act
	std::vector<csim::RenderCharacter> const characters = (
		test_render_compose(render, 1, 1.0f)
	);

	// check
	REQUIRE(characters.size() == 1u);
	CHECK(characters[0].foreground.a > 0u);
	CHECK(characters[0].foreground.a < 255u);

	test_render_destroy(render);
}

TEST_CASE("render characters [hidden by a floor over them]") {
	// arrange
	TestRender render;
	test_render_create(render, { 6, 1 });

	// check
	CHECK(test_render_compose(render, 0, 1.0f).size() == 1u);
	CHECK(test_render_compose(render, 1, 1.0f).empty());

	test_render_destroy(render);
}

TEST_CASE("render characters [change floor halfway up the stairs]") {
	// arrange
	TestRender render;
	test_render_create(render, { 6, 1 });
	test_trail_set(
		render,
		{
			{ .zone = render.ground, .position = { 6, 1 } },
			{ .zone = render.upstairs, .position = { 1, 0 } },
		}
	);

	// check
	auto const zoneAt = [&](f32 const tickFraction) {
		return csim::render_character_place(
			render.registry,
			render.character,
			tickFraction
		).zone.id;
	};
	CHECK(zoneAt(0.2f) == render.ground.id);
	CHECK(zoneAt(0.8f) == render.upstairs.id);

	test_render_destroy(render);
}
