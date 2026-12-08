#include <sim/scenario.hpp>

#include <sim/character.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static constexpr u32v2 skImplScenarioDoorwayDim { 41u, 21u };
static constexpr i32 skImplScenarioDoorwayWallX = 20;
static constexpr i32 skImplScenarioDoorwayDoorY = 10;

static constexpr csim::Tile skImplScenarioFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

// returns a random unoccupied tile on one side of the doorway's wall
static
auto impl_scenario_doorway_pick_tile(
	csim::Zone const zone,
	csim::SampleStream & stream,
	bool const west
) -> i32v2
{
	u32 const wallX = static_cast<u32>(skImplScenarioDoorwayWallX);
	u32 const minX = west ? 0u : wallX + 1u;
	u32 const maxX = west ? wallX : skImplScenarioDoorwayDim.x;
	for (;;) {
		i32v2 const position {
			static_cast<i32>(stream.nextU32Range(minX, maxX)),
			static_cast<i32>(
				stream.nextU32Range(0u, skImplScenarioDoorwayDim.y)
			),
		};
		bool const free = (
			csim::zone_occupant(zone, position) == csim::skOccupantSentinel
		);
		if (free) { return position; }
	}
}

// -----------------------------------------------------------------------------
// -- doorway
// -----------------------------------------------------------------------------

auto csim::scenario_doorway_create(
	entt::registry & registry,
	ScenarioDoorwayCreateInfo const & createInfo
) -> ScenarioDoorway
{
	// -- zone split by a wall with a one tile doorway
	ScenarioDoorway scenario {
		.zone = zone_create(
			ZoneCreateInfo {
				.debugName = "doorway",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = skImplScenarioDoorwayDim,
				.fill = skImplScenarioFloor,
			}
		),
		.characters = {},
	};
	i32 const height = static_cast<i32>(skImplScenarioDoorwayDim.y);
	for (i32 y = 0; y < height; ++y) {
		if (y == skImplScenarioDoorwayDoorY) { continue; }
		zone_tile_set(
			scenario.zone,
			{ skImplScenarioDoorwayWallX, y },
			skImplScenarioWall
		);
	}

	// -- crowds on both sides, each heading to the other side
	PathScratch const scratch = path_scratch_create();
	for (u32 index = 0u; index < createInfo.crowdSize; ++index) {
		SampleStream stream = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = createInfo.worldSeed,
				.time = 0u,
				.entity = index,
				.tag = hash_tag("scenario-doorway-spawn"),
			}
		);
		bool const west = index % 2u == 0u;
		ZonePosition const src {
			.zone = scenario.zone,
			.position = (
				impl_scenario_doorway_pick_tile(scenario.zone, stream, west)
			),
		};
		ZonePosition const dst {
			.zone = scenario.zone,
			.position = (
				impl_scenario_doorway_pick_tile(scenario.zone, stream, !west)
			),
		};
		entt::entity const character = character_create(
			registry,
			CharacterCreateInfo {
				.position = src,
				.speed = skCharacterWalkSpeed,
			}
		);
		character_path_set(
			registry,
			character,
			world_path_find(
				WorldPathFindInfo {
					.src = src,
					.dst = dst,
					.scratch = scratch,
				}
			)
		);
		scenario.characters.emplace_back(character);
	}
	path_scratch_destroy(scratch);
	return scenario;
}

auto csim::scenario_doorway_destroy(
	entt::registry & registry,
	ScenarioDoorway const & scenario
) -> void
{
	for (entt::entity const character : scenario.characters) {
		character_destroy(registry, character);
	}
	zone_destroy(scenario.zone);
}
