#include <sim/speech.hpp>

#include <doctest/doctest.h>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skTestWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

static
auto test_zone_create(u32v2 const dim) -> csim::Zone
{
	return csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = dim,
			.fill = skTestFloor,
		}
	);
}

static
auto test_action(
	u32 const speaker,
	csim::ZonePosition const position,
	u64 const tick
) -> csim::SpeechAction
{
	return csim::SpeechAction {
		.content = { .kind = csim::CommunicationKind::MakeWay, .plan = {} },
		.speaker = entt::entity { speaker },
		.addressee = entt::null,
		.conversation = {},
		.position = position,
		.range = 4u,
		.timestamp = { tick },
		.duration = { 1u },
	};
}

static
auto test_post(csim::SpeechAction const & action, u32 const worker) -> void
{
	csim::speech_post(
		csim::SpeechPostInfo { .action = action, .worker = worker }
	);
}

// -----------------------------------------------------------------------------
// -- log
// -----------------------------------------------------------------------------

TEST_CASE("speech [posts are logged once committed]") {
	// arrange
	csim::speech_clear();
	csim::Zone const zone = test_zone_create({ 4u, 4u });
	test_post(test_action(1u, { zone, { 1, 1 } }, 0u), 0u);

	// check
	CHECK(csim::speech_log().empty());
	csim::speech_commit();
	CHECK(csim::speech_log().size() == 1u);

	csim::speech_clear();
	csim::zone_destroy(zone);
}

TEST_CASE("speech [commit order doesn't depend on the posting worker]") {
	// arrange
	csim::speech_clear();
	csim::Zone const zone = test_zone_create({ 4u, 4u });
	test_post(test_action(3u, { zone, { 1, 1 } }, 0u), 2u);
	test_post(test_action(1u, { zone, { 1, 1 } }, 1u), 0u);
	test_post(test_action(2u, { zone, { 1, 1 } }, 0u), 1u);

	// act
	csim::speech_commit();

	// check
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	REQUIRE(log.size() == 3u);
	CHECK(entt::to_integral(log[0].speaker) == 2u);
	CHECK(entt::to_integral(log[1].speaker) == 3u);
	CHECK(entt::to_integral(log[2].speaker) == 1u);

	csim::speech_clear();
	csim::zone_destroy(zone);
}

// -----------------------------------------------------------------------------
// -- hearing
// -----------------------------------------------------------------------------

TEST_CASE("speech [heard within range on the next tick only]") {
	// arrange
	csim::speech_clear();
	csim::Zone const zone = test_zone_create({ 20u, 3u });
	test_post(test_action(1u, { zone, { 0, 1 } }, 5u), 0u);
	csim::speech_commit();
	csim::ZonePosition const near { zone, { 3, 1 } };
	csim::ZonePosition const far { zone, { 10, 1 } };

	// check
	CHECK(csim::speech_heard(near, { 6u }).size() == 1u);
	CHECK(csim::speech_heard(far, { 6u }).empty());
	CHECK(csim::speech_heard(near, { 5u }).empty());
	CHECK(csim::speech_heard(near, { 7u }).empty());

	csim::speech_clear();
	csim::zone_destroy(zone);
}

TEST_CASE("speech [walls and other zones block hearing]") {
	// arrange
	csim::speech_clear();
	csim::Zone const zone = test_zone_create({ 5u, 3u });
	csim::Zone const other = test_zone_create({ 5u, 3u });
	for (i32 y = 0; y < 3; ++y) {
		csim::zone_tile_set(zone, { 2, y }, skTestWall);
	}
	test_post(test_action(1u, { zone, { 0, 1 } }, 0u), 0u);
	csim::speech_commit();

	// check
	CHECK(csim::speech_heard({ zone, { 4, 1 } }, { 1u }).empty());
	CHECK(csim::speech_heard({ other, { 0, 1 } }, { 1u }).empty());
	CHECK(csim::speech_heard({ zone, { 1, 1 } }, { 1u }).size() == 1u);

	csim::speech_clear();
	csim::zone_destroy(zone);
	csim::zone_destroy(other);
}
