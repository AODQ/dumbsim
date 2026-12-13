#include <scenario/scenario.hpp>
#include <scenario/scenario-impl.hpp>

#include <shim/character-idle-region.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-argument.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-name.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-household.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character-police.hpp>
#include <sim/character-routine.hpp>
#include <sim/address.hpp>
#include <sim/police.hpp>
#include <sim/city-hall.hpp>
#include <sim/delivery.hpp>
#include <sim/door.hpp>
#include <sim/parcel.hpp>
#include <sim/house.hpp>
#include <sim/household.hpp>
#include <sim/memory-event.hpp>
#include <sim/venue.hpp>
#include <sim/character-appointment.hpp>
#include <sim/character-errand.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-glance.hpp>
#include <sim/character-cult.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-question.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-stalk.hpp>
#include <sim/character-watch.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-outing.hpp>
#include <sim/character-delivery.hpp>
#include <sim/character-transit.hpp>
#include <sim/conversation-space.hpp>
#include <sim/computer.hpp>
#include <sim/crosswalk.hpp>
#include <sim/footage.hpp>
#include <sim/faith.hpp>
#include <sim/match.hpp>
#include <sim/traffic.hpp>
#include <sim/transit.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-memory.hpp>
#include <sim/bond.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-romance.hpp>
#include <sim/lore.hpp>
#include <sim/person.hpp>
#include <sim/social-genesis.hpp>
#include <sim/character-speech.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/public-hours.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------


static constexpr u32 skImplScenarioMaxCount = 16u;

using ImplScenarioPool = srat::HandlePool<csim::Scenario, ImplScenarioData>;

static
auto impl_scenario_pool() -> ImplScenarioPool &
{
	static ImplScenarioPool sPool = (
		ImplScenarioPool::create(skImplScenarioMaxCount, "scenario")
	);
	return sPool;
}

static
auto impl_scenario_data(csim::Scenario const scenario) -> ImplScenarioData &
{
	ImplScenarioData * const data = impl_scenario_pool().get(scenario);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

static constexpr csim::Tile skImplScenarioConcrete {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioGrass {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Grass,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioAsphalt {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Asphalt,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioGap {
	.kind = csim::TileKind::Gap,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioCrosswalk {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Crosswalk,
	.height = csim::TileHeight::Flat,
};

// can be seen over but not walked over
static constexpr csim::Tile skImplScenarioFurniture {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Waist,
};

static constexpr csim::Tile skImplScenarioWood {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Wood,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::Tile skImplScenarioWall {
	.kind = csim::TileKind::Wall,
	.material = csim::TileMaterial::Brick,
	.height = csim::TileHeight::Full,
};

// -----------------------------------------------------------------------------
// -- doorway
// -----------------------------------------------------------------------------

static constexpr u32v2 skImplScenarioDoorwayDim { 41u, 21u };
static constexpr i32 skImplScenarioDoorwayWallX = 20;
static constexpr i32 skImplScenarioDoorwayDoorY = 10;
static constexpr u32 skImplScenarioDoorwayCrowdSize = 48u;

// returns a random unoccupied tile on one side of the doorway's wall
static
auto impl_scenario_doorway_tile_pick(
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

static
auto impl_scenario_doorway_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{
	// -- zone split by a wall with a one tile doorway
	data.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "doorway",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = skImplScenarioDoorwayDim,
			.fill = skImplScenarioConcrete,
		}
	);
	i32 const height = static_cast<i32>(skImplScenarioDoorwayDim.y);
	for (i32 y = 0; y < height; ++y) {
		if (y == skImplScenarioDoorwayDoorY) { continue; }
		csim::zone_tile_set(
			data.zone,
			{ skImplScenarioDoorwayWallX, y },
			skImplScenarioWall
		);
	}

	// -- crowds on both sides, each heading to the other side
	csim::PathScratch const scratch = csim::path_scratch_create();
	for (u32 index = 0u; index < skImplScenarioDoorwayCrowdSize; ++index) {
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = createInfo.worldSeed,
				.time = 0u,
				.entity = index,
				.tag = csim::hash_tag("scenario-doorway-spawn"),
			}
		);
		bool const west = index % 2u == 0u;
		csim::ZonePosition const src {
			.zone = data.zone,
			.position = impl_scenario_doorway_tile_pick(data.zone, stream, west),
		};
		csim::ZonePosition const dst {
			.zone = data.zone,
			.position = (
				impl_scenario_doorway_tile_pick(data.zone, stream, !west)
			),
		};
		entt::entity const character = (
			csim::character_create(
				createInfo.registry,
				csim::CharacterCreateInfo {
					.position = src,
					.speed = csim::skCharacterWalkSpeed,
				}
			)
		);
		csim::character_path_set(
			createInfo.registry,
			character,
			csim::world_path_find(
				csim::WorldPathFindInfo {
					.src = src,
					.dst = dst,
					.scratch = scratch,
				}
			)
		);
		createInfo.registry.emplace<csim::CharacterComponentPerception>(
			character
		);
		data.characters.emplace_back(character);
	}
	csim::path_scratch_destroy(scratch);

	// -- systems
	csim::characters_perception_schedule_add(createInfo.schedule);
	csim::characters_speech_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_schedule_add(createInfo.schedule);
	csim::characters_facing_schedule_add(createInfo.schedule);
	csim::speech_schedule_add(createInfo.schedule);
}

// -----------------------------------------------------------------------------
// -- plaza
// -----------------------------------------------------------------------------

static constexpr u32v2 skImplScenarioPlazaDim { 40u, 24u };
static constexpr u32 skImplScenarioPlazaCharactersPerHome = 2u;

// makes the region the single area of a new site
auto impl_scenario_site_create(
	ImplScenarioData & data,
	char const * const name,
	csim::WorldSiteKind const kind,
	csim::ZoneRegion const region
) -> csim::WorldSite
{
	// -- what its area is for
	csim::WorldSiteAreaRole const role = (
		kind == csim::WorldSiteKind::Workplace
		? csim::WorldSiteAreaRole::Desks
		: csim::WorldSiteAreaRole::General
	);

	// -- site
	csim::WorldSite const site = (
		csim::world_site_create(
			csim::WorldSiteCreateInfo { .name = name, .kind = kind }
		)
	);
	csim::world_site_area_add(site, { .region = region, .role = role });
	data.sites.emplace_back(site);
	return site;
}

struct ImplScenarioRoomCreateInfo {
	char const * name;
	// outer walls, inclusive
	i32bbox2 bounds;
	srat::slice<i32v2 const> doors;
	csim::WorldSiteKind kind;
};

// builds walls around a wooden floor, with doors in the walls
static
auto impl_scenario_walls_build(
	csim::Zone const zone,
	i32bbox2 const bounds,
	srat::slice<i32v2 const> const doors
) -> void
{
	// -- walls and floor
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			bool const edge = (
				x == bounds.min.x || x == bounds.max.x
				|| y == bounds.min.y || y == bounds.max.y
			);
			csim::zone_tile_set(
				zone,
				{ x, y },
				edge ? skImplScenarioWall : skImplScenarioWood
			);
		}
	}

	// -- doors
	for (i32v2 const door : doors) {
		csim::zone_tile_set(
			zone,
			door,
			csim::Tile {
				.kind = csim::TileKind::Door,
				.material = csim::TileMaterial::Wood,
				.height = csim::TileHeight::Full,
			}
		);
	}
}

// builds a walled, wooden floored room and returns the region of its floor
static
auto impl_scenario_room_create(
	ImplScenarioData & data,
	ImplScenarioRoomCreateInfo const & roomInfo
) -> csim::ZoneRegion
{
	i32bbox2 const bounds = roomInfo.bounds;
	impl_scenario_walls_build(data.zone, bounds, roomInfo.doors);

	// -- region over the floor
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = roomInfo.name,
			.zone = data.zone,
			.bounds = {
				bounds.min + i32v2 { 1, 1 },
				bounds.max - i32v2 { 1, 1 },
			},
		}
	);
	data.regions.emplace_back(region);
	impl_scenario_site_create(data, roomInfo.name, roomInfo.kind, region);
	return region;
}

// range of hours until a character is first hungry
static constexpr u32 skImplScenarioFirstHungerHoursMax = 6u;

struct ImplScenarioHouseholdCreateInfo {
	entt::registry & registry;
	u64 worldSeed;
	// numbers the household, from one
	u32 number;
	csim::ZoneRegion home;
	srat::slice<entt::entity const> members;
};

// how much people living together like each other to begin with
static constexpr i8 skImplScenarioFamilyLiking = 40;

// makes the character know everyone it lives with
static
auto impl_scenario_family_acquaint(
	entt::registry & registry,
	entt::entity const character,
	srat::slice<entt::entity const> const family
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	auto const tie = [&](
		csim::MemoryPersona const from,
		csim::MemoryPersona const to,
		csim::MemoryTieKind const kind,
		i8 const strength
	) {
		memory.tiesMut().change(
			from,
			to,
			kind,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Cohabitation,
				.change = strength,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
	};
	std::vector<csim::MemoryPersona> people { csim::skMemoryPersonaSelf };
	for (entt::entity const other : family) {
		// -- by face and name
		if (other == character) { continue; }
		csim::MemoryPersona const persona = memory.observe(
			csim::MemoryPersonaObservation {
				.entity = other,
				.appearance = (
					registry.get<csim::CharacterComponentAppearance>(other).value
				),
				.cues = (
					static_cast<u8>(csim::MemoryPersonaCue::Face)
					| static_cast<u8>(csim::MemoryPersonaCue::Voice)
				),
				.name = (
					registry.get<csim::CharacterComponentName>(other).value
				),
			},
			{}
		);

		// -- along with all the others
		for (csim::MemoryPersona const known : people) {
			i8 const liking = skImplScenarioFamilyLiking;
			tie(known, persona, csim::MemoryTieKind::Household, 100);
			tie(known, persona, csim::MemoryTieKind::Liking, liking);
			tie(persona, known, csim::MemoryTieKind::Liking, liking);
		}
		people.emplace_back(persona);

		// -- whom it never falls out of love with for long
		memory.tiesMut().impress(
			persona,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Cohabitation,
				.change = skImplScenarioFamilyLiking,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
	}
}

// creates a household with its own chat and a random amount of food, and
//   gives its members what they need to live in it
static
auto impl_scenario_household_create(
	ImplScenarioData & data,
	ImplScenarioHouseholdCreateInfo const & householdInfo
) -> csim::Household
{
	// -- chat and household
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = householdInfo.worldSeed,
			.time = 0u,
			.entity = householdInfo.number,
			.tag = csim::hash_tag("scenario-household"),
		}
	);
	std::string const name = std::format("home {}", householdInfo.number);
	csim::CommsChannel const channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo {
				.name = name.c_str(),
				.kind = csim::CommsChannelKind::Home,
			}
		)
	);
	data.channels.emplace_back(channel);
	csim::Household const household = csim::household_create(
		csim::HouseholdCreateInfo {
			.name = name.c_str(),
			.home = *csim::world_site_of_region(householdInfo.home),
			.channel = channel,
			.food = stream.nextU32Range(0u, csim::skHouseholdFoodMax + 1u),
		}
	);
	data.households.emplace_back(household);

	// -- names of everyone already in a household
	entt::registry & registry = householdInfo.registry;
	std::vector<csim::CharacterName> taken {};
	auto const housed = registry.view<
		csim::CharacterComponentHousehold const,
		csim::CharacterComponentName const
	>();
	for (entt::entity const character : housed) {
		taken.emplace_back(
			housed.get<csim::CharacterComponentName const>(character).value
		);
	}

	// -- members, sharing a family name and first hungry at staggered times
	u16 const family = (
		registry.get<csim::CharacterComponentName>(
			householdInfo.members[0]
		).value.family
	);
	for (entt::entity const member : householdInfo.members) {
		csim::household_member_add(household, member);
		csim::comms_channel_member_add(channel, member);
		csim::CharacterName & memberName = (
			registry.get<csim::CharacterComponentName>(member).value
		);
		memberName = (
			csim::character_name_unique(
				csim::CharacterName { .given = memberName.given, .family = family },
				{ taken.data(), taken.size() }
			)
		);
		taken.emplace_back(memberName);
		u32 const hungerTicks = (
			stream.nextU32Range(
				0u,
				static_cast<u32>(
					skImplScenarioFirstHungerHoursMax * csim::skCalendarTicksPerHour
				)
			)
		);
		registry.emplace<csim::CharacterComponentHousehold>(
			member,
			csim::CharacterComponentHousehold { .household = household }
		);
		registry.emplace<csim::CharacterComponentHunger>(
			member,
			csim::CharacterComponentHunger { .hungryAt = { hungerTicks } }
		);
		registry.emplace<csim::CharacterComponentActivity>(
			member,
			csim::CharacterComponentActivity {
				.kind = csim::CharacterActivityKind::Idle,
				.until = {},
			}
		);
		// -- with a key to the home
		registry.emplace<csim::CharacterComponentInventory>(member).add(
			csim::ItemKind::Key,
			1u,
			csim::household_home(household).id
		);
	}

	// -- who know each other, and get along
	for (entt::entity const member : householdInfo.members) {
		impl_scenario_family_acquaint(registry, member, householdInfo.members);
	}
	return household;
}

// returns the appearance with a face and voice nobody else has
static
auto impl_scenario_appearance_unique(
	entt::registry const & registry,
	csim::CharacterAppearance const & appearance
) -> csim::CharacterAppearance
{
	csim::CharacterAppearance unique = appearance;
	auto const taken = [&](auto const member) {
		for (
			auto const [character, other]
			: registry.view<csim::CharacterComponentAppearance const>().each()
		) {
			if (other.value.*member == unique.*member) { return true; }
		}
		return false;
	};
	while (taken(&csim::CharacterAppearance::face)) { unique.face += 1u; }
	while (taken(&csim::CharacterAppearance::voice)) { unique.voice += 1u; }
	return unique;
}

// chance of someone being a stalker
static constexpr f32 skImplScenarioStalkerChance = 0.02f;

// returns the traits as they would be on someone of the sex, no woman with a
//   beard and the deepest and highest voices kept to men and women
static
auto impl_scenario_traits_sexed(
	csim::CharacterTraits const & traits,
	csim::PersonSex const sex
) -> csim::CharacterTraits
{
	// values, counted from one, as named in character traits
	static constexpr u32 skNoBeard = 1u;
	static constexpr u32 skDeepVoice = 1u;
	static constexpr u32 skHighVoice = 3u;
	csim::CharacterTraits sexed = traits;
	u32 const pitch = traits.get(csim::CharacterTrait::Pitch);
	if (sex == csim::PersonSex::Female) {
		sexed.set(csim::CharacterTrait::Beard, skNoBeard);
		if (pitch == skDeepVoice) {
			sexed.set(csim::CharacterTrait::Pitch, skHighVoice);
		}
	} else if (pitch == skHighVoice) {
		sexed.set(csim::CharacterTrait::Pitch, skDeepVoice);
	}
	return sexed;
}

// creates a character at a free tile of its home, with an empty agenda
static
auto impl_scenario_resident_create(
	ImplScenarioData & data,
	entt::registry & registry,
	u64 const worldSeed,
	csim::ZoneRegion const home
) -> entt::entity
{
	// -- free tile at home
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = data.characters.size(),
			.tag = csim::hash_tag("scenario-resident-spawn"),
		}
	);
	std::optional<csim::ZonePosition> const position = (
		csim::zone_region_free_tile_pick(home, stream)
	);
	SRAT_ASSERT(position.has_value());

	// -- looks, some of which it shares with its household
	csim::SampleStream familyStream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = data.households.size(),
			.tag = csim::hash_tag("scenario-resident-family"),
		}
	);
	csim::CharacterTraits const family = (
		csim::character_traits_sample(familyStream)
	);
	csim::CharacterAppearance appearance = (
		csim::character_appearance_sample(stream)
	);
	appearance.traits = (
		csim::character_traits_relate(appearance.traits, family, stream)
	);

	// -- and a sex, which shows in the beard and voice
	csim::SampleStream sexStream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = data.characters.size(),
			.tag = csim::hash_tag("scenario-resident-sex"),
		}
	);
	csim::PersonSex const sex = csim::person_sex_sample(sexStream);
	appearance.traits = impl_scenario_traits_sexed(appearance.traits, sex);

	// -- character and its components
	entt::entity const character = (
		csim::character_create(
			registry,
			csim::CharacterCreateInfo {
				.position = *position,
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
	registry.emplace<csim::CharacterComponentPerson>(
		character,
		csim::CharacterComponentPerson {
			.id = csim::person_create(
				csim::PersonCreateInfo { .entity = character, .sex = sex }
			),
		}
	);
	registry.emplace<csim::CharacterComponentAgenda>(character);
	registry.emplace<csim::CharacterComponentPerception>(character);
	registry.emplace<csim::CharacterComponentConversation>(character);
	registry.emplace<csim::CharacterComponentMemory>(character);
	registry.emplace<csim::CharacterComponentTransit>(character);
	registry.emplace<csim::CharacterComponentHearing>(character);
	registry.emplace<csim::CharacterComponentErrand>(character);
	registry.emplace<csim::CharacterComponentWatch>(character);
	registry.emplace<csim::CharacterComponentFollow>(character);
	registry.emplace<csim::CharacterComponentCult>(character);
	registry.emplace<csim::CharacterComponentMood>(character);
	registry.emplace<csim::CharacterComponentBurglar>(character);
	registry.emplace<csim::CharacterComponentWitness>(character);
	registry.emplace<csim::CharacterComponentSuspicion>(character);
	registry.emplace<csim::CharacterComponentGlance>(character);
	registry.emplace<csim::CharacterComponentInvestigation>(character);
	registry.emplace<csim::CharacterComponentIntoxication>(
		character,
		csim::CharacterComponentIntoxication { .level = 0u }
	);
	csim::SampleStream personalityStream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = data.characters.size(),
			.tag = csim::hash_tag("scenario-resident-personality"),
		}
	);
	csim::SampleStream inclinationStream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = data.characters.size(),
			.tag = csim::hash_tag("scenario-resident-inclination"),
		}
	);
	registry.emplace<csim::CharacterComponentPersonality>(
		character,
		csim::CharacterComponentPersonality {
			.value = csim::character_personality_sample(personalityStream),
		}
	);
	registry.emplace<csim::CharacterComponentInclination>(
		character,
		csim::character_inclination_sample(
			registry.get<csim::CharacterComponentPersonality>(character).value,
			inclinationStream
		)
	);
	if (personalityStream.nextChance(skImplScenarioStalkerChance)) {
		registry.emplace<csim::CharacterComponentStalker>(character);
	}
	registry.emplace<csim::CharacterComponentAppearance>(
		character,
		csim::CharacterComponentAppearance {
			.value = impl_scenario_appearance_unique(
				registry,
				appearance
			),
		}
	);
	registry.emplace<csim::CharacterComponentName>(
		character,
		csim::CharacterComponentName {
			.value = csim::character_name_sample(stream),
		}
	);
	registry.emplace<csim::CharacterComponentComms>(
		character,
		csim::CharacterComponentComms { .nextCheck = { 0u } }
	);
	registry.emplace<csim::CharacterComponentContacts>(character);
	registry.emplace<csim::CharacterComponentRomance>(character);
	registry.emplace<csim::CharacterComponentReporter>(character);
	registry.emplace<csim::shim::CharacterComponentIdleRegion>(
		character,
		csim::shim::CharacterComponentIdleRegion { .region = home }
	);
	data.characters.emplace_back(character);
	return character;
}

// adds the systems of a town where people live in households, shop, and work
//   when there are workplaces
auto impl_scenario_town_systems_add(
	ImplScenarioData const & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{
	// -- sites to shop at
	std::vector<csim::WorldSite> stores {};
	for (csim::WorldSite const site : data.sites) {
		if (csim::world_site_kind(site) != csim::WorldSiteKind::Store) {
			continue;
		}
		stores.emplace_back(site);
	}

	// -- systems
	csim::households_schedule_add(createInfo.schedule, createInfo.worldSeed);
	csim::characters_perception_schedule_add(createInfo.schedule);
	csim::characters_watch_schedule_add(createInfo.schedule);
	csim::characters_memory_schedule_add(createInfo.schedule);
	csim::characters_demeanour_schedule_add(createInfo.schedule);
	csim::doors_schedule_add(createInfo.schedule);
	if (!data.workplaces.empty()) {
		csim::characters_glance_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	csim::characters_conversation_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_argument_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_question_schedule_add(createInfo.schedule);
	csim::characters_comms_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_contacts_schedule_add(createInfo.schedule);
	csim::characters_romance_schedule_add(createInfo.schedule);
	if (!data.workplaces.empty()) {
		csim::characters_routine_schedule_add(createInfo.schedule);
		csim::characters_appointment_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	// made ahead, as nobody may have one when systems first look for it
	(void)createInfo.registry.storage<csim::CharacterComponentStalker>();
	csim::characters_mood_schedule_add(createInfo.schedule);
	csim::characters_stalk_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	if (!data.workplaces.empty()) {
		csim::characters_crime_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
		// made ahead, as nobody may have one when systems first look for it
		(void)createInfo.registry.storage<csim::CharacterComponentOfficer>();
		(void)createInfo.registry.storage<csim::CharacterComponentJailed>();
		csim::characters_police_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	if (!csim::cults().empty()) {
		csim::characters_cult_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	if (!data.venues.empty()) {
		csim::characters_intoxication_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed,
			{ data.strollSpots.data(), data.strollSpots.size() }
		);
		csim::characters_errand_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed,
			{ data.strollSpots.data(), data.strollSpots.size() }
		);
		csim::characters_outing_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed,
			{ data.strollSpots.data(), data.strollSpots.size() }
		);
	}
	csim::characters_household_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed,
		{ stores.data(), stores.size() }
	);
	csim::characters_agenda_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::shim::characters_idle_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_speech_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	if (!csim::teams().empty()) {
		csim::matches_schedule_add(createInfo.schedule, createInfo.worldSeed);
	}
	csim::characters_schedule_add(createInfo.schedule);
	if (!data.transitLines.empty()) {
		csim::characters_transit_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	if (!data.workplaces.empty()) {
		csim::characters_delivery_schedule_add(
			createInfo.schedule,
			createInfo.worldSeed
		);
	}
	csim::characters_facing_schedule_add(createInfo.schedule);
	csim::speech_schedule_add(createInfo.schedule);
	csim::comms_schedule_add(createInfo.schedule);
	// -- last, to record where everyone ended up this tick
	csim::footage_schedule_add(createInfo.schedule);
}

static
auto impl_scenario_plaza_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{
	data.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "plaza",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = skImplScenarioPlazaDim,
			.fill = skImplScenarioConcrete,
		}
	);

	// -- homes along the top and bottom, doors facing the middle
	std::vector<csim::ZoneRegion> homes;
	for (i32 column = 0; column < 4; ++column) {
		i32 const minX = 1 + column * 10;
		i32 const doorX = minX + 4;
		srat::array<i32v2, 1> const topDoor {{ { doorX, 5 } }};
		homes.emplace_back(
			impl_scenario_room_create(
				data,
				ImplScenarioRoomCreateInfo {
					.name = "home",
					.bounds = { { minX, 1 }, { minX + 7, 5 } },
					.doors = { topDoor.ptr(), topDoor.size() },
					.kind = csim::WorldSiteKind::Home,
				}
			)
		);
		srat::array<i32v2, 1> const bottomDoor {{ { doorX, 18 } }};
		homes.emplace_back(
			impl_scenario_room_create(
				data,
				ImplScenarioRoomCreateInfo {
					.name = "home",
					.bounds = { { minX, 18 }, { minX + 7, 22 } },
					.doors = { bottomDoor.ptr(), bottomDoor.size() },
					.kind = csim::WorldSiteKind::Home,
				}
			)
		);
	}

	// -- meeting places in the middle
	srat::array<i32v2, 2> const tavernDoors {{ { 6, 11 }, { 17, 11 } }};
	impl_scenario_room_create(
		data,
		ImplScenarioRoomCreateInfo {
			.name = "tavern",
			.bounds = { { 6, 8 }, { 17, 14 } },
			.doors = { tavernDoors.ptr(), tavernDoors.size() },
			.kind = csim::WorldSiteKind::Meeting,
		}
	);
	csim::ZoneRegion const square = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "square",
			.zone = data.zone,
			.bounds = { { 22, 8 }, { 33, 14 } },
		}
	);
	data.regions.emplace_back(square);
	impl_scenario_site_create(
		data,
		"square",
		csim::WorldSiteKind::Meeting,
		square
	);

	// -- store on the east side, door facing the square
	srat::array<i32v2, 1> const storeDoor {{ { 35, 11 } }};
	impl_scenario_room_create(
		data,
		ImplScenarioRoomCreateInfo {
			.name = "store",
			.bounds = { { 35, 8 }, { 39, 14 } },
			.doors = { storeDoor.ptr(), storeDoor.size() },
			.kind = csim::WorldSiteKind::Store,
		}
	);

	// -- characters waiting at home with empty agendas
	entt::registry & registry = createInfo.registry;
	for (usize home = 0u; home < homes.size(); ++home) {
		for (u32 slot = 0u; slot < skImplScenarioPlazaCharactersPerHome; ++slot) {
			impl_scenario_resident_create(
				data,
				registry,
				createInfo.worldSeed,
				homes[home]
			);
		}
	}

	// -- a household per home
	for (usize home = 0u; home < homes.size(); ++home) {
		srat::slice<entt::entity const> const members {
			data.characters.data() + home * skImplScenarioPlazaCharactersPerHome,
			skImplScenarioPlazaCharactersPerHome,
		};
		impl_scenario_household_create(
			data,
			ImplScenarioHouseholdCreateInfo {
				.registry = registry,
				.worldSeed = createInfo.worldSeed,
				.number = static_cast<u32>(home) + 1u,
				.home = homes[home],
				.members = members,
			}
		);
	}

	impl_scenario_town_systems_add(data, createInfo);
}

// town layout: rows of houses above and below a central band, in tiles
static constexpr u32 skImplScenarioTownColumns = 10u;
static constexpr u32 skImplScenarioTownRowsPerSide = 5u;
static constexpr i32v2 skImplScenarioTownHouseDim { 7, 6 };
static constexpr i32v2 skImplScenarioTownHousePitch { 9, 8 };
static constexpr i32 skImplScenarioTownBandTop = 41;
static constexpr i32 skImplScenarioTownBandHeight = 14;
static constexpr i32 skImplScenarioTownOfficesTop = 97;
static constexpr u32v2 skImplScenarioTownDim { 128u, 121u };
static constexpr u32 skImplScenarioTownMembersMax = 4u;
static constexpr u32 skImplScenarioTownTeams = 2u;

static constexpr csim::Tile skImplScenarioWindow {
	.kind = csim::TileKind::Window,
	.material = csim::TileMaterial::Glass,
	.height = csim::TileHeight::Full,
};

// puts a window either side of the door, in the same wall
static
auto impl_scenario_windows_build(
	csim::Zone const zone,
	i32v2 const door,
	i32 const apart
) -> void
{
	for (i32 const side : { -apart, apart }) {
		csim::zone_tile_set(zone, door + i32v2 { side, 0 }, skImplScenarioWindow);
	}
}

// builds a house with its door in the middle of its bottom wall, between two
//   windows
static
auto impl_scenario_town_house_create(
	ImplScenarioData & data,
	i32v2 const min
) -> csim::ZoneRegion
{
	i32v2 const max = min + skImplScenarioTownHouseDim - i32v2 { 1, 1 };
	srat::array<i32v2, 1> const door {{
		{ min.x + skImplScenarioTownHouseDim.x / 2, max.y },
	}};
	csim::ZoneRegion const house = impl_scenario_room_create(
		data,
		ImplScenarioRoomCreateInfo {
			.name = "house",
			.bounds = { min, max },
			.doors = { door.ptr(), door.size() },
			.kind = csim::WorldSiteKind::Home,
		}
	);
	impl_scenario_windows_build(data.zone, door[0], 2);
	return house;
}

// makes the region a venue with the hours and seats of its kind, with more
//   seats the larger the size
auto impl_scenario_venue_create(
	ImplScenarioData & data,
	csim::VenueKind const kind,
	csim::ZoneRegion const region,
	u32 const size
) -> void
{
	// -- hours and seats
	struct Terms { u32 seats; u64 opens; u64 hours; };
	auto const terms = [kind]() -> Terms {
		switch (kind) {
			case csim::VenueKind::Tavern: return { 20u, 10u, 16u };
			case csim::VenueKind::Restaurant: return { 16u, 16u, 7u };
			case csim::VenueKind::GamesHall: return { 24u, 10u, 17u };
			case csim::VenueKind::SportsField: return { 40u, 6u, 16u };
			case csim::VenueKind::Park: return { 40u, 0u, 24u };
			case csim::VenueKind::Square: return { 40u, 0u, 24u };
			case csim::VenueKind::Cafe: return { 16u, 6u, 14u };
			case csim::VenueKind::Newsstand: return { 8u, 5u, 16u };
		}
		return {};
	}();

	// -- venue
	data.venues.emplace_back(
		csim::venue_create(
			csim::VenueCreateInfo {
				.kind = kind,
				.region = region,
				.seats = terms.seats * size,
				.opens = csim::calendar_hours(terms.opens),
				.openLength = csim::calendar_hours(terms.hours),
			}
		)
	);
}

// lays grass over the box and makes it an open air venue
static
auto impl_scenario_lawn_create(
	ImplScenarioData & data,
	char const * const name,
	csim::VenueKind const kind,
	i32bbox2 const bounds,
	u32 const size = 1u
) -> void
{
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			csim::zone_tile_set(data.zone, { x, y }, skImplScenarioGrass);
		}
	}
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = name,
			.zone = data.zone,
			.bounds = bounds,
		}
	);
	data.regions.emplace_back(region);
	impl_scenario_site_create(
		data,
		name,
		csim::WorldSiteKind::Meeting,
		region
	);
	impl_scenario_venue_create(data, kind, region, size);
}

// makes part of a lawn a pitch, with room to watch from above it
auto impl_scenario_match_field_create(
	ImplScenarioData & data,
	i32bbox2 const lawn
) -> void
{
	auto const region = [&](char const * const name, i32bbox2 const bounds) {
		csim::ZoneRegion const created = csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = name,
				.zone = data.zone,
				.bounds = bounds,
			}
		);
		data.regions.emplace_back(created);
		return created;
	};
	i32 const height = lawn.max.y - lawn.min.y + 1;
	i32 const standsBottom = lawn.min.y + height / 5;
	csim::match_field_add(
		csim::MatchField {
			.pitch = region(
				"pitch",
				{
					{ lawn.min.x + 2, standsBottom + 2 },
					{ lawn.max.x - 2, lawn.max.y - height / 5 },
				}
			),
			.stands = region(
				"stands",
				{ lawn.min, { lawn.max.x, standsBottom } }
			),
		}
	);
}

// puts a newsstand on the ground, its counter a row three tiles wide from the
//   point with room to stand above it
static
auto impl_scenario_newsstand_create(
	ImplScenarioData & data,
	char const * const name,
	i32v2 const counter
) -> void
{
	for (i32 x = counter.x; x < counter.x + 3; ++x) {
		csim::zone_tile_set(data.zone, { x, counter.y }, skImplScenarioFurniture);
	}
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = name,
			.zone = data.zone,
			.bounds = {
				counter - i32v2 { 1, 2 },
				counter + i32v2 { 3, -1 },
			},
		}
	);
	data.regions.emplace_back(region);
	impl_scenario_site_create(
		data,
		name,
		csim::WorldSiteKind::Meeting,
		region
	);
	impl_scenario_venue_create(data, csim::VenueKind::Newsstand, region);
}

// builds a church of each faith within the boxes, with double doors at the
//   points
struct ImplScenarioChurchCreateInfo {
	csim::Faith faith;
	char const * name;
	i32bbox2 bounds;
	srat::array<i32v2, 2> doors;
};

static
auto impl_scenario_church_create(
	ImplScenarioData & data,
	ImplScenarioChurchCreateInfo const & churchInfo
) -> void
{
	csim::ZoneRegion const region = impl_scenario_room_create(
		data,
		ImplScenarioRoomCreateInfo {
			.name = churchInfo.name,
			.bounds = churchInfo.bounds,
			.doors = { churchInfo.doors.ptr(), churchInfo.doors.size() },
			.kind = csim::WorldSiteKind::Meeting,
		}
	);
	data.churches.emplace_back(
		ImplScenarioChurch { .faith = churchInfo.faith, .region = region }
	);
	std::optional<csim::WorldSite> const site = (
		csim::world_site_of_region(region)
	);
	SRAT_ASSERT(site.has_value());
	csim::faith_church_add(churchInfo.faith, *site);
}

// builds places to go out to along the east edge of town
static
auto impl_scenario_town_leisure_create(ImplScenarioData & data) -> void
{
	// -- open air
	impl_scenario_lawn_create(
		data,
		"sports field",
		csim::VenueKind::SportsField,
		{ { 97, 3 }, { 123, 20 } }
	);
	impl_scenario_match_field_create(data, { { 97, 3 }, { 123, 20 } });
	srat::array<ImplScenarioChurchCreateInfo, 3> const churches {{
		{
			csim::Faith::Hearth,
			"hearth church",
			{ { 113, 82 }, { 125, 91 } },
			{{ { 113, 86 }, { 113, 87 } }},
		},
		{
			csim::Faith::Tide,
			"tide church",
			{ { 116, 25 }, { 126, 36 } },
			{{ { 116, 30 }, { 116, 31 } }},
		},
		{
			csim::Faith::Lantern,
			"lantern church",
			{ { 97, 95 }, { 109, 105 } },
			{{ { 97, 99 }, { 97, 100 } }},
		},
	}};
	for (ImplScenarioChurchCreateInfo const & church : churches) {
		impl_scenario_church_create(data, church);
	}
	impl_scenario_lawn_create(
		data,
		"park",
		csim::VenueKind::Park,
		{ { 97, 58 }, { 123, 77 } }
	);

	// -- buildings, with double doors towards town
	struct Building {
		char const * name;
		csim::VenueKind kind;
		i32bbox2 bounds;
		i32v2 door;
	};
	srat::array<Building, 7> const buildings {{
		{
			"games hall",
			csim::VenueKind::GamesHall,
			{ { 97, 25 }, { 113, 36 } },
			{ 97, 30 },
		},
		{
			"corner tavern",
			csim::VenueKind::Tavern,
			{ { 97, 43 }, { 108, 52 } },
			{ 97, 47 },
		},
		{
			"restaurant",
			csim::VenueKind::Restaurant,
			{ { 113, 43 }, { 123, 52 } },
			{ 113, 47 },
		},
		{
			"last tavern",
			csim::VenueKind::Tavern,
			{ { 97, 82 }, { 108, 91 } },
			{ 97, 86 },
		},
		{
			"square cafe",
			csim::VenueKind::Cafe,
			{ { 30, 43 }, { 36, 52 } },
			{ 30, 47 },
		},
		{
			"office cafe",
			csim::VenueKind::Cafe,
			{ { 30, 111 }, { 44, 118 } },
			{ 44, 114 },
		},
		{
			"south cafe",
			csim::VenueKind::Cafe,
			{ { 66, 111 }, { 80, 118 } },
			{ 66, 114 },
		},
	}};
	for (Building const & building : buildings) {
		srat::array<i32v2, 2> const doors {{
			building.door,
			building.door + i32v2 { 0, 1 },
		}};
		csim::ZoneRegion const region = (
			impl_scenario_room_create(
				data,
				ImplScenarioRoomCreateInfo {
					.name = building.name,
					.bounds = building.bounds,
					.doors = { doors.ptr(), doors.size() },
					.kind = csim::WorldSiteKind::Meeting,
				}
			)
		);
		impl_scenario_venue_create(data, building.kind, region);
	}

	// -- newsstands
	impl_scenario_newsstand_create(data, "office newsstand", { 22, 96 });
	impl_scenario_newsstand_create(data, "south newsstand", { 66, 96 });
	impl_scenario_newsstand_create(data, "east newsstand", { 92, 54 });
	impl_scenario_newsstand_create(data, "north newsstand", { 92, 22 });
}

// picks crossings between the houses to stroll past
static
auto impl_scenario_town_stroll_spots_create(ImplScenarioData & data) -> void
{
	for (i32 const y : { 7, 23, 61, 77 }) {
		for (i32 const x : { 8, 35, 62, 89 }) {
			csim::ZoneRegion const spot = csim::zone_region_create(
				csim::ZoneRegionCreateInfo {
					.name = "crossing",
					.zone = data.zone,
					.bounds = { { x, y }, { x + 1, y + 1 } },
				}
			);
			data.regions.emplace_back(spot);
			data.strollSpots.emplace_back(spot);
		}
	}
}

// builds the tavern, square and stores in the band between the houses
static
auto impl_scenario_town_center_create(ImplScenarioData & data) -> void
{
	i32 const bandBottom = (
		skImplScenarioTownBandTop + skImplScenarioTownBandHeight - 1
	);
	i32 const top = skImplScenarioTownBandTop + 2;
	i32 const bottom = bandBottom - 2;

	// -- tavern, open to both streets
	srat::array<i32v2, 2> const tavernDoors {{ { 8, top }, { 8, bottom } }};
	csim::ZoneRegion const tavern = (
		impl_scenario_room_create(
			data,
			ImplScenarioRoomCreateInfo {
				.name = "old tavern",
				.bounds = { { 3, top }, { 14, bottom } },
				.doors = { tavernDoors.ptr(), tavernDoors.size() },
				.kind = csim::WorldSiteKind::Meeting,
			}
		)
	);
	impl_scenario_venue_create(data, csim::VenueKind::Tavern, tavern);

	// -- open square
	csim::ZoneRegion const square = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "square",
			.zone = data.zone,
			.bounds = { { 18, top }, { 28, bottom } },
		}
	);
	data.regions.emplace_back(square);
	impl_scenario_site_create(
		data,
		"square",
		csim::WorldSiteKind::Meeting,
		square
	);
	impl_scenario_venue_create(data, csim::VenueKind::Square, square);

	// -- two large stores, with double doors onto both streets
	for (i32 const minX : { 39, 66 }) {
		i32 const maxX = minX + 23;
		i32 const doorX = (minX + maxX) / 2;
		srat::array<i32v2, 4> const doors {{
			{ doorX, top }, { doorX + 1, top },
			{ doorX, bottom }, { doorX + 1, bottom },
		}};
		impl_scenario_room_create(
			data,
			ImplScenarioRoomCreateInfo {
				.name = minX < 50 ? "west store" : "east store",
				.bounds = { { minX, top }, { maxX, bottom } },
				.doors = { doors.ptr(), doors.size() },
				.kind = csim::WorldSiteKind::Store,
			}
		);
	}
}

struct ImplScenarioAreaCreateInfo {
	csim::Zone zone;
	std::string name;
	i32bbox2 bounds;
	csim::WorldSite site;
	csim::WorldSiteAreaRole role;
};

// creates a region as an area of a site
static
auto impl_scenario_area_create(
	ImplScenarioData & data,
	ImplScenarioAreaCreateInfo const & areaInfo
) -> csim::ZoneRegion
{
	csim::ZoneRegion const region = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = areaInfo.name.c_str(),
			.zone = areaInfo.zone,
			.bounds = areaInfo.bounds,
		}
	);
	data.regions.emplace_back(region);
	csim::world_site_area_add(
		areaInfo.site,
		{ .region = region, .role = areaInfo.role }
	);
	return region;
}

// how an office is laid out, in tiles from the building's corner
struct ImplScenarioOfficeLayout {
	i32v2 dim;
	// floors above the ground
	u32 floors;
	i32bbox2 stairwell;
	std::vector<i32v2> stairs;
	i32bbox2 lobby;
	srat::array<i32bbox2, 2> desks;
	// doors on the far side too
	bool backDoors;
};

static
auto impl_scenario_office_small() -> ImplScenarioOfficeLayout
{
	return ImplScenarioOfficeLayout {
		.dim = { 20, 12 },
		.floors = 2u,
		.stairwell = { { 1, 4 }, { 3, 7 } },
		.stairs = { { 2, 5 }, { 2, 6 } },
		.lobby = { { 4, 1 }, { 18, 10 } },
		.desks = {{
			{ { 6, 1 }, { 18, 4 } },
			{ { 6, 7 }, { 18, 10 } },
		}},
		.backDoors = false,
	};
}

static
auto impl_scenario_office_large(u32 const floors) -> ImplScenarioOfficeLayout
{
	return ImplScenarioOfficeLayout {
		.dim = { 40, 28 },
		.floors = floors,
		.stairwell = { { 1, 10 }, { 5, 17 } },
		.stairs = { { 2, 12 }, { 2, 13 }, { 2, 14 }, { 2, 15 } },
		.lobby = { { 6, 1 }, { 38, 26 } },
		.desks = {{
			{ { 8, 1 }, { 38, 12 } },
			{ { 8, 15 }, { 38, 26 } },
		}},
		.backDoors = true,
	};
}

// returns the box moved by the offset
static
auto impl_scenario_box_offset(
	i32bbox2 const box,
	i32v2 const offset
) -> i32bbox2
{
	return { .min = box.min + offset, .max = box.max + offset };
}

// builds an office with a lobby on the ground and desks on the floors above,
//   joined by stairs
static
auto impl_scenario_town_office_create(
	ImplScenarioData & data,
	ImplScenarioOfficeLayout const & layout,
	char const * const name,
	i32v2 const corner
) -> csim::WorldSite
{
	// -- ground floor, doors onto the street above it
	i32bbox2 const bounds {
		.min = corner,
		.max = corner + layout.dim - i32v2 { 1, 1 },
	};
	i32 const doorX = (bounds.min.x + bounds.max.x) / 2;
	std::vector<i32v2> doors {
		{ doorX, bounds.min.y },
		{ doorX + 1, bounds.min.y },
	};
	if (layout.backDoors) {
		doors.emplace_back(i32v2 { doorX, bounds.max.y });
		doors.emplace_back(i32v2 { doorX + 1, bounds.max.y });
	}
	impl_scenario_walls_build(data.zone, bounds, { doors.data(), doors.size() });
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name,
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	data.sites.emplace_back(site);
	impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = data.zone,
			.name = std::format("{} lobby", name),
			.bounds = impl_scenario_box_offset(layout.lobby, corner),
			.site = site,
			.role = csim::WorldSiteAreaRole::Entrance,
		}
	);
	impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = data.zone,
			.name = std::format("{} stairs", name),
			.bounds = (
				impl_scenario_box_offset(layout.stairwell, corner)
			),
			.site = site,
			.role = csim::WorldSiteAreaRole::Stairwell,
		}
	);

	// -- floors above, each with stairs down to the one below
	csim::Zone below = data.zone;
	i32v2 belowOrigin = corner;
	for (u32 floor = 1u; floor <= layout.floors; ++floor) {
		std::string const floorName = std::format("{} floor {}", name, floor);
		csim::Zone const zone = csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = floorName.c_str(),
				.worldOrigin = corner,
				.level = static_cast<i32>(floor),
				.dim = {
					static_cast<u32>(layout.dim.x),
					static_cast<u32>(layout.dim.y),
				},
				.fill = skImplScenarioConcrete,
			}
		);
		data.floors.emplace_back(zone);
		impl_scenario_walls_build(
			zone,
			{ .min = { 0, 0 }, .max = layout.dim - i32v2 { 1, 1 } },
			{}
		);

		// -- stairs down
		impl_scenario_area_create(
			data,
			ImplScenarioAreaCreateInfo {
				.zone = zone,
				.name = std::format("{} stairs", floorName),
				.bounds = layout.stairwell,
				.site = site,
				.role = csim::WorldSiteAreaRole::Stairwell,
			}
		);
		for (i32v2 const stair : layout.stairs) {
			csim::zone_connect(
				csim::ZoneConnectInfo {
					.kind = csim::ZoneLinkKind::Stairs,
					.zoneA = below,
					.positionA = belowOrigin + stair,
					.zoneB = zone,
					.positionB = stair,
				}
			);
		}

		// -- desks at the far end from the stairs
		srat::array<char const *, 2> const sides {{ "north", "south" }};
		for (usize side = 0u; side < sides.size(); ++side) {
			impl_scenario_area_create(
				data,
				ImplScenarioAreaCreateInfo {
					.zone = zone,
					.name = std::format("{} {} desks", floorName, sides[side]),
					.bounds = layout.desks[side],
					.site = site,
					.role = csim::WorldSiteAreaRole::Desks,
				}
			);
		}
		below = zone;
		belowOrigin = { 0, 0 };
	}
	return site;
}

// builds an office that people can work at
static
auto impl_scenario_town_workplace_create(
	ImplScenarioData & data,
	ImplScenarioOfficeLayout const & layout,
	char const * const name,
	i32v2 const corner
) -> void
{
	csim::WorldSite const site = (
		impl_scenario_town_office_create(data, layout, name, corner)
	);
	data.workplaces.emplace_back(
		csim::workplace_create(
			csim::WorkplaceCreateInfo { .name = name, .site = site }
		)
	);
}

// builds four offices in a row below the lower houses
static
auto impl_scenario_town_offices_create(ImplScenarioData & data) -> void
{
	srat::array<char const *, 4> const names {{
		"office 1", "office 2", "office 3", "office 4",
	}};
	for (usize index = 0u; index < names.size(); ++index) {
		i32v2 const corner {
			2 + static_cast<i32>(index) * 22,
			skImplScenarioTownOfficesTop,
		};
		impl_scenario_town_workplace_create(
			data,
			impl_scenario_office_small(),
			names[index],
			corner
		);
	}
}

// chance a job is on the night shift rather than the day shift
static constexpr f32 skImplScenarioTownNightShiftChance = 0.1f;
static constexpr csim::CalendarDuration skImplScenarioTownNightShiftStart = (
	csim::calendar_hours(21u)
);

// earliest start of a day shift, and how many half hours later others start
static constexpr csim::CalendarDuration skImplScenarioTownShiftStartMin = (
	csim::calendar_hours(5u)
);
static constexpr u32 skImplScenarioTownShiftStartHalfHours = 12u;

// gives the resident a job at one of the workplaces, on the day or night
//   shift
auto impl_scenario_town_job_assign(
	entt::registry & registry,
	u64 const worldSeed,
	entt::entity const resident,
	u32 const residentIndex,
	srat::slice<csim::Workplace const> const workplaces
) -> void
{
	// -- unless it has one
	if (registry.all_of<csim::CharacterComponentJob>(resident)) { return; }

	// -- workplace and shift
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = residentIndex,
			.tag = csim::hash_tag("scenario-town-job"),
		}
	);
	csim::Workplace const workplace = workplaces[
		stream.nextU32Range(0u, static_cast<u32>(workplaces.size()))
	];
	bool const night = stream.nextChance(skImplScenarioTownNightShiftChance);
	csim::CalendarDuration const dayStart = (
		skImplScenarioTownShiftStartMin
		+ csim::calendar_minutes(30u) * stream.nextU32Range(
			0u,
			skImplScenarioTownShiftStartHalfHours + 1u
		)
	);
	csim::WorkShift const shift {
		// first five days of the week
		.weekdays = 0b011111u,
		.start = night ? skImplScenarioTownNightShiftStart : dayStart,
		.length = csim::calendar_hours(5u),
	};

	// -- the site's desk areas, filled in turn
	std::vector<csim::ZoneRegion> desks {};
	for (
		csim::WorldSiteArea const & area
		: csim::world_site_areas(csim::workplace_site(workplace))
	) {
		if (area.role != csim::WorldSiteAreaRole::Desks) { continue; }
		desks.emplace_back(area.region);
	}
	SRAT_ASSERT(!desks.empty());
	usize const hired = csim::workplace_workers(workplace).size();

	// -- hire
	csim::workplace_worker_add(workplace, resident);
	registry.emplace<csim::CharacterComponentJob>(
		resident,
		csim::CharacterComponentJob {
			.workplace = workplace,
			.desks = desks[hired % desks.size()],
			.shift = shift,
		}
	);
}

auto impl_scenario_home_vacant(
	csim::ScenarioCreateInfo const & createInfo,
	u64 const key
) -> bool
{
	// a stream of its own, so that a full town is built as it always was
	if (createInfo.populationPercent >= 100u) { return false; }
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = createInfo.worldSeed,
			.time = 0u,
			.entity = key,
			.tag = csim::hash_tag("scenario-home-vacant"),
		}
	);
	f32 const lived = static_cast<f32>(createInfo.populationPercent) / 100.0f;
	return stream.nextChance(1.0f - lived);
}

// returns how many of so many people there are, by the scenario's population,
//   at least one of any
static
auto impl_scenario_population_scale(
	csim::ScenarioCreateInfo const & createInfo,
	u32 const people
) -> u32
{
	if (people == 0u || createInfo.populationPercent >= 100u) { return people; }
	u64 const scaled = (
		(static_cast<u64>(people) * createInfo.populationPercent + 50u) / 100u
	);
	return std::max(static_cast<u32>(scaled), 1u);
}

// moves a household of new residents into the home
auto impl_scenario_town_household_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	csim::ZoneRegion const home,
	u32 const number,
	u32 const residentCount
) -> void
{
	// -- residents
	std::vector<entt::entity> residents {};
	for (u32 slot = 0u; slot < residentCount; ++slot) {
		residents.emplace_back(
			impl_scenario_resident_create(
				data,
				createInfo.registry,
				createInfo.worldSeed,
				home
			)
		);
	}

	// -- household
	impl_scenario_household_create(
		data,
		ImplScenarioHouseholdCreateInfo {
			.registry = createInfo.registry,
			.worldSeed = createInfo.worldSeed,
			.number = number,
			.home = home,
			.members = { residents.data(), residents.size() },
		}
	);
}

// -----------------------------------------------------------------------------
// -- eavesdrop
// -----------------------------------------------------------------------------
// rooms of people who never stop talking, each with someone to listen in from
//   closer and further away

static constexpr u32v2 skImplScenarioEavesdropDim { 65u, 35u };
static constexpr i32v2 skImplScenarioEavesdropRoom { 32, 17 };

// turns they talk for, which is to say forever
static constexpr u32 skImplScenarioEavesdropTurns = 1'000'000u;

// creates someone with their own face, name and memory, without any plans
static
auto impl_scenario_eavesdrop_person_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	i32v2 const position
) -> entt::entity
{
	entt::registry & registry = createInfo.registry;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = createInfo.worldSeed,
			.time = 0u,
			.entity = data.characters.size(),
			.tag = csim::hash_tag("scenario-eavesdrop"),
		}
	);
	entt::entity const character = csim::character_create(
		registry,
		csim::CharacterCreateInfo {
			.position = { .zone = data.zone, .position = position },
			.speed = csim::skCharacterWalkSpeed,
		}
	);
	registry.emplace<csim::CharacterComponentPerception>(character);
	registry.emplace<csim::CharacterComponentMemory>(character);
	registry.emplace<csim::CharacterComponentHearing>(character);
	registry.emplace<csim::CharacterComponentPersonality>(character);
	registry.emplace<csim::CharacterComponentAppearance>(
		character,
		csim::CharacterComponentAppearance {
			.value = csim::character_appearance_sample(stream),
		}
	);
	std::vector<csim::CharacterName> taken {};
	for (entt::entity const other : data.characters) {
		taken.emplace_back(
			registry.get<csim::CharacterComponentName>(other).value
		);
	}
	registry.emplace<csim::CharacterComponentName>(
		character,
		csim::CharacterComponentName {
			.value = csim::character_name_unique(
				csim::character_name_sample(stream),
				{ taken.data(), taken.size() }
			),
		}
	);
	data.characters.emplace_back(character);
	return character;
}

// gives the character things to say about people who aren't there
static
auto impl_scenario_eavesdrop_stories_add(
	entt::registry & registry,
	entt::entity const character,
	u64 const worldSeed
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("scenario-eavesdrop-stories"),
		}
	);
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	for (u32 index = 0u; index < 6u; ++index) {
		csim::CharacterName const name = csim::character_name_sample(stream);
		csim::MemoryPersona const persona = memory.observe(
			csim::MemoryPersonaObservation {
				.entity = entt::null,
				.appearance = csim::character_appearance_sample(stream),
				.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
				.name = name,
			},
			{}
		);
		i8 const liking = stream.nextChance(0.5f) ? 60 : -60;
		memory.tiesMut().change(
			csim::skMemoryPersonaSelf,
			persona,
			csim::MemoryTieKind::Liking,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Opinion,
				.change = liking,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
	}
}

// starts a conversation that never ends between the people at the positions
static
auto impl_scenario_eavesdrop_talk_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	i32v2 const center,
	u32 const count
) -> void
{
	// -- room for them
	entt::registry & registry = createInfo.registry;
	std::optional<csim::ConversationFootprint> const footprint = (
		csim::conversation_space_find(
			csim::ConversationSpaceFindInfo {
				.zone = data.zone,
				.centerDoubled = center + center,
				.participantCount = count,
				.ignore = { 0u },
			}
		)
	);
	SRAT_ASSERT(footprint.has_value());
	csim::Conversation const conversation = csim::conversation_create(
		csim::ConversationCreateInfo {
			.timestamp = {},
			.firstTurnDue = {},
			.footprint = *footprint,
		}
	);

	// -- each on a spot
	std::vector<csim::ZonePosition> const spots = (
		csim::conversation_space_spots(*footprint)
	);
	for (u32 index = 0u; index < count; ++index) {
		entt::entity const character = impl_scenario_eavesdrop_person_create(
			data,
			createInfo,
			spots[index].position
		);
		registry.emplace<csim::CharacterComponentConversation>(
			character,
			csim::CharacterComponentConversation {
				.conversation = conversation,
				.turnBudget = skImplScenarioEavesdropTurns,
				.placeDeadline = {},
				.yieldUntil = {},
			}
		);
		csim::conversation_enter(conversation, character);
		impl_scenario_eavesdrop_stories_add(
			registry,
			character,
			createInfo.worldSeed
		);
	}
}

static
auto impl_scenario_eavesdrop_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{
	// -- four rooms
	data.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "eavesdrop",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = skImplScenarioEavesdropDim,
			.fill = skImplScenarioConcrete,
		}
	);
	struct Talk { i32v2 center; u32 count; };
	struct Room {
		char const * name;
		std::vector<Talk> talks;
		std::vector<i32v2> listeners;
	};
	std::vector<Room> const rooms {
		// -- two people, heard from closer and further away
		{
			"a quiet talk",
			{ { { 5, 8 }, 2u } },
			{ { 7, 8 }, { 8, 8 }, { 11, 8 }, { 18, 8 } },
		},
		// -- two conversations at once
		{
			"two talks",
			{ { { 8, 8 }, 2u }, { { 15, 8 }, 2u } },
			{ { 11, 8 }, { 11, 4 }, { 17, 8 } },
		},
		// -- too many of them
		{
			"a noisy room",
			{
				{ { 8, 6 }, 2u }, { { 14, 6 }, 2u },
				{ { 8, 11 }, 2u }, { { 14, 11 }, 2u },
			},
			{ { 11, 8 }, { 16, 11 } },
		},
		// -- a crowd that carries
		{
			"a crowd",
			{ { { 8, 8 }, 8u } },
			{ { 13, 8 }, { 18, 8 }, { 29, 8 } },
		},
	};
	for (usize index = 0u; index < rooms.size(); ++index) {
		// -- walls
		i32v2 const room = skImplScenarioEavesdropRoom;
		i32v2 const corner {
			static_cast<i32>(index % 2u) * room.x,
			static_cast<i32>(index / 2u) * room.y,
		};
		i32v2 const door { corner.x + room.x / 2, corner.y + room.y };
		impl_scenario_walls_build(
			data.zone,
			{ corner, corner + room },
			{ &door, 1u }
		);
		csim::ZoneRegion const region = csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = rooms[index].name,
				.zone = data.zone,
				.bounds = {
					corner + i32v2 { 1, 1 },
					corner + room - i32v2 { 1, 1 },
				},
			}
		);
		data.regions.emplace_back(region);

		// -- people
		for (Talk const & talk : rooms[index].talks) {
			impl_scenario_eavesdrop_talk_create(
				data,
				createInfo,
				corner + talk.center,
				talk.count
			);
		}
		for (i32v2 const listener : rooms[index].listeners) {
			impl_scenario_eavesdrop_person_create(
				data,
				createInfo,
				corner + listener
			);
		}
	}

	// -- systems
	csim::characters_perception_schedule_add(createInfo.schedule);
	csim::characters_memory_schedule_add(createInfo.schedule);
	csim::characters_conversation_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_speech_schedule_add(
		createInfo.schedule,
		createInfo.worldSeed
	);
	csim::characters_schedule_add(createInfo.schedule);
	csim::characters_facing_schedule_add(createInfo.schedule);
	csim::speech_schedule_add(createInfo.schedule);
}

// -----------------------------------------------------------------------------
// -- town culture
// -----------------------------------------------------------------------------

static constexpr srat::array<char const *, 24> skImplScenarioTeamNames {{
	"Red Foxes", "Iron Owls", "River Kings", "Black Hounds", "Gold Hares",
	"Stone Bears", "Grey Herons", "Wild Boars", "Silver Stags", "Night Crows",
	"Salt Wolves", "Green Vipers", "Old Lions", "Storm Gulls", "Copper Rams",
	"White Swans", "Thorn Cats", "Ash Hawks", "Mill Badgers", "High Eagles",
	"Low Otters", "Frost Lynxes", "Sun Larks", "Moon Moths",
}};

// share of households without a faith
static constexpr f32 skImplScenarioFaithlessChance = 0.25f;

// how believers feel about their own faith, and at worst about others
static constexpr i8 skImplScenarioFaithLiking = 60;
static constexpr i32 skImplScenarioFaithDislike = 40;

// share of households that follow a team, and of their members that do
static constexpr f32 skImplScenarioFanHouseholdChance = 0.55f;
static constexpr f32 skImplScenarioFanChance = 0.8f;
static constexpr i8 skImplScenarioFanLiking = 40;

// how those living with a player feel about the team
static constexpr i8 skImplScenarioPlayerLiking = 80;

// makes the character feel something about the subject from the start
static
auto impl_scenario_feeling_add(
	entt::registry & registry,
	entt::entity const character,
	csim::MemorySubject const subject,
	i32 const strength
) -> void
{
	if (strength == 0) { return; }
	registry.get<csim::CharacterComponentMemory>(character).tiesMut().change(
		csim::skMemoryPersonaSelf,
		subject,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Upbringing,
			.change = static_cast<i8>(strength),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
}

// gives every household a faith or none, and its members a church close by
auto impl_scenario_faiths_assign(
	ImplScenarioData const & data,
	entt::registry & registry,
	u64 const worldSeed
) -> void
{
	for (usize index = 0u; index < data.households.size(); ++index) {
		// -- faith
		csim::Household const household = data.households[index];
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = 0u,
				.entity = index,
				.tag = csim::hash_tag("scenario-faith"),
			}
		);
		bool const faithless = stream.nextChance(skImplScenarioFaithlessChance);
		csim::Faith const faith = (
			faithless
			? csim::Faith::None
			: static_cast<csim::Faith>(stream.nextU32Range(1u, 4u))
		);

		// -- closest church
		csim::ZoneRegion const home = csim::household_home_area(household);
		csim::ZonePosition const homeCorner {
			.zone = csim::zone_region_zone(home),
			.position = csim::zone_region_bounds(home).min,
		};
		csim::ZoneRegion church {};
		u32 closest = UINT32_MAX;
		for (ImplScenarioChurch const & other : data.churches) {
			if (other.faith != faith) { continue; }
			u32 const cost = csim::path_walk_estimate(
				homeCorner,
				{
					.zone = csim::zone_region_zone(other.region),
					.position = csim::zone_region_bounds(other.region).min,
				}
			);
			if (cost >= closest) { continue; }
			closest = cost;
			church = other.region;
		}

		// -- members, and how they feel about all the faiths
		for (entt::entity const member : csim::household_members(household)) {
			registry.emplace<csim::CharacterComponentFaith>(
				member,
				csim::CharacterComponentFaith { .faith = faith, .church = church }
			);
			if (faith == csim::Faith::None) { continue; }
			i32 const intolerance = (
				100 - csim::character_personality_base(registry, member).tolerance
			);
			for (
				csim::Faith const other
				: { csim::Faith::Hearth, csim::Faith::Tide, csim::Faith::Lantern }
			) {
				i32 const dislike = (
					-intolerance * skImplScenarioFaithDislike / 100
				);
				impl_scenario_feeling_add(
					registry,
					member,
					other,
					other == faith ? skImplScenarioFaithLiking : dislike
				);
			}
		}
	}
}

static constexpr srat::array<char const *, 8> skImplScenarioCultNames {{
	"the Ember Circle", "the Drowned Choir", "the Pale Hand",
	"the Hollow Eye", "the Last Door", "the Ninth Bell",
	"the Salt Veil", "the Black Wick",
}};

// makes random believers the leaders of cults, two in each of the most common
//   faiths
auto impl_scenario_cults_create(
	ImplScenarioData const & data,
	entt::registry & registry,
	u64 const worldSeed,
	u32 const faithCount
) -> void
{
	// -- believers, by faith
	struct Following {
		csim::Faith faith;
		std::vector<entt::entity> people;
	};
	std::vector<Following> followings {
		{ csim::Faith::Hearth, {} },
		{ csim::Faith::Tide, {} },
		{ csim::Faith::Lantern, {} },
	};
	for (entt::entity const character : data.characters) {
		auto const * const faith = (
			registry.try_get<csim::CharacterComponentFaith>(character)
		);
		for (Following & following : followings) {
			bool const follows = faith && faith->faith == following.faith;
			if (follows) { following.people.emplace_back(character); }
		}
	}
	std::ranges::stable_sort(
		followings,
		std::greater {},
		[](Following const & following) { return following.people.size(); }
	);

	// -- two leaders each, who share a church
	usize name = 0u;
	for (u32 index = 0u; index < faithCount; ++index) {
		std::vector<entt::entity> const & people = followings[index].people;
		if (people.size() < 2u) { continue; }
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = 0u,
				.entity = index,
				.tag = csim::hash_tag("scenario-cults"),
			}
		);
		usize const count = people.size();
		usize const first = (
			stream.nextU32Range(0u, static_cast<u32>(count))
		);
		csim::ZoneRegion const church = (
			registry.get<csim::CharacterComponentFaith>(people[first]).church
		);
		usize second = stream.nextU32Range(0u, static_cast<u32>(count));
		for (usize tried = 0u; tried < count; ++tried) {
			bool const fits = (
				second != first
				&& registry.get<csim::CharacterComponentFaith>(people[second])
					.church == church
			);
			if (fits) { break; }
			second = (second + 1u) % count;
		}
		for (usize const leader : { first, second }) {
			registry.emplace_or_replace<csim::CharacterComponentStalker>(
				people[leader]
			);
			(void)csim::cult_create(
				csim::CultCreateInfo {
					.registry = registry,
					.name = skImplScenarioCultNames[
						name % skImplScenarioCultNames.size()
					],
					.leader = people[leader],
					.worldSeed = worldSeed,
				}
			);
			name += 1u;
		}
	}
}

// founds teams out of the residents, who train on the field instead of having
//   any other job, and gives them fans
auto impl_scenario_teams_create(
	ImplScenarioData & data,
	entt::registry & registry,
	u64 const worldSeed,
	srat::slice<entt::entity const> const residents,
	csim::MatchField const & field,
	u32 const teamCount
) -> void
{
	// -- somewhere to work
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "athletics",
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	data.sites.emplace_back(site);
	csim::world_site_area_add(
		site,
		{ .region = field.pitch, .role = csim::WorldSiteAreaRole::Desks }
	);
	csim::Workplace const workplace = csim::workplace_create(
		csim::WorkplaceCreateInfo { .name = "athletics", .site = site }
	);
	data.workplaces.emplace_back(workplace);

	// -- teams, with players from all over
	std::vector<csim::Team> teams {};
	u32 const playerCount = teamCount * csim::skTeamPlayers;
	SRAT_ASSERT(residents.size() >= playerCount);
	usize const apart = residents.size() / playerCount;
	for (u32 index = 0u; index < teamCount; ++index) {
		usize const name = csim::teams().size();
		teams.emplace_back(
			csim::team_create(
				skImplScenarioTeamNames[name % skImplScenarioTeamNames.size()]
			)
		);
	}
	for (u32 index = 0u; index < playerCount; ++index) {
		entt::entity const player = residents[index * apart];
		csim::Team const team = teams[index % teamCount];
		csim::team_player_add(team, player);
		registry.emplace<csim::CharacterComponentAthlete>(
			player,
			csim::CharacterComponentAthlete { .team = team }
		);
		csim::workplace_worker_add(workplace, player);
		registry.emplace<csim::CharacterComponentJob>(
			player,
			csim::CharacterComponentJob {
				.workplace = workplace,
				.desks = field.pitch,
				.shift = {
					// each team trains at its own hours
					.weekdays = 0b011111u,
					.start = csim::calendar_hours(6u + index % teamCount),
					.length = csim::calendar_hours(5u),
				},
			}
		);

		// -- followed by everyone they live with
		csim::Household const household = (
			registry.get<csim::CharacterComponentHousehold>(player).household
		);
		for (entt::entity const member : csim::household_members(household)) {
			if (registry.get<csim::CharacterComponentMemory>(member).liking(team)) {
				continue;
			}
			impl_scenario_feeling_add(
				registry,
				member,
				team,
				skImplScenarioPlayerLiking
			);
		}
	}

	// -- and fans
	for (entt::entity const resident : residents) {
		csim::Household const household = (
			registry.get<csim::CharacterComponentHousehold>(resident).household
		);
		csim::SampleStream family = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = 0u,
				.entity = entt::to_integral(
					csim::household_members(household)[0]
				),
				.tag = csim::hash_tag("scenario-fans"),
			}
		);
		csim::SampleStream own = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = 0u,
				.entity = entt::to_integral(resident),
				.tag = csim::hash_tag("scenario-fan"),
			}
		);
		bool const follows = (
			family.nextChance(skImplScenarioFanHouseholdChance)
			&& own.nextChance(skImplScenarioFanChance)
		);
		csim::Team const team = teams[family.nextU32Range(0u, teamCount)];
		auto const & memory = (
			registry.get<csim::CharacterComponentMemory>(resident)
		);
		if (!follows || memory.liking(team) != 0) { continue; }
		impl_scenario_feeling_add(
			registry,
			resident,
			team,
			skImplScenarioFanLiking
		);
	}
}

// size of the police station, walls included
static constexpr i32v2 skImplScenarioPoliceDim { 12, 10 };
// where it stands in the small town
static constexpr i32v2 skImplScenarioTownPolice { 113, 97 };

// builds the police station with its door to the street above or below, a
//   room of desks and a cell walled off in the far corner with no way in
static
auto impl_scenario_police_create(
	ImplScenarioData & data,
	csim::Zone const zone,
	i32v2 const min,
	bool const doorUp,
	std::string const & name
) -> void
{
	i32v2 const max = min + skImplScenarioPoliceDim - i32v2 { 1, 1 };
	i32 const doorY = doorUp ? min.y : max.y;
	srat::array<i32v2, 2> const doors {{
		{ min.x + 3, doorY },
		{ min.x + 4, doorY },
	}};
	impl_scenario_walls_build(zone, { min, max }, { doors.ptr(), 2u });

	// -- the cell, away from the door
	i32bbox2 const cell {
		{ max.x - 4, doorUp ? max.y - 4 : min.y },
		{ max.x, doorUp ? max.y : min.y + 4 },
	};
	impl_scenario_walls_build(zone, cell, {});

	// -- paved out to the street, where anyone let go is put
	i32 const out = doorUp ? -1 : 1;
	for (i32v2 const door : doors) {
		for (i32 step = 1; step <= 2; ++step) {
			csim::zone_tile_set(
				zone,
				door + i32v2 { 0, out * step },
				skImplScenarioConcrete
			);
		}
	}
	i32v2 const stepsA = doors[0] + i32v2 { 0, out };
	i32v2 const stepsB = doors[1] + i32v2 { 0, out * 2 };
	std::string const stepsName = name + " steps";
	csim::ZoneRegion const release = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = stepsName.c_str(),
			.zone = zone,
			.bounds = {
				{ std::min(stepsA.x, stepsB.x), std::min(stepsA.y, stepsB.y) },
				{ std::max(stepsA.x, stepsB.x), std::max(stepsA.y, stepsB.y) },
			},
		}
	);
	data.regions.emplace_back(release);

	// -- the site, its desks and its cell
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name.c_str(),
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	data.sites.emplace_back(site);
	csim::ZoneRegion const desks = impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = zone,
			.name = name + " desks",
			.bounds = { min + i32v2 { 1, 1 }, { max.x - 5, max.y - 1 } },
			.site = site,
			.role = csim::WorldSiteAreaRole::Desks,
		}
	);
	// not an area of the site, as nobody can walk in
	std::string const cellName = name + " cell";
	csim::ZoneRegion const room = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = cellName.c_str(),
			.zone = zone,
			.bounds = { cell.min + i32v2 { 1, 1 }, cell.max - i32v2 { 1, 1 } },
		}
	);
	data.regions.emplace_back(room);
	data.police = ImplScenarioPolice {
		.site = site,
		.desks = desks,
		.cell = room,
		.release = release,
	};
}

// size of city hall, walls included, and where it stands in the small town
static constexpr i32v2 skImplScenarioCityHallDim { 12, 10 };
static constexpr i32v2 skImplScenarioTownCityHall { 113, 108 };

// builds city hall with its door to the street above or below, one room of
//   desks where the town's records are kept
static
auto impl_scenario_city_hall_create(
	ImplScenarioData & data,
	csim::Zone const zone,
	i32v2 const min,
	bool const doorUp,
	std::string const & name
) -> void
{
	i32v2 const max = min + skImplScenarioCityHallDim - i32v2 { 1, 1 };
	i32 const doorY = doorUp ? min.y : max.y;
	i32 const doorX = (min.x + max.x) / 2;
	srat::array<i32v2, 2> const doors {{
		{ doorX, doorY },
		{ doorX + 1, doorY },
	}};
	impl_scenario_walls_build(zone, { min, max }, { doors.ptr(), 2u });

	// -- paved out to the street
	i32 const out = doorUp ? -1 : 1;
	for (i32v2 const door : doors) {
		for (i32 step = 1; step <= 2; ++step) {
			csim::zone_tile_set(
				zone,
				door + i32v2 { 0, out * step },
				skImplScenarioConcrete
			);
		}
	}

	// -- the site, and its desks
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name.c_str(),
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	data.sites.emplace_back(site);
	csim::ZoneRegion const desks = impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = zone,
			.name = name + " desks",
			.bounds = { min + i32v2 { 1, 1 }, max - i32v2 { 1, 1 } },
			.site = site,
			.role = csim::WorldSiteAreaRole::Desks,
		}
	);
	data.cityHall = ImplScenarioCityHall { .site = site, .desks = desks };
}

static
auto impl_scenario_town_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{

	data.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "town",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = skImplScenarioTownDim,
			.fill = skImplScenarioConcrete,
		}
	);
	impl_scenario_town_center_create(data);
	impl_scenario_town_leisure_create(data);
	impl_scenario_town_stroll_spots_create(data);
	impl_scenario_town_offices_create(data);

	// -- the police station, past the churches
	impl_scenario_police_create(
		data,
		data.zone,
		skImplScenarioTownPolice,
		true,
		"police station"
	);
	impl_scenario_city_hall_create(
		data,
		data.zone,
		skImplScenarioTownCityHall,
		false,
		"city hall"
	);

	// -- rows of houses along the streets
	entt::registry & registry = createInfo.registry;
	u32 const rowCount = skImplScenarioTownRowsPerSide * 2u;
	for (u32 row = 0u; row < rowCount; ++row) {
		bool const below = row >= skImplScenarioTownRowsPerSide;
		i32 const sideRow = (
			static_cast<i32>(
				below ? row - skImplScenarioTownRowsPerSide : row
			)
		);
		i32 const sideTop = (
			below
			? skImplScenarioTownBandTop + skImplScenarioTownBandHeight
			: 1
		);
		for (u32 column = 0u; column < skImplScenarioTownColumns; ++column) {
			// -- house
			i32v2 const min {
				1 + static_cast<i32>(column) * skImplScenarioTownHousePitch.x,
				sideTop + sideRow * skImplScenarioTownHousePitch.y,
			};
			csim::ZoneRegion const home = (
				impl_scenario_town_house_create(data, min)
			);

			// -- between one and four residents
			u32 const number = row * skImplScenarioTownColumns + column + 1u;
			csim::SampleStream stream = csim::SampleStream::create(
				csim::SampleStreamCreateInfo {
					.worldSeed = createInfo.worldSeed,
					.time = 0u,
					.entity = number,
					.tag = csim::hash_tag("scenario-town-residents"),
				}
			);
			u32 const residentCount = (
				stream.nextU32Range(1u, skImplScenarioTownMembersMax + 1u)
			);

			// -- or nobody, though never in the first so that someone lives
			//   in town
			if (number > 1u && impl_scenario_home_vacant(createInfo, number)) {
				continue;
			}
			impl_scenario_town_household_create(
				data,
				createInfo,
				home,
				number,
				residentCount
			);
		}
	}

	// -- faiths and teams
	std::vector<csim::Workplace> const offices = data.workplaces;
	impl_scenario_faiths_assign(data, registry, createInfo.worldSeed);
	impl_scenario_cults_create(data, registry, createInfo.worldSeed, 1u);
	if (
		data.characters.size() >= skImplScenarioTownTeams * csim::skTeamPlayers
	) {
		impl_scenario_teams_create(
			data,
			registry,
			createInfo.worldSeed,
			{ data.characters.data(), data.characters.size() },
			csim::match_fields()[0],
			skImplScenarioTownTeams
		);
	}

	// -- everyone else works in the offices
	for (usize index = 0u; index < data.characters.size(); ++index) {
		impl_scenario_town_job_assign(
			registry,
			createInfo.worldSeed,
			data.characters[index],
			static_cast<u32>(index),
			{ offices.data(), offices.size() }
		);
	}

	impl_scenario_town_systems_add(data, createInfo);
}

// -----------------------------------------------------------------------------
// -- medium town
// -----------------------------------------------------------------------------
// blocks of houses with yards above and below a downtown, between streets
//   with sidewalks, all at about their real size

static constexpr u32 skImplScenarioMediumPeople = 500u;
static constexpr u32 skImplScenarioMediumOfficeFloors = 2u;
static constexpr u32v2 skImplScenarioMediumDim { 296u, 240u };

// streets, with a sidewalk on both sides of the road
static constexpr i32 skImplScenarioMediumStreet = 8;
static constexpr i32 skImplScenarioMediumSidewalk = 2;

// tops of the streets running across
static constexpr srat::array<i32, 7> skImplScenarioMediumStreetTops {{
	0, 36, 72, 116, 160, 196, 232,
}};

// streets running down, by every other one only downtown
static constexpr i32 skImplScenarioMediumCellPitch = 48;
static constexpr i32 skImplScenarioMediumColumns = 6;
static constexpr i32 skImplScenarioMediumDowntownTop = 72;
static constexpr i32 skImplScenarioMediumDowntownBottom = 167;

// the space between downtown streets
static constexpr i32v2 skImplScenarioMediumCell { 40, 36 };

// house lots, two rows of six back to back in each block
// the blocks closest to downtown fill up first
static constexpr i32 skImplScenarioMediumLot = 14;
static constexpr u32 skImplScenarioMediumHouseResidentsMax = 8u;
static constexpr i32 skImplScenarioMediumLotColumns = 6;
static constexpr srat::array<i32, 4> skImplScenarioMediumBlockTops {{
	44, 168, 8, 204,
}};

// a medium town, or a district of a larger one
struct ImplScenarioDistrict {
	// top left tile
	i32v2 origin;
	// goes before the names of places, such as "west "
	std::string prefix;
	u32 houseResidents;
	// apartments are only built when there are any
	u32 apartmentResidents;
	u32 officeFloors;
	// seats at venues, compared to the small town
	u32 venueSize;
	// whether a parcel depot stands on one of its lots
	bool parcelDepot;
	// whether the police station stands on one of its lots
	bool police { false };
};

// how far apart districts are, so that they share the streets between them
static constexpr i32v2 skImplScenarioMediumDistrictPitch { 288, 232 };

// the blocks closest to downtown, in the middle, that apartments stand on
static constexpr i32 skImplScenarioMediumApartmentBlock = 1;
static constexpr srat::array<i32, 2> skImplScenarioMediumApartmentTops {{
	44, 168,
}};

static constexpr u32 skImplScenarioMediumVenueSize = 2u;

static
auto impl_scenario_tiles_fill(
	csim::Zone const zone,
	i32bbox2 const bounds,
	csim::Tile const & tile
) -> void
{
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			csim::zone_tile_set(zone, { x, y }, tile);
		}
	}
}

// adds the crosswalk unless there is one just there
auto impl_scenario_crosswalk_add(
	ImplScenarioData & data,
	i32bbox2 const bounds
) -> void
{
	for (csim::Crosswalk const other : data.crosswalks) {
		i32bbox2 const & box = csim::crosswalk_info(other).bounds;
		if (box.min == bounds.min && box.max == bounds.max) { return; }
	}
	data.crosswalks.emplace_back(
		csim::crosswalk_create(
			csim::CrosswalkCreateInfo { .zone = data.zone, .bounds = bounds }
		)
	);
}

// turns the road within the box into a crosswalk
auto impl_scenario_crosswalk_create(
	ImplScenarioData & data,
	i32bbox2 const bounds
) -> void
{
	bool any = false;
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			csim::Tile const tile = csim::zone_tile(data.zone, { x, y });
			if (!csim::tile_road(tile)) { continue; }
			csim::zone_tile_set(data.zone, { x, y }, skImplScenarioCrosswalk);
			any = true;
		}
	}
	if (any) { impl_scenario_crosswalk_add(data, bounds); }
}

// lays crosswalks on all sides of every crossing, and halfway along the
//   streets between houses
static
auto impl_scenario_medium_crosswalks_create(
	ImplScenarioData & data,
	i32v2 const origin
) -> void
{
	for (i32 const top : skImplScenarioMediumStreetTops) {
		for (i32 column = 0; column <= skImplScenarioMediumColumns; ++column) {
			i32 const left = column * skImplScenarioMediumCellPitch;
			bool const crossing = (
				column % 2 == 0
				|| (
					top >= skImplScenarioMediumDowntownTop
					&& top <= skImplScenarioMediumDowntownBottom
				)
			);
			i32bbox2 const above { { left + 2, top }, { left + 5, top + 1 } };
			i32bbox2 const below { { left + 2, top + 6 }, { left + 5, top + 7 } };
			i32bbox2 const before { { left, top + 2 }, { left + 1, top + 5 } };
			i32bbox2 const after { { left + 6, top + 2 }, { left + 7, top + 5 } };
			i32bbox2 const half { { left + 3, top + 2 }, { left + 4, top + 5 } };
			std::vector<i32bbox2> const boxes = (
				crossing
				? std::vector { above, below, before, after }
				: std::vector { half }
			);
			for (i32bbox2 const & box : boxes) {
				impl_scenario_crosswalk_create(
					data,
					impl_scenario_box_offset(box, origin)
				);
			}

			// -- vehicles take turns in the middle of the crossing
			if (!crossing) { continue; }
			i32bbox2 const middle { { left + 2, top + 2 }, { left + 5, top + 5 } };
			impl_scenario_crosswalk_add(
				data,
				impl_scenario_box_offset(middle, origin)
			);
		}
	}
}

// lays every street, sidewalks first so that roads meet at crossings
static
auto impl_scenario_medium_streets_create(
	ImplScenarioData & data,
	i32v2 const origin
) -> void
{
	i32 const right = static_cast<i32>(skImplScenarioMediumDim.x) - 1;
	i32 const bottom = static_cast<i32>(skImplScenarioMediumDim.y) - 1;
	auto const lay = [&](i32 const inset, csim::Tile const & tile) {
		i32 const last = skImplScenarioMediumStreet - 1 - inset;

		// -- across
		for (i32 const top : skImplScenarioMediumStreetTops) {
			impl_scenario_tiles_fill(
				data.zone,
				impl_scenario_box_offset(
					{ { 0, top + inset }, { right, top + last } },
					origin
				),
				tile
			);
		}

		// -- down
		for (i32 column = 0; column <= skImplScenarioMediumColumns; ++column) {
			bool const through = column % 2 == 0;
			i32 const left = column * skImplScenarioMediumCellPitch;
			i32 const from = through ? 0 : skImplScenarioMediumDowntownTop + inset;
			i32 const to = (
				through ? bottom : skImplScenarioMediumDowntownBottom - inset
			);
			impl_scenario_tiles_fill(
				data.zone,
				impl_scenario_box_offset(
					{ { left + inset, from }, { left + last, to } },
					origin
				),
				tile
			);
		}
	};
	lay(0, skImplScenarioConcrete);
	lay(skImplScenarioMediumSidewalk, skImplScenarioAsphalt);
	impl_scenario_medium_crosswalks_create(data, origin);

	// -- corners to stroll past
	for (i32 const top : skImplScenarioMediumStreetTops) {
		for (i32 column = 0; column <= skImplScenarioMediumColumns; column += 2) {
			i32 const left = column * skImplScenarioMediumCellPitch;
			csim::ZoneRegion const spot = csim::zone_region_create(
				csim::ZoneRegionCreateInfo {
					.name = "corner",
					.zone = data.zone,
					.bounds = impl_scenario_box_offset(
						{ { left, top }, { left + 1, top + 1 } },
						origin
					),
				}
			);
			data.regions.emplace_back(spot);
			data.strollSpots.emplace_back(spot);
		}
	}
}

// builds a house on the lot facing the street, with bedrooms upstairs when
//   there are more than two residents
// returns the area downstairs
static
auto impl_scenario_medium_house_create(
	ImplScenarioData & data,
	i32v2 const lot,
	bool const facesUp,
	u32 const residentCount
) -> csim::ZoneRegion
{
	// -- placed in the middle of the lot, near the street
	bool const upstairs = residentCount > 2u;
	i32v2 const tall = residentCount > 4u ? i32v2 { 12, 12 } : i32v2 { 12, 10 };
	i32v2 const dim = upstairs ? tall : i32v2 { 10, 8 };
	i32 const gap = 2;
	i32v2 const min {
		lot.x + (skImplScenarioMediumLot - dim.x) / 2,
		facesUp ? lot.y + gap : lot.y + skImplScenarioMediumLot - gap - dim.y,
	};
	i32v2 const max = min + dim - i32v2 { 1, 1 };
	i32v2 const door { min.x + dim.x / 2, facesUp ? min.y : max.y };
	impl_scenario_walls_build(data.zone, { min, max }, { &door, 1u });
	impl_scenario_windows_build(data.zone, door, 3);

	// -- path from the door to the street
	i32 const out = facesUp ? -1 : 1;
	for (i32 step = 1; step <= gap; ++step) {
		csim::zone_tile_set(
			data.zone,
			door + i32v2 { 0, out * step },
			skImplScenarioConcrete
		);
	}

	// -- downstairs, leaving room for the stairs along the left wall
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "house",
			.kind = csim::WorldSiteKind::Home,
		}
	);
	data.sites.emplace_back(site);
	i32 const left = upstairs ? 2 : 1;
	csim::ZoneRegion const downstairs = (
		impl_scenario_area_create(
			data,
			ImplScenarioAreaCreateInfo {
				.zone = data.zone,
				.name = "house",
				.bounds = { min + i32v2 { left, 1 }, max - i32v2 { 1, 1 } },
				.site = site,
				.role = csim::WorldSiteAreaRole::General,
			}
		)
	);

	// -- a bedroom behind a wall, open at the bottom
	if (!upstairs) {
		impl_scenario_tiles_fill(
			data.zone,
			{ min + i32v2 { 6, 1 }, min + i32v2 { 6, 4 } },
			skImplScenarioWall
		);
		impl_scenario_area_create(
			data,
			ImplScenarioAreaCreateInfo {
				.zone = data.zone,
				.name = "bedroom",
				.bounds = { min + i32v2 { 7, 1 }, max - i32v2 { 1, 1 } },
				.site = site,
				.role = csim::WorldSiteAreaRole::Bedroom,
			}
		);
		return downstairs;
	}

	// -- or two upstairs, joined in the middle
	csim::Zone const floor = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "house upstairs",
			.worldOrigin = min,
			.level = 1,
			.dim = { static_cast<u32>(dim.x), static_cast<u32>(dim.y) },
			.fill = skImplScenarioWood,
		}
	);
	data.floors.emplace_back(floor);
	impl_scenario_walls_build(floor, { { 0, 0 }, dim - i32v2 { 1, 1 } }, {});
	impl_scenario_tiles_fill(floor, { { 6, 1 }, { 6, 3 } }, skImplScenarioWall);
	impl_scenario_tiles_fill(
		floor,
		{ { 6, 6 }, { 6, dim.y - 2 } },
		skImplScenarioWall
	);
	for (i32 const y : { 4, 5 }) {
		csim::zone_connect(
			csim::ZoneConnectInfo {
				.kind = csim::ZoneLinkKind::Stairs,
				.zoneA = data.zone,
				.positionA = min + i32v2 { 1, y },
				.zoneB = floor,
				.positionB = { 1, y },
			}
		);
	}
	impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = floor,
			.name = "bedrooms",
			.bounds = { { 2, 1 }, dim - i32v2 { 2, 2 } },
			.site = site,
			.role = csim::WorldSiteAreaRole::Bedroom,
		}
	);
	return downstairs;
}

// builds a depot on the lot, open onto the street with double doors, where
//   couriers load up before going out to their vans
static
auto impl_scenario_medium_depot_create(
	ImplScenarioData & data,
	i32v2 const lot,
	bool const facesUp,
	std::string const & name
) -> csim::WorldSite
{
	// -- placed in the middle of the lot, near the street
	i32v2 const dim { 12, 10 };
	i32 const gap = 2;
	i32v2 const min {
		lot.x + (skImplScenarioMediumLot - dim.x) / 2,
		facesUp ? lot.y + gap : lot.y + skImplScenarioMediumLot - gap - dim.y,
	};
	i32v2 const max = min + dim - i32v2 { 1, 1 };
	i32 const doorY = facesUp ? min.y : max.y;
	srat::array<i32v2, 2> const doors {{
		{ min.x + dim.x / 2 - 1, doorY },
		{ min.x + dim.x / 2, doorY },
	}};
	impl_scenario_walls_build(data.zone, { min, max }, { doors.ptr(), 2u });

	// -- paved out to the street
	i32 const out = facesUp ? -1 : 1;
	for (i32v2 const door : doors) {
		for (i32 step = 1; step <= gap; ++step) {
			csim::zone_tile_set(
				data.zone,
				door + i32v2 { 0, out * step },
				skImplScenarioConcrete
			);
		}
	}

	// -- one room to load up in
	csim::WorldSite const site = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = name.c_str(),
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	data.sites.emplace_back(site);
	impl_scenario_area_create(
		data,
		ImplScenarioAreaCreateInfo {
			.zone = data.zone,
			.name = name,
			.bounds = { min + i32v2 { 1, 1 }, max - i32v2 { 1, 1 } },
			.site = site,
			.role = csim::WorldSiteAreaRole::Desks,
		}
	);
	return site;
}

// where churches stand instead of houses, each on two lots side by side
struct ImplScenarioMediumChurch {
	csim::Faith faith;
	char const * name;
	i32 top;
	i32 block;
	i32 row;
	// the first of the two lots
	i32 at;
};

static constexpr srat::array<ImplScenarioMediumChurch, 3>
skImplScenarioMediumChurches {{
	{ csim::Faith::Hearth, "hearth church", 44, 0, 0, 0 },
	{ csim::Faith::Tide, "tide church", 44, 2, 0, 4 },
	{ csim::Faith::Lantern, "lantern church", 168, 0, 1, 2 },
}};

// returns true if a church stands on the lot
static
auto impl_scenario_medium_church_lot(
	i32 const top,
	i32 const block,
	i32 const row,
	i32 const at
) -> bool
{
	for (ImplScenarioMediumChurch const & church : skImplScenarioMediumChurches) {
		bool const stands = (
			church.top == top && church.block == block && church.row == row
			&& (at == church.at || at == church.at + 1)
		);
		if (stands) { return true; }
	}
	return false;
}

// returns the corner of the lot, from that of the district
static
auto impl_scenario_medium_lot_corner(
	i32 const top,
	i32 const block,
	i32 const row,
	i32 const at
) -> i32v2
{
	// the lots fall a little short of the block, centred in it
	return {
		block * skImplScenarioMediumCellPitch * 2
			+ skImplScenarioMediumStreet
			+ 2
			+ at * skImplScenarioMediumLot,
		top + row * skImplScenarioMediumLot,
	};
}

// builds the district's churches, facing the street
static
auto impl_scenario_medium_churches_create(
	ImplScenarioData & data,
	ImplScenarioDistrict const & district
) -> void
{
	for (ImplScenarioMediumChurch const & church : skImplScenarioMediumChurches) {
		i32v2 const corner = (
			district.origin
			+ impl_scenario_medium_lot_corner(
				church.top,
				church.block,
				church.row,
				church.at
			)
		);
		i32 const lot = skImplScenarioMediumLot;
		i32v2 const min = corner + i32v2 { 1, 1 };
		i32v2 const max = corner + i32v2 { lot * 2 - 2, lot - 2 };
		i32 const doorX = (min.x + max.x) / 2;
		i32 const doorY = church.row == 0 ? min.y : max.y;
		std::string const name = district.prefix + church.name;
		impl_scenario_church_create(
			data,
			ImplScenarioChurchCreateInfo {
				.faith = church.faith,
				.name = name.c_str(),
				.bounds = { min, max },
				.doors = {{ { doorX, doorY }, { doorX + 1, doorY } }},
			}
		);
	}
}

// builds houses on the lots until everyone has a home
static
auto impl_scenario_medium_houses_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	ImplScenarioDistrict const & district
) -> void
{
	i32v2 const origin = district.origin;

	// -- every lot, and whether it faces the street above it
	struct Lot { i32v2 position; bool facesUp; };
	std::vector<Lot> lots {};
	i32 const blockColumns = skImplScenarioMediumColumns / 2;
	for (i32 const top : skImplScenarioMediumBlockTops) {
		for (i32 block = 0; block < blockColumns; ++block) {
			bool const apartment = (
				district.apartmentResidents > 0u
				&& block == skImplScenarioMediumApartmentBlock
				&& std::ranges::contains(skImplScenarioMediumApartmentTops, top)
			);
			if (apartment) { continue; }
			// the lots fall a little short of the block, centred in it
			i32 const left = (
				block * skImplScenarioMediumCellPitch * 2
				+ skImplScenarioMediumStreet + 2
			);
			for (i32 row = 0; row < 2; ++row) {
				for (i32 at = 0; at < skImplScenarioMediumLotColumns; ++at) {
					if (impl_scenario_medium_church_lot(top, block, row, at)) {
						continue;
					}
					lots.emplace_back(
						Lot {
							.position = origin + i32v2 {
								left + at * skImplScenarioMediumLot,
								top + row * skImplScenarioMediumLot,
							},
							.facesUp = row == 0,
						}
					);
				}
			}
		}
	}

	// -- the last lot kept for a depot, when the others hold everyone
	bool const depot = (
		district.parcelDepot
		&& (lots.size() - 1u) * skImplScenarioMediumHouseResidentsMax
			>= district.houseResidents
	);
	if (depot) {
		Lot const lot = lots.back();
		lots.pop_back();
		data.parcelDepots.emplace_back(
			impl_scenario_medium_depot_create(
				data,
				lot.position,
				lot.facesUp,
				district.prefix + "parcel depot"
			)
		);
	}

	// -- and another for the police station
	bool const station = (
		district.police
		&& !data.police
		&& (lots.size() - 1u) * skImplScenarioMediumHouseResidentsMax
			>= district.houseResidents
	);
	if (station) {
		Lot const lot = lots.back();
		lots.pop_back();
		i32 const gap = 2;
		i32v2 const dim = skImplScenarioPoliceDim;
		i32v2 const min {
			lot.position.x + (skImplScenarioMediumLot - dim.x) / 2,
			(
				lot.facesUp
				? lot.position.y + gap
				: lot.position.y + skImplScenarioMediumLot - gap - dim.y
			),
		};
		impl_scenario_police_create(
			data,
			data.zone,
			min,
			lot.facesUp,
			district.prefix + "police station"
		);
	}

	// -- and another for city hall
	bool const hall = (
		district.police
		&& !data.cityHall
		&& (lots.size() - 1u) * skImplScenarioMediumHouseResidentsMax
			>= district.houseResidents
	);
	if (hall) {
		Lot const lot = lots.back();
		lots.pop_back();
		i32 const gap = 2;
		i32v2 const dim = skImplScenarioCityHallDim;
		i32v2 const min {
			lot.position.x + (skImplScenarioMediumLot - dim.x) / 2,
			(
				lot.facesUp
				? lot.position.y + gap
				: lot.position.y + skImplScenarioMediumLot - gap - dim.y
			),
		};
		impl_scenario_city_hall_create(
			data,
			data.zone,
			min,
			lot.facesUp,
			district.prefix + "city hall"
		);
	}

	// -- one to eight in each, until everyone is housed
	u32 left = impl_scenario_population_scale(
		createInfo,
		district.houseResidents
	);
	u32 number = static_cast<u32>(data.households.size());
	for (usize index = 0u; index < lots.size() && left > 0u; ++index) {
		number += 1u;
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = createInfo.worldSeed,
				.time = 0u,
				.entity = number,
				.tag = csim::hash_tag("scenario-medium-residents"),
			}
		);
		u32 const wanted = (
			stream.nextU32Range(1u, skImplScenarioMediumHouseResidentsMax + 1u)
		);

		// -- enough that the lots after can hold the rest
		u32 const after = (
			static_cast<u32>(lots.size() - index - 1u)
			* skImplScenarioMediumHouseResidentsMax
		);

		// -- or nobody, while the lots after can still hold everyone
		if (after >= left && impl_scenario_home_vacant(createInfo, number)) {
			(void)impl_scenario_medium_house_create(
				data,
				lots[index].position,
				lots[index].facesUp,
				wanted
			);
			continue;
		}
		u32 const least = left > after ? left - after : 1u;
		u32 const count = std::min(std::max(wanted, least), left);
		SRAT_ASSERT(count <= skImplScenarioMediumHouseResidentsMax);
		csim::ZoneRegion const home = (
			impl_scenario_medium_house_create(
				data,
				lots[index].position,
				lots[index].facesUp,
				count
			)
		);
		impl_scenario_town_household_create(
			data,
			createInfo,
			home,
			number,
			count
		);
		left -= count;
	}
	SRAT_ASSERT(left == 0u);
}

// builds a large room with double doors on chosen sides, and furniture
//   spread over its floor
struct ImplScenarioHallCreateInfo {
	char const * name;
	i32bbox2 bounds;
	bool doorsAbove;
	bool doorsBelow;
	csim::WorldSiteKind kind;
	// size of each piece of furniture, and the distance between them
	i32v2 furniture;
	i32v2 furniturePitch;
};

static
auto impl_scenario_hall_create(
	ImplScenarioData & data,
	ImplScenarioHallCreateInfo const & hallInfo
) -> csim::ZoneRegion
{
	// -- room
	i32bbox2 const bounds = hallInfo.bounds;
	i32 const doorX = (bounds.min.x + bounds.max.x) / 2;
	std::vector<i32v2> doors {};
	for (i32 const x : { doorX, doorX + 1 }) {
		i32v2 const above { x, bounds.min.y };
		i32v2 const below { x, bounds.max.y };
		if (hallInfo.doorsAbove) { doors.emplace_back(above); }
		if (hallInfo.doorsBelow) { doors.emplace_back(below); }
	}
	csim::ZoneRegion const region = (
		impl_scenario_room_create(
			data,
			ImplScenarioRoomCreateInfo {
				.name = hallInfo.name,
				.bounds = bounds,
				.doors = { doors.data(), doors.size() },
				.kind = hallInfo.kind,
			}
		)
	);

	// -- furniture, with room to walk along the walls and from the doors
	i32 const margin = 3;
	i32v2 const last = bounds.max - i32v2 { margin, margin };
	for (
		i32 y = bounds.min.y + margin;
		y + hallInfo.furniture.y - 1 <= last.y;
		y += hallInfo.furniturePitch.y
	) {
		for (
			i32 x = bounds.min.x + margin;
			x + hallInfo.furniture.x - 1 <= last.x;
			x += hallInfo.furniturePitch.x
		) {
			bool const inWay = (
				x <= doorX + 1 && x + hallInfo.furniture.x - 1 >= doorX
			);
			if (inWay) { continue; }
			impl_scenario_tiles_fill(
				data.zone,
				{ { x, y }, i32v2 { x, y } + hallInfo.furniture - i32v2 { 1, 1 } },
				skImplScenarioFurniture
			);
		}
	}
	return region;
}

// builds a large room people spend their free time in, with tables
static
auto impl_scenario_medium_venue_create(
	ImplScenarioData & data,
	char const * const name,
	csim::VenueKind const kind,
	i32bbox2 const bounds,
	bool const doorsAbove,
	u32 const size
) -> void
{
	csim::ZoneRegion const region = (
		impl_scenario_hall_create(
			data,
			ImplScenarioHallCreateInfo {
				.name = name,
				.bounds = bounds,
				.doorsAbove = doorsAbove,
				.doorsBelow = !doorsAbove,
				.kind = csim::WorldSiteKind::Meeting,
				.furniture = { 1, 1 },
				.furniturePitch = { 6, 5 },
			}
		)
	);
	impl_scenario_venue_create(data, kind, region, size);
}

// builds a large store with rows of shelves
static
auto impl_scenario_medium_store_create(
	ImplScenarioData & data,
	char const * const name,
	i32v2 const corner
) -> void
{
	(void)impl_scenario_hall_create(
		data,
		ImplScenarioHallCreateInfo {
			.name = name,
			.bounds = { corner, corner + i32v2 { 39, 27 } },
			.doorsAbove = true,
			.doorsBelow = true,
			.kind = csim::WorldSiteKind::Store,
			.furniture = { 7, 1 },
			.furniturePitch = { 9, 4 },
		}
	);
}

// builds offices, stores and places to go out to, one or a few in each space
//   between the downtown streets
static
auto impl_scenario_medium_downtown_create(
	ImplScenarioData & data,
	ImplScenarioDistrict const & district
) -> void
{
	auto const named = [&](char const * const name) {
		return district.prefix + name;
	};

	// -- corners of the spaces, all paved
	srat::array<i32, 2> const tops {{ 80, 124 }};
	auto const cellCorner = [&](i32 const column, usize const row) {
		return district.origin + i32v2 {
			column * skImplScenarioMediumCellPitch + skImplScenarioMediumStreet,
			tops[row],
		};
	};
	for (usize row = 0u; row < tops.size(); ++row) {
		for (i32 column = 0; column < skImplScenarioMediumColumns; ++column) {
			i32v2 const corner = cellCorner(column, row);
			impl_scenario_tiles_fill(
				data.zone,
				{ corner, corner + skImplScenarioMediumCell - i32v2 { 1, 1 } },
				skImplScenarioConcrete
			);
		}
	}
	auto const boxAt = [](i32v2 const corner, i32bbox2 const box) {
		return impl_scenario_box_offset(box, corner);
	};

	// -- offices, set back from the street
	struct Office { char const * name; i32 column; usize row; };
	srat::array<Office, 5> const offices {{
		{ "office 1", 0, 0u },
		{ "office 2", 3, 0u },
		{ "office 3", 1, 1u },
		{ "office 4", 4, 1u },
		{ "office 5", 5, 1u },
	}};
	i32v2 const setback { 0, 4 };
	for (Office const & office : offices) {
		impl_scenario_town_workplace_create(
			data,
			impl_scenario_office_large(district.officeFloors),
			named(office.name).c_str(),
			cellCorner(office.column, office.row) + setback
		);
	}

	// -- stores
	impl_scenario_medium_store_create(
		data,
		named("general store").c_str(),
		cellCorner(2, 0u) + setback
	);
	impl_scenario_medium_store_create(
		data,
		named("market").c_str(),
		cellCorner(3, 1u) + setback
	);

	// -- games hall with two taverns behind it
	i32v2 const games = cellCorner(1, 0u);
	impl_scenario_medium_venue_create(
		data,
		named("games hall").c_str(),
		csim::VenueKind::GamesHall,
		boxAt(games, { { 0, 0 }, { 39, 15 } }),
		true,
		district.venueSize
	);
	impl_scenario_medium_venue_create(
		data,
		named("fox tavern").c_str(),
		csim::VenueKind::Tavern,
		boxAt(games, { { 0, 18 }, { 18, 35 } }),
		false,
		district.venueSize
	);
	impl_scenario_medium_venue_create(
		data,
		named("crown tavern").c_str(),
		csim::VenueKind::Tavern,
		boxAt(games, { { 21, 18 }, { 39, 35 } }),
		false,
		district.venueSize
	);

	// -- restaurant with a tavern behind it
	i32v2 const dining = cellCorner(4, 0u);
	impl_scenario_medium_venue_create(
		data,
		named("restaurant").c_str(),
		csim::VenueKind::Restaurant,
		boxAt(dining, { { 0, 0 }, { 39, 15 } }),
		true,
		district.venueSize
	);
	impl_scenario_medium_venue_create(
		data,
		named("mill tavern").c_str(),
		csim::VenueKind::Tavern,
		boxAt(dining, { { 8, 18 }, { 31, 35 } }),
		false,
		district.venueSize
	);

	// -- cafes on both sides of it, one on the square and one at the park
	struct Cafe { char const * name; i32v2 cell; i32bbox2 box; bool above; };
	i32bbox2 const corner { { 0, 0 }, { 13, 11 } };
	srat::array<Cafe, 4> const cafes {{
		{ "bell cafe", dining, { { 0, 18 }, { 6, 35 } }, false },
		{ "mill cafe", dining, { { 33, 18 }, { 39, 35 } }, false },
		{ "square cafe", cellCorner(2, 1u), corner, true },
		{ "park cafe", cellCorner(0, 1u), corner, true },
	}};
	for (Cafe const & cafe : cafes) {
		impl_scenario_medium_venue_create(
			data,
			named(cafe.name).c_str(),
			csim::VenueKind::Cafe,
			boxAt(cafe.cell, cafe.box),
			cafe.above,
			district.venueSize
		);
	}

	// -- newsstands, against the offices and stores
	struct Newsstand { char const * name; i32 column; usize row; };
	srat::array<Newsstand, 7> const newsstands {{
		{ "west newsstand", 0, 0u },
		{ "store newsstand", 2, 0u },
		{ "north newsstand", 3, 0u },
		{ "south newsstand", 1, 1u },
		{ "market newsstand", 3, 1u },
		{ "mill newsstand", 4, 1u },
		{ "east newsstand", 5, 1u },
	}};
	for (Newsstand const & newsstand : newsstands) {
		impl_scenario_newsstand_create(
			data,
			named(newsstand.name).c_str(),
			cellCorner(newsstand.column, newsstand.row) + i32v2 { 8, 3 }
		);
	}

	// -- open air
	i32bbox2 const below {
		{ 0, corner.max.y + 2 },
		skImplScenarioMediumCell - i32v2 { 1, 1 },
	};
	i32bbox2 const whole {
		{ 0, 0 },
		skImplScenarioMediumCell - i32v2 { 1, 1 },
	};
	impl_scenario_lawn_create(
		data,
		named("sports field").c_str(),
		csim::VenueKind::SportsField,
		boxAt(cellCorner(5, 0u), whole),
		district.venueSize
	);
	impl_scenario_match_field_create(data, boxAt(cellCorner(5, 0u), whole));
	impl_scenario_lawn_create(
		data,
		named("park").c_str(),
		csim::VenueKind::Park,
		boxAt(cellCorner(0, 1u), below),
		district.venueSize
	);
	csim::ZoneRegion const square = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = named("square").c_str(),
			.zone = data.zone,
			.bounds = boxAt(cellCorner(2, 1u), below),
		}
	);
	data.regions.emplace_back(square);
	impl_scenario_site_create(
		data,
		named("square").c_str(),
		csim::WorldSiteKind::Meeting,
		square
	);
	impl_scenario_venue_create(
		data,
		csim::VenueKind::Square,
		square,
		district.venueSize
	);
}

// apartment layout, in tiles from the building's corner: rooms along both sides
//   of a corridor, with the stairs along the wall at its left end
static constexpr i32v2 skImplScenarioApartmentDim { 40, 18 };
static constexpr u32 skImplScenarioApartmentFloors = 6u;
static constexpr i32 skImplScenarioApartmentRoomsLeft = 4;
static constexpr i32 skImplScenarioApartmentRoomPitch = 5;
static constexpr i32 skImplScenarioApartmentRoomColumns = 7;
static constexpr i32 skImplScenarioApartmentWallAbove = 7;
static constexpr i32 skImplScenarioApartmentWallBelow = 10;
static constexpr u32 skImplScenarioApartmentRoomResidentsMax = 2u;

// rows of each flight of stairs, by turns at the top and bottom of the left
//   wall so that going up more than a floor means walking along it
static constexpr srat::array<i32, 2> skImplScenarioApartmentStairsTop {{
	1, 13,
}};
static constexpr i32 skImplScenarioApartmentStairsLength = 4;

// builds one floor's rooms, adding them to the list
static
auto impl_scenario_apartment_rooms_create(
	ImplScenarioData & data,
	csim::Zone const floor,
	std::vector<csim::ZoneRegion> & rooms
) -> void
{
	i32 const right = skImplScenarioApartmentDim.x - 1;
	i32 const bottom = skImplScenarioApartmentDim.y - 1;
	for (bool const above : { true, false }) {
		// -- wall along the corridor
		i32 const wall = (
			above
			? skImplScenarioApartmentWallAbove
			: skImplScenarioApartmentWallBelow
		);
		i32 const top = above ? 1 : wall + 1;
		i32 const last = above ? wall - 1 : bottom - 1;
		impl_scenario_tiles_fill(
			floor,
			{ { skImplScenarioApartmentRoomsLeft, wall }, { right, wall } },
			skImplScenarioWall
		);

		// -- rooms, each with a wall on its left and a door to the corridor
		i32 const columns = skImplScenarioApartmentRoomColumns;
		for (i32 column = 0; column < columns; ++column) {
			i32 const left = (
				skImplScenarioApartmentRoomsLeft
				+ column * skImplScenarioApartmentRoomPitch
			);
			impl_scenario_tiles_fill(
				floor,
				{ { left, top }, { left, last } },
				skImplScenarioWall
			);
			csim::zone_tile_set(
				floor,
				{ left + 2, wall },
				csim::Tile {
					.kind = csim::TileKind::Door,
					.material = csim::TileMaterial::Wood,
					.height = csim::TileHeight::Full,
				}
			);
			csim::WorldSite const site = csim::world_site_create(
				csim::WorldSiteCreateInfo {
					.name = "apartment",
					.kind = csim::WorldSiteKind::Home,
				}
			);
			data.sites.emplace_back(site);
			rooms.emplace_back(
				impl_scenario_area_create(
					data,
					ImplScenarioAreaCreateInfo {
						.zone = floor,
						.name = "apartment",
						.bounds = {
							{ left + 1, top },
							{ left + skImplScenarioApartmentRoomPitch - 1, last },
						},
						.site = site,
						.role = csim::WorldSiteAreaRole::General,
					}
				)
			);
		}
	}
}

// builds an apartment building, a lobby on the ground and floors of rooms
//   above it
// returns its rooms
static
auto impl_scenario_apartment_create(
	ImplScenarioData & data,
	i32v2 const corner
) -> std::vector<csim::ZoneRegion>
{
	// -- lobby, with doors on both sides
	i32bbox2 const box {
		{ 0, 0 },
		skImplScenarioApartmentDim - i32v2 { 1, 1 },
	};
	i32 const doorX = corner.x + skImplScenarioApartmentDim.x / 2;
	srat::array<i32v2, 4> const doors {{
		{ doorX, corner.y },
		{ doorX + 1, corner.y },
		{ doorX, corner.y + box.max.y },
		{ doorX + 1, corner.y + box.max.y },
	}};
	impl_scenario_walls_build(
		data.zone,
		impl_scenario_box_offset(box, corner),
		{ doors.ptr(), doors.size() }
	);

	// -- floors, each with stairs down to the one below, at the other end
	//   of the wall from those up
	std::vector<csim::ZoneRegion> rooms {};
	csim::Zone below = data.zone;
	i32v2 belowOrigin = corner;
	for (u32 level = 1u; level <= skImplScenarioApartmentFloors; ++level) {
		std::string const name = std::format("apartment floor {}", level);
		csim::Zone const floor = csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = name.c_str(),
				.worldOrigin = corner,
				.level = static_cast<i32>(level),
				.dim = {
					static_cast<u32>(skImplScenarioApartmentDim.x),
					static_cast<u32>(skImplScenarioApartmentDim.y),
				},
				.fill = skImplScenarioWood,
			}
		);
		data.floors.emplace_back(floor);
		impl_scenario_walls_build(floor, box, {});
		impl_scenario_apartment_rooms_create(data, floor, rooms);
		i32 const first = skImplScenarioApartmentStairsTop[level % 2u];
		for (
			i32 y = first;
			y < first + skImplScenarioApartmentStairsLength;
			++y
		) {
			csim::zone_connect(
				csim::ZoneConnectInfo {
					.kind = csim::ZoneLinkKind::Stairs,
					.zoneA = below,
					.positionA = belowOrigin + i32v2 { 2, y },
					.zoneB = floor,
					.positionB = { 2, y },
				}
			);
		}
		below = floor;
		belowOrigin = { 0, 0 };
	}
	return rooms;
}

// builds the district's apartments and fills them with people
static
auto impl_scenario_medium_apartments_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	ImplScenarioDistrict const & district
) -> void
{
	// -- two on each block set aside for them
	std::vector<csim::ZoneRegion> rooms {};
	i32 const left = (
		skImplScenarioMediumApartmentBlock * skImplScenarioMediumCellPitch * 2
		+ skImplScenarioMediumStreet
	);
	i32 const yard = 5;
	for (i32 const top : skImplScenarioMediumApartmentTops) {
		for (i32 const side : { 0, skImplScenarioMediumCellPitch }) {
			std::vector<csim::ZoneRegion> const built = (
				impl_scenario_apartment_create(
					data,
					district.origin + i32v2 { left + side, top + yard }
				)
			);
			rooms.insert(rooms.end(), built.begin(), built.end());
		}
	}

	// -- one or two in each room, until everyone has one
	u32 waiting = impl_scenario_population_scale(
		createInfo,
		district.apartmentResidents
	);
	for (usize index = 0u; index < rooms.size() && waiting > 0u; ++index) {
		u32 const number = static_cast<u32>(data.households.size()) + 1u;
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = createInfo.worldSeed,
				.time = 0u,
				.entity = number,
				.tag = csim::hash_tag("scenario-apartment-residents"),
			}
		);
		u32 const wanted = (
			stream.nextU32Range(1u, skImplScenarioApartmentRoomResidentsMax + 1u)
		);
		u32 const after = (
			static_cast<u32>(rooms.size() - index - 1u)
			* skImplScenarioApartmentRoomResidentsMax
		);

		// -- or nobody, while the rooms after can still hold everyone
		u64 const key = (
			(static_cast<u64>(static_cast<u32>(district.origin.x)) << 40u)
			^ (static_cast<u64>(static_cast<u32>(district.origin.y)) << 20u)
			^ index
		);
		if (after >= waiting && impl_scenario_home_vacant(createInfo, key)) {
			continue;
		}
		u32 const least = waiting > after ? waiting - after : 1u;
		u32 const count = std::min(std::max(wanted, least), waiting);
		impl_scenario_town_household_create(
			data,
			createInfo,
			rooms[index],
			number,
			count
		);
		waiting -= count;
	}
	SRAT_ASSERT(waiting == 0u);
}

// -----------------------------------------------------------------------------
// -- town transit
// -----------------------------------------------------------------------------

// a closed one way route around a rectangle, clockwise, by the top left tile
//   of the front car at its corners
struct ImplScenarioLoop {
	i32v2 min;
	i32v2 max;
};

static
auto impl_scenario_loop_route(
	ImplScenarioLoop const & loop
) -> std::vector<i32v2>
{
	std::vector<i32v2> route {};
	for (i32 x = loop.min.x; x < loop.max.x; ++x) {
		route.emplace_back(i32v2 { x, loop.min.y });
	}
	for (i32 y = loop.min.y; y < loop.max.y; ++y) {
		route.emplace_back(i32v2 { loop.max.x, y });
	}
	for (i32 x = loop.max.x; x > loop.min.x; --x) {
		route.emplace_back(i32v2 { x, loop.max.y });
	}
	for (i32 y = loop.max.y; y > loop.min.y; --y) {
		route.emplace_back(i32v2 { loop.min.x, y });
	}
	return route;
}

// adds a stop where the front car reaches the point of the route
static
auto impl_scenario_call_add(
	ImplScenarioData & data,
	csim::TransitLineCreateInfo & line,
	std::string const & name,
	i32v2 const front,
	i32bbox2 const platform
) -> void
{
	auto const at = std::ranges::find(line.route, front);
	SRAT_ASSERT(at != line.route.end());
	csim::ZoneRegion const region = (
		csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = name.c_str(),
				.zone = line.zone,
				.bounds = platform,
			}
		)
	);
	data.regions.emplace_back(region);
	line.calls.emplace_back(
		csim::TransitCall {
			.name = name,
			.platform = region,
			.routeIndex = static_cast<u32>(at - line.route.begin()),
		}
	);
}

// creates the line once its stops are in order along the route
static
auto impl_scenario_line_create(
	ImplScenarioData & data,
	csim::TransitLineCreateInfo & line
) -> void
{
	std::ranges::sort(line.calls, {}, &csim::TransitCall::routeIndex);
	data.transitLines.emplace_back(csim::transit_line_create(line));
}


auto impl_scenario_tram_underground() -> ImplScenarioTramLayout
{
	return ImplScenarioTramLayout {
		.kind = csim::TransitKind::Underground,
		.width = 16,
		.near = 1,
		.far = 11,
		.platform = { { 0, 5 }, { 19, 10 } },
		.waiting = { { 0, 8 }, { 19, 10 } },
		.stairRows = { 7 },
		.groundRows = { 7 },
		.around = skImplScenarioWall,
		// a trench, so nobody walks the tunnel from one station to the next
		.track = skImplScenarioGap,
		.cars = 3u,
		.seats = 40u,
	};
}

// over the middle of a street, with stairs down to both of its sidewalks
auto impl_scenario_tram_suspended() -> ImplScenarioTramLayout
{
	return ImplScenarioTramLayout {
		.kind = csim::TransitKind::Suspended,
		.width = 12,
		.near = 0,
		.far = 8,
		.platform = { { 0, 4 }, { 19, 7 } },
		.waiting = { { 0, 4 }, { 19, 7 } },
		.stairRows = { 5, 6 },
		.groundRows = { 3, 8 },
		.around = skImplScenarioGap,
		.track = skImplScenarioGap,
		.cars = 2u,
		.seats = 24u,
	};
}

// where a suspended line's left edge is, from that of the street below
static constexpr i32 skImplScenarioTramOverhang = 2;

// where stairs are along a platform
static constexpr i32 skImplScenarioTramStairsAlong = 8;
static constexpr i32 skImplScenarioTramStairs = 4;

static constexpr u32 skImplScenarioTramSpeed = 40u;
static constexpr csim::CalendarDuration skImplScenarioTramDwell { 2u };

// tiles of route to each tram of the whole fleet
static constexpr u32 skImplScenarioTramSpacing = 400u;


// lays a line with stations, and gives it trams that go out along one side of
//   it and back along the other
auto impl_scenario_tram_line_create(
	ImplScenarioData & data,
	ImplScenarioTramCreateInfo const & tramInfo
) -> void
{
	// -- positions and boxes as if running across, turned if it runs down
	ImplScenarioTramLayout const & layout = tramInfo.layout;
	bool const down = tramInfo.down;
	auto const turned = [down](i32v2 const at) {
		return down ? i32v2 { at.y, at.x } : at;
	};
	auto const turnedBox = [&](i32bbox2 const box) {
		return i32bbox2 { turned(box.min), turned(box.max) };
	};

	// -- whatever is around it
	i32v2 const dim = turned({ tramInfo.length, layout.width });
	csim::Zone const zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = tramInfo.name,
				.worldOrigin = tramInfo.origin,
				.level = tramInfo.level,
				.dim = { static_cast<u32>(dim.x), static_cast<u32>(dim.y) },
				.fill = layout.around,
			}
		)
	);
	data.floors.emplace_back(zone);

	// -- tracks
	i32 const car = csim::skTransitCarSize;
	i32 const start = 2;
	i32 const end = tramInfo.length - start - car;
	i32 const near = layout.near;
	i32 const far = layout.far;
	srat::array<i32bbox2, 4> const tracks {{
		{ { start, near }, { end + car - 1, near + car - 1 } },
		{ { start, far }, { end + car - 1, far + car - 1 } },
		{ { start, near }, { start + car - 1, far + car - 1 } },
		{ { end, near }, { end + car - 1, far + car - 1 } },
	}};
	for (i32bbox2 const & track : tracks) {
		impl_scenario_tiles_fill(zone, turnedBox(track), layout.track);
	}
	csim::TransitLineCreateInfo line {
		.name = tramInfo.name,
		.kind = layout.kind,
		.zone = zone,
		.route = impl_scenario_loop_route(
			ImplScenarioLoop {
				.min = turned({ start, near }),
				.max = turned({ end, far }),
			}
		),
		.calls = {},
		.vehicleCount = 0u,
		.cars = layout.cars,
		.speed = skImplScenarioTramSpeed,
		.dwell = skImplScenarioTramDwell,
		.seats = layout.seats,
		.lapChannel = tramInfo.channel.id,
	};
	line.vehicleCount = (
		static_cast<u32>(line.route.size()) / skImplScenarioTramSpacing + 1u
	);

	// -- stations
	for (usize index = 0u; index < tramInfo.stations.size(); ++index) {
		// -- platform and stairs
		i32 const stairs = tramInfo.stations[index];
		i32 const left = stairs - skImplScenarioTramStairsAlong;
		auto const along = [&](i32bbox2 const box) {
			return turnedBox(impl_scenario_box_offset(box, { left, 0 }));
		};
		impl_scenario_tiles_fill(
			zone,
			along(layout.platform),
			skImplScenarioConcrete
		);
		for (usize row = 0u; row < layout.stairRows.size(); ++row) {
			for (i32 step = 0; step < skImplScenarioTramStairs; ++step) {
				i32v2 const onPlatform = (
					turned({ stairs + step, layout.stairRows[row] })
				);
				i32v2 const onGround = (
					turned({ stairs + step, layout.groundRows[row] })
				);
				csim::zone_connect(
					csim::ZoneConnectInfo {
						.kind = csim::ZoneLinkKind::Stairs,
						.zoneA = data.zone,
						.positionA = tramInfo.origin + onGround,
						.zoneB = zone,
						.positionB = onPlatform,
					}
				);
			}
		}

		// -- trams stop on both sides, going opposite ways
		i32 const length = car * static_cast<i32>(layout.cars);
		i32 const middle = left + (layout.platform.max.x + 1 - length) / 2;
		i32 const ahead = middle + length - car;
		i32bbox2 const waiting = along(layout.waiting);
		for (bool const onNear : { true, false }) {
			// clockwise runs forward on the near side across, but on the far
			//   side down
			bool const forward = onNear != down;
			impl_scenario_call_add(
				data,
				line,
				std::format("{} station {}", tramInfo.name, index + 1u),
				turned({ forward ? ahead : middle, onNear ? near : far }),
				waiting
			);
		}
	}
	impl_scenario_line_create(data, line);
}

// where the tunnels below downtown run, and where their stations are, from
//   the corner of a district
static constexpr i32 skImplScenarioUndergroundTop = 118;
static constexpr srat::array<i32, 3> skImplScenarioUndergroundColumns {{
	62, 158, 254,
}};

// where the deep tunnels below the squares run, and where their stations are
static constexpr i32 skImplScenarioDeepLeft = 100;
static constexpr srat::array<i32, 2> skImplScenarioDeepRows {{ 80, 130 }};

// streets suspended lines run along, and where their stations are
static constexpr srat::array<i32, 2> skImplScenarioSuspendedTops {{ 36, 196 }};
static constexpr srat::array<i32, 3> skImplScenarioSuspendedColumns {{
	28, 124, 220,
}};
static constexpr i32 skImplScenarioSuspendedLeft = 192;
static constexpr srat::array<i32, 5> skImplScenarioSuspendedRows {{
	22, 58, 94, 138, 214,
}};

// returns where the stations are in every district along a line
static
auto impl_scenario_stations_repeat(
	srat::slice<i32 const> const stations,
	i32 const districts,
	i32 const pitch
) -> std::vector<i32>
{
	std::vector<i32> all {};
	for (i32 district = 0; district < districts; ++district) {
		for (i32 const station : stations) {
			all.emplace_back(district * pitch + station);
		}
	}
	return all;
}

// connects the districts with trams above the streets and below them
static
auto impl_scenario_districts_transit_create(
	ImplScenarioData & data,
	u32v2 const districts
) -> void
{
	i32v2 const pitch = skImplScenarioMediumDistrictPitch;
	i32v2 const count {
		static_cast<i32>(districts.x),
		static_cast<i32>(districts.y),
	};
	i32v2 const length {
		count.x * pitch.x + skImplScenarioMediumStreet,
		count.y * pitch.y + skImplScenarioMediumStreet,
	};
	csim::CommsChannel const channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "trams" }
		)
	);
	data.channels.emplace_back(channel);

	// -- across, above the streets and below downtown
	for (i32 row = 0; row < count.y; ++row) {
		u32 number = static_cast<u32>(row) * 2u;
		for (i32 const top : skImplScenarioSuspendedTops) {
			number += 1u;
			std::string const name = std::format("rail {}", number);
			impl_scenario_tram_line_create(
				data,
				ImplScenarioTramCreateInfo {
					.name = name.c_str(),
					.layout = impl_scenario_tram_suspended(),
					.origin = {
						0,
						row * pitch.y + top - skImplScenarioTramOverhang,
					},
					.level = 1,
					.length = length.x,
					.down = false,
					.stations = impl_scenario_stations_repeat(
						{
							skImplScenarioSuspendedColumns.ptr(),
							skImplScenarioSuspendedColumns.size(),
						},
						count.x,
						pitch.x
					),
					.channel = channel,
				}
			);
		}
		std::string const name = std::format("underground {}", row + 1);
		impl_scenario_tram_line_create(
			data,
			ImplScenarioTramCreateInfo {
				.name = name.c_str(),
				.layout = impl_scenario_tram_underground(),
				.origin = { 0, row * pitch.y + skImplScenarioUndergroundTop },
				.level = -1,
				.length = length.x,
				.down = false,
				.stations = impl_scenario_stations_repeat(
					{
						skImplScenarioUndergroundColumns.ptr(),
						skImplScenarioUndergroundColumns.size(),
					},
					count.x,
					pitch.x
				),
				.channel = channel,
			}
		);
	}

	// -- down, above the streets and, in larger towns, below all of that
	for (i32 column = 0; column < count.x; ++column) {
		std::string const name = std::format("cross rail {}", column + 1);
		impl_scenario_tram_line_create(
			data,
			ImplScenarioTramCreateInfo {
				.name = name.c_str(),
				.layout = impl_scenario_tram_suspended(),
				.origin = {
					column * pitch.x
						+ skImplScenarioSuspendedLeft
						- skImplScenarioTramOverhang,
					0,
				},
				.level = 1,
				.length = length.y,
				.down = true,
				.stations = impl_scenario_stations_repeat(
					{
						skImplScenarioSuspendedRows.ptr(),
						skImplScenarioSuspendedRows.size(),
					},
					count.y,
					pitch.y
				),
				.channel = channel,
			}
		);
		if (count.y < 2) { continue; }
		std::string const deepName = std::format("deep {}", column + 1);
		impl_scenario_tram_line_create(
			data,
			ImplScenarioTramCreateInfo {
				.name = deepName.c_str(),
				.layout = impl_scenario_tram_underground(),
				.origin = { column * pitch.x + skImplScenarioDeepLeft, 0 },
				.level = -2,
				.length = length.y,
				.down = true,
				.stations = impl_scenario_stations_repeat(
					{
						skImplScenarioDeepRows.ptr(),
						skImplScenarioDeepRows.size(),
					},
					count.y,
					pitch.y
				),
				.channel = channel,
			}
		);
	}
}

// chance of working anywhere in town rather than in one's own district


// people of a district to each further pair of teams it has


// builds a town out of districts, each like the one given
static
auto impl_scenario_districts_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	u32v2 const districts,
	ImplScenarioDistrict const & model
) -> void
{
	// -- ground
	i32v2 const pitch = skImplScenarioMediumDistrictPitch;
	data.zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "town",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = {
					skImplScenarioMediumDim.x
						+ (districts.x - 1u) * static_cast<u32>(pitch.x),
					skImplScenarioMediumDim.y
						+ (districts.y - 1u) * static_cast<u32>(pitch.y),
				},
				.fill = skImplScenarioGrass,
			}
		)
	);

	// -- buildings and people
	struct Residents { usize first; usize firstWorkplace; };
	std::vector<Residents> residents {};
	for (u32 index = 0u; index < districts.x * districts.y; ++index) {
		u32 const column = index % districts.x;
		u32 const row = index / districts.x;
		char const * const vertical = row == 0u ? "north" : "south";
		char const * const horizontal = column == 0u ? "west " : "east ";
		ImplScenarioDistrict district = model;
		district.origin = {
			static_cast<i32>(column) * pitch.x,
			static_cast<i32>(row) * pitch.y,
		};
		district.prefix = (
			std::string { districts.y > 1u ? vertical : "" }
			+ (districts.x > 1u ? horizontal : "")
		);
		// one depot, and another in the far corner of the largest town
		district.parcelDepot = index == 0u || index == 3u;
		district.police = index == 0u;
		residents.emplace_back(
			Residents {
				.first = data.characters.size(),
				.firstWorkplace = data.workplaces.size(),
			}
		);
		impl_scenario_medium_streets_create(data, district.origin);
		impl_scenario_medium_downtown_create(data, district);
		impl_scenario_medium_churches_create(data, district);
		impl_scenario_medium_houses_create(data, createInfo, district);
		if (district.apartmentResidents > 0u) {
			impl_scenario_medium_apartments_create(data, createInfo, district);
		}
	}

	// -- faiths, and teams that play on their district's field
	std::vector<csim::Workplace> const offices = data.workplaces;
	impl_scenario_faiths_assign(data, createInfo.registry, createInfo.worldSeed);
	usize const people = data.characters.size();
	u32 const cultFaiths = people > 1500u ? 3u : 2u;
	impl_scenario_cults_create(
		data,
		createInfo.registry,
		createInfo.worldSeed,
		cultFaiths
	);
	for (usize index = 0u; index < residents.size(); ++index) {
		bool const last = index + 1u == residents.size();
		usize const first = residents[index].first;
		usize const end = (
			last ? data.characters.size() : residents[index + 1u].first
		);
		std::vector<entt::entity> const local(
			data.characters.begin() + static_cast<std::ptrdiff_t>(first),
			data.characters.begin() + static_cast<std::ptrdiff_t>(end)
		);
		u32 const teams = 2u * (
			1u + static_cast<u32>(local.size()) / skImplScenarioPeoplePerTeams
		);
		if (local.size() < teams * csim::skTeamPlayers) { continue; }
		impl_scenario_teams_create(
			data,
			createInfo.registry,
			createInfo.worldSeed,
			{ local.data(), local.size() },
			csim::match_fields()[index],
			teams
		);
	}

	// -- everyone else works, most of them close to home
	for (usize index = 0u; index < residents.size(); ++index) {
		bool const last = index + 1u == residents.size();
		usize const end = (
			last ? data.characters.size() : residents[index + 1u].first
		);
		usize const endWorkplace = (
			last ? offices.size() : residents[index + 1u].firstWorkplace
		);
		usize const firstWorkplace = residents[index].firstWorkplace;
		srat::slice<csim::Workplace const> const nearby {
			offices.data() + firstWorkplace,
			endWorkplace - firstWorkplace,
		};
		srat::slice<csim::Workplace const> const anywhere {
			offices.data(),
			offices.size(),
		};
		usize const first = residents[index].first;
		for (usize resident = first; resident < end; ++resident) {
			csim::SampleStream stream = csim::SampleStream::create(
				csim::SampleStreamCreateInfo {
					.worldSeed = createInfo.worldSeed,
					.time = 0u,
					.entity = resident,
					.tag = csim::hash_tag("scenario-commute"),
				}
			);
			bool const commutes = stream.nextChance(skImplScenarioCommuteChance);
			impl_scenario_town_job_assign(
				createInfo.registry,
				createInfo.worldSeed,
				data.characters[resident],
				static_cast<u32>(resident),
				commutes ? anywhere : nearby
			);
		}
	}
	impl_scenario_districts_transit_create(data, districts);
	impl_scenario_town_systems_add(data, createInfo);
}

static
auto impl_scenario_medium_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo
) -> void
{
	ImplScenarioDistrict const district {
		.origin = {},
		.prefix = {},
		.houseResidents = skImplScenarioMediumPeople,
		.apartmentResidents = 0u,
		.officeFloors = skImplScenarioMediumOfficeFloors,
		.venueSize = skImplScenarioMediumVenueSize,
		.parcelDepot = false,
	};
	impl_scenario_districts_create(data, createInfo, { 1u, 1u }, district);
}

// people of each district of the larger towns, by where they live
static constexpr u32 skImplScenarioLargeHouseResidents = 500u;
static constexpr u32 skImplScenarioLargeApartmentResidents = 500u;
static constexpr u32 skImplScenarioLargeOfficeFloors = 4u;
static constexpr u32 skImplScenarioLargeVenueSize = 3u;

static
auto impl_scenario_large_create(
	ImplScenarioData & data,
	csim::ScenarioCreateInfo const & createInfo,
	u32v2 const districts
) -> void
{
	ImplScenarioDistrict const district {
		.origin = {},
		.prefix = {},
		.houseResidents = skImplScenarioLargeHouseResidents,
		.apartmentResidents = skImplScenarioLargeApartmentResidents,
		.officeFloors = skImplScenarioLargeOfficeFloors,
		.venueSize = skImplScenarioLargeVenueSize,
		.parcelDepot = false,
	};
	impl_scenario_districts_create(data, createInfo, districts, district);
}

// -----------------------------------------------------------------------------
// -- lifetime
// -----------------------------------------------------------------------------

// staff kept by each store and tavern, the manager among them, and the
//   hours stores keep
static constexpr usize skImplScenarioStoreStaff = 3u;
static constexpr usize skImplScenarioTavernStaff = 4u;
static constexpr csim::CalendarDuration skImplScenarioStoreOpens = (
	csim::calendar_hours(8u)
);
static constexpr csim::CalendarDuration skImplScenarioStoreHours = (
	csim::calendar_hours(12u)
);

// how long the shift of anyone but a manager is
static constexpr csim::CalendarDuration skImplScenarioStaffShift = (
	csim::calendar_hours(6u)
);

// returns true if the character, at the place in line, may leave an office for
//   other work
static
auto impl_scenario_staff_candidate(
	entt::registry const & registry,
	entt::entity const character,
	usize const place
) -> bool
{
	auto const * const job = (
		registry.try_get<csim::CharacterComponentJob>(character)
	);
	return (
		job
		&& csim::workplace_kind(job->workplace) == csim::WorkplaceKind::Office
		&& !registry.all_of<csim::CharacterComponentAthlete>(character)
		&& place % 5u == 0u
	);
}

// takes on staff for a store or a tavern from those working in offices, the
//   first of them its manager
static
auto impl_scenario_staff_hire(
	ImplScenarioData & data,
	csim::WorkplaceCreateInfo const & createInfo,
	usize const staff,
	usize & next
) -> void
{
	entt::registry & registry = *data.registry;
	csim::Workplace const workplace = csim::workplace_create(createInfo);
	data.workplaces.emplace_back(workplace);
	csim::ZoneRegion const desks = (
		csim::world_site_areas(createInfo.site)[0].region
	);
	usize hired = 0u;
	for (; next < data.characters.size() && hired < staff; ++next) {
		// -- someone at an office, every so often
		entt::entity const character = data.characters[next];
		if (!impl_scenario_staff_candidate(registry, character, next)) {
			continue;
		}
		auto * const job = registry.try_get<csim::CharacterComponentJob>(character);

		// -- the manager keeps it open the whole day, every day
		bool const manager = hired == 0u;
		bool const late = hired % 2u == 0u;
		csim::CalendarDuration const closing {
			createInfo.openLength.ticks - skImplScenarioStaffShift.ticks
		};
		csim::JobRole const role = (
			manager
			? csim::JobRole::Manager
			: createInfo.kind == csim::WorkplaceKind::Tavern
				? csim::JobRole::Bartender
				: csim::JobRole::Clerk
		);
		csim::workplace_worker_remove(job->workplace, character);
		csim::workplace_worker_add(workplace, character);
		*job = csim::CharacterComponentJob {
			.workplace = workplace,
			.desks = desks,
			.shift = {
				.weekdays = manager ? u8 { 0b111111u } : u8 { 0b011111u },
				.start = (
					manager || !late
					? createInfo.opens
					: createInfo.opens + closing
				),
				.length = (
					manager ? createInfo.openLength : skImplScenarioStaffShift
				),
			},
			.role = role,
		};
		hired += 1u;
	}
}

// drivers on each line, and the times of day their shifts start, taken in
//   turn
static constexpr usize skImplScenarioDrivers = 8u;
static constexpr srat::array<csim::CalendarDuration, 3>
skImplScenarioDriverStarts {{
	csim::calendar_hours(5u),
	csim::calendar_hours(13u),
	csim::calendar_hours(21u),
}};
static constexpr csim::CalendarDuration skImplScenarioDriverShift = (
	csim::calendar_hours(8u)
);

// gives the line a depot at its first platform, with drivers taken from those
//   working in offices
static
auto impl_scenario_drivers_hire(
	ImplScenarioData & data,
	csim::TransitLine const line,
	usize & next
) -> void
{
	// -- the depot, where drivers start and end their shifts
	entt::registry & registry = *data.registry;
	csim::TransitLineCreateInfo const & info = csim::transit_line_info(line);
	csim::ZoneRegion const platform = info.calls[0].platform;
	std::string const name = info.name + " depot";
	std::optional<csim::WorldSite> site = (
		csim::world_site_of_region(platform)
	);
	if (!site) {
		site = csim::world_site_create(
			csim::WorldSiteCreateInfo {
				.name = name.c_str(),
				.kind = csim::WorldSiteKind::Workplace,
			}
		);
		csim::world_site_area_add(
			*site,
			csim::WorldSiteArea {
				.region = platform,
				.role = csim::WorldSiteAreaRole::General,
			}
		);
		data.sites.emplace_back(*site);
	}
	csim::Workplace const depot = (
		csim::workplace_create(
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = *site,
				.kind = csim::WorkplaceKind::TramDepot,
			}
		)
	);
	data.workplaces.emplace_back(depot);
	csim::transit_line_service(line).depot = depot;

	// -- round the clock, each with a day off
	usize hired = 0u;
	for (
		;
		next < data.characters.size() && hired < skImplScenarioDrivers;
		++next
	) {
		entt::entity const character = data.characters[next];
		if (!impl_scenario_staff_candidate(registry, character, next)) {
			continue;
		}
		auto & job = registry.get<csim::CharacterComponentJob>(character);
		u8 const dayOff = static_cast<u8>(1u << (hired % 7u));
		csim::workplace_worker_remove(job.workplace, character);
		csim::workplace_worker_add(depot, character);
		job = csim::CharacterComponentJob {
			.workplace = depot,
			.desks = platform,
			.shift = {
				.weekdays = static_cast<u8>(0b1111111u & ~dayOff),
				.start = (
					skImplScenarioDriverStarts[
						hired % skImplScenarioDriverStarts.size()
					]
				),
				.length = skImplScenarioDriverShift,
			},
			.role = csim::JobRole::TramDriver,
		};
		hired += 1u;
	}
}

// couriers at each parcel depot at the least, another for every so many
//   households it serves, and the hours they work at the most
static constexpr usize skImplScenarioCouriers = 3u;
static constexpr usize skImplScenarioCourierHouseholds = 100u;
static constexpr csim::CalendarDuration skImplScenarioCourierStart = (
	csim::calendar_hours(8u)
);
static constexpr csim::CalendarDuration skImplScenarioCourierShift = (
	csim::calendar_hours(10u)
);

// returns how many couriers each parcel depot takes on, more the more
//   households each serves
static
auto impl_scenario_couriers_count(ImplScenarioData const & data) -> usize
{
	usize const served = (
		data.households.size() / std::max<usize>(data.parcelDepots.size(), 1u)
	);
	return skImplScenarioCouriers + served / skImplScenarioCourierHouseholds;
}

// opens the parcel depot, with couriers taken from those working in offices
static
auto impl_scenario_couriers_hire(
	ImplScenarioData & data,
	csim::WorldSite const site,
	usize & next
) -> void
{
	entt::registry & registry = *data.registry;
	std::string const name { csim::world_site_name(site) };
	csim::Workplace const depot = (
		csim::workplace_create(
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = site,
				.kind = csim::WorkplaceKind::ParcelDepot,
			}
		)
	);
	data.workplaces.emplace_back(depot);
	csim::ZoneRegion const room = csim::world_site_areas(site)[0].region;
	usize const couriers = impl_scenario_couriers_count(data);
	usize hired = 0u;
	for (; next < data.characters.size() && hired < couriers; ++next) {
		entt::entity const character = data.characters[next];
		if (!impl_scenario_staff_candidate(registry, character, next)) {
			continue;
		}
		auto & job = registry.get<csim::CharacterComponentJob>(character);
		csim::workplace_worker_remove(job.workplace, character);
		csim::workplace_worker_add(depot, character);
		job = csim::CharacterComponentJob {
			.workplace = depot,
			.desks = room,
			.shift = {
				.weekdays = 0b111111u,
				.start = skImplScenarioCourierStart,
				.length = skImplScenarioCourierShift,
			},
			.role = csim::JobRole::Courier,
		};
		registry.emplace<csim::CharacterComponentCourier>(character);
		hired += 1u;
	}
}

// officers at the station, in pairs, and when each pair's shift starts
static constexpr srat::array<csim::CalendarDuration, 4>
skImplScenarioPoliceStarts {{
	csim::calendar_hours(6u),
	csim::calendar_hours(10u),
	csim::calendar_hours(14u),
	csim::calendar_hours(22u),
}};
static constexpr csim::CalendarDuration skImplScenarioPoliceShift = (
	csim::calendar_hours(8u)
);

// how many people one pair of officers is there for, and the fewest and most
//   pairs a town has
static constexpr usize skImplScenarioPolicePeoplePerPair = 100u;
static constexpr usize skImplScenarioPolicePairsLeast = 4u;
static constexpr usize skImplScenarioPolicePairsMost = 32u;

// returns how many pairs of officers the town has, going by how many live
//   in it
static
auto impl_scenario_police_pairs(ImplScenarioData const & data) -> usize
{
	return std::clamp(
		data.characters.size() / skImplScenarioPolicePeoplePerPair,
		skImplScenarioPolicePairsLeast,
		skImplScenarioPolicePairsMost
	);
}

// opens the police station, with its tip line, and officers taken in pairs
//   from those working in offices
static
auto impl_scenario_police_hire(ImplScenarioData & data, usize & next) -> void
{
	if (!data.police) { return; }
	entt::registry & registry = *data.registry;
	ImplScenarioPolice const & police = *data.police;
	std::string const name { csim::world_site_name(police.site) };
	csim::Workplace const station = (
		csim::workplace_create(
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = police.site,
				.kind = csim::WorkplaceKind::PoliceStation,
			}
		)
	);
	data.workplaces.emplace_back(station);

	// -- anyone may call it, only the station reads it
	std::string const tipName = name + " tip line";
	csim::CommsChannel const tipLine = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo {
				.name = tipName.c_str(),
				.kind = csim::CommsChannelKind::Service,
				.open = true,
			}
		)
	);
	data.channels.emplace_back(tipLine);
	csim::police_station_create(
		csim::PoliceStationCreateInfo {
			.workplace = station,
			.desks = police.desks,
			.cell = police.cell,
			.release = police.release,
			.tipLine = tipLine,
		}
	);

	// -- two by two, the pairs' shifts taken in turn
	std::vector<entt::entity> officers {};
	usize const wanted = impl_scenario_police_pairs(data) * 2u;
	for (; next < data.characters.size() && officers.size() < wanted; ++next) {
		entt::entity const character = data.characters[next];
		if (!impl_scenario_staff_candidate(registry, character, next)) {
			continue;
		}
		auto & job = registry.get<csim::CharacterComponentJob>(character);
		csim::workplace_worker_remove(job.workplace, character);
		csim::workplace_worker_add(station, character);
		job = csim::CharacterComponentJob {
			.workplace = station,
			.desks = police.desks,
			.shift = {
				.weekdays = 0b111111u,
				.start = skImplScenarioPoliceStarts[
					(officers.size() / 2u) % skImplScenarioPoliceStarts.size()
				],
				.length = skImplScenarioPoliceShift,
			},
			.role = csim::JobRole::Officer,
		};
		officers.emplace_back(character);
	}
	for (usize index = 0u; index + 1u < officers.size(); index += 2u) {
		std::string const radioName = std::format(
			"{} radio {}",
			name,
			index / 2u + 1u
		);
		csim::CommsChannel const radio = (
			csim::comms_channel_create(
				csim::CommsChannelCreateInfo {
					.name = radioName.c_str(),
					.kind = csim::CommsChannelKind::Radio,
				}
			)
		);
		data.channels.emplace_back(radio);
		u32 const pair = csim::police_pair_add(
			csim::PolicePair {
				.field = officers[index],
				.desk = officers[index + 1u],
				.radio = radio,
			}
		);
		for (usize partner = 0u; partner < 2u; ++partner) {
			// heard in the ear, rather than read off a phone
			entt::entity const officer = officers[index + partner];
			registry.emplace<csim::CharacterComponentOfficer>(
				officer,
				csim::CharacterComponentOfficer {
					.pair = pair,
					.desk = partner == 1u,
				}
			);
		}
	}
}

// admins at city hall, the hours they keep, and the days they work
// admins at city hall: at least a few, and one for so many pairs of officers
//   asking it things
static constexpr usize skImplScenarioCityAdminsLeast = 2u;
static constexpr usize skImplScenarioCityAdminPairs = 4u;
static constexpr csim::CalendarDuration skImplScenarioCityHallOpens = (
	csim::calendar_hours(8u)
);
static constexpr csim::CalendarDuration skImplScenarioCityHallHours = (
	csim::calendar_hours(9u)
);

// opens city hall, with its records line, and admins taken from those
//   working in offices
static
auto impl_scenario_city_hall_hire(ImplScenarioData & data, usize & next) -> void
{
	if (!data.cityHall) { return; }
	entt::registry & registry = *data.registry;
	ImplScenarioCityHall const & hall = *data.cityHall;
	std::string const name { csim::world_site_name(hall.site) };
	csim::Workplace const workplace = (
		csim::workplace_create(
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = hall.site,
				.kind = csim::WorkplaceKind::CityHall,
			}
		)
	);
	data.workplaces.emplace_back(workplace);

	// -- anyone may ask, only the admins answer
	std::string const lineName = name + " records";
	csim::CommsChannel const line = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo {
				.name = lineName.c_str(),
				.kind = csim::CommsChannelKind::Service,
				.open = true,
			}
		)
	);
	data.channels.emplace_back(line);
	csim::city_hall_create(
		csim::CityHallCreateInfo {
			.workplace = workplace,
			.desks = hall.desks,
			.recordsLine = line,
		}
	);

	// -- weekdays, office hours
	usize const admins = std::max(
		skImplScenarioCityAdminsLeast,
		impl_scenario_police_pairs(data) / skImplScenarioCityAdminPairs
	);
	usize hired = 0u;
	for (
		;
		next < data.characters.size() && hired < admins;
		++next
	) {
		entt::entity const character = data.characters[next];
		if (!impl_scenario_staff_candidate(registry, character, next)) {
			continue;
		}
		auto & job = registry.get<csim::CharacterComponentJob>(character);
		csim::workplace_worker_remove(job.workplace, character);
		csim::workplace_worker_add(workplace, character);
		job = csim::CharacterComponentJob {
			.workplace = workplace,
			.desks = hall.desks,
			.shift = {
				.weekdays = 0b011111u,
				.start = skImplScenarioCityHallOpens,
				.length = skImplScenarioCityHallHours,
			},
			.role = csim::JobRole::CityAdmin,
		};
		hired += 1u;
	}
}

// staffs every store, tavern, transit line and parcel depot, and gives
//   everyone the keys to where they work, as far as they get one
auto impl_scenario_staff_create(ImplScenarioData & data) -> void
{
	if (data.workplaces.empty()) { return; }
	entt::registry & registry = *data.registry;
	usize next = 0u;

	// -- stores
	std::vector<csim::WorldSite> const sites = data.sites;
	for (csim::WorldSite const site : sites) {
		if (csim::world_site_kind(site) != csim::WorldSiteKind::Store) { continue; }
		std::string const name { csim::world_site_name(site) };
		impl_scenario_staff_hire(
			data,
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = site,
				.kind = csim::WorkplaceKind::Store,
				.opens = skImplScenarioStoreOpens,
				.openLength = skImplScenarioStoreHours,
			},
			skImplScenarioStoreStaff,
			next
		);
	}

	// -- taverns
	for (csim::Venue const venue : data.venues) {
		csim::VenueCreateInfo const & info = csim::venue_info(venue);
		if (info.kind != csim::VenueKind::Tavern) { continue; }
		std::optional<csim::WorldSite> const site = (
			csim::world_site_of_region(info.region)
		);
		if (!site) { continue; }
		std::string const name { csim::world_site_name(*site) };
		impl_scenario_staff_hire(
			data,
			csim::WorkplaceCreateInfo {
				.name = name.c_str(),
				.site = *site,
				.kind = csim::WorkplaceKind::Tavern,
				.opens = info.opens,
				.openLength = info.openLength,
			},
			skImplScenarioTavernStaff,
			next
		);
	}

	// -- transit lines
	for (csim::TransitLine const line : data.transitLines) {
		impl_scenario_drivers_hire(data, line, next);
	}

	// -- parcel depots
	for (csim::WorldSite const site : data.parcelDepots) {
		impl_scenario_couriers_hire(data, site, next);
	}

	// -- the police
	impl_scenario_police_hire(data, next);
	impl_scenario_city_hall_hire(data, next);

	// -- what is left of each office spread over its desks again
	for (csim::Workplace const workplace : data.workplaces) {
		if (csim::workplace_kind(workplace) != csim::WorkplaceKind::Office) {
			continue;
		}
		std::vector<csim::ZoneRegion> desks {};
		for (
			csim::WorldSiteArea const & area
			: csim::world_site_areas(csim::workplace_site(workplace))
		) {
			if (area.role == csim::WorldSiteAreaRole::Desks) {
				desks.emplace_back(area.region);
			}
		}
		if (desks.empty()) { continue; }
		srat::slice<entt::entity const> const workers = (
			csim::workplace_workers(workplace)
		);
		for (usize index = 0u; index < workers.size(); ++index) {
			registry.get<csim::CharacterComponentJob>(workers[index]).desks = (
				desks[index % desks.size()]
			);
		}
	}

	// -- keys for managers, and anyone at an office
	for (entt::entity const character : data.characters) {
		auto const * const job = (
			registry.try_get<csim::CharacterComponentJob>(character)
		);
		if (!job) { continue; }
		bool const keyed = (
			job->role == csim::JobRole::Manager
			|| job->role == csim::JobRole::Courier
			|| job->role == csim::JobRole::Officer
			|| job->role == csim::JobRole::CityAdmin
			|| csim::workplace_kind(job->workplace) == csim::WorkplaceKind::Office
		);
		if (!keyed) { continue; }
		registry.get<csim::CharacterComponentInventory>(character).add(
			csim::ItemKind::Key,
			1u,
			csim::workplace_site(job->workplace).id
		);
	}
}

// finds where vans can go, and fills every parcel depot with them
auto impl_scenario_parcel_depots_create(ImplScenarioData & data) -> void
{
	if (data.parcelDepots.empty()) { return; }
	csim::delivery_streets_create(data.zone);
	for (csim::WorldSite const site : data.parcelDepots) {
		std::optional<csim::Workplace> const workplace = (
			csim::workplace_of_site(site)
		);
		std::optional<csim::DeliveryStop> const garage = (
			csim::delivery_stop_of_site(site)
		);
		if (!workplace || !garage) { continue; }

		// -- taking orders by phone from anyone
		std::string const name { csim::world_site_name(site) };
		std::string const ordersName = name + " orders";
		csim::CommsChannel const orders = (
			csim::comms_channel_create(
				csim::CommsChannelCreateInfo {
					.name = ordersName.c_str(),
					.open = true,
				}
			)
		);
		data.channels.emplace_back(orders);
		(void)csim::delivery_depot_create(
			csim::DeliveryDepotCreateInfo {
				.name = name,
				.workplace = *workplace,
				.garage = *garage,
				// one fewer than couriers, who take turns
				.vans = static_cast<u32>(impl_scenario_couriers_count(data) - 1u),
				.orders = orders,
			}
		);
	}
}

// has every store and tavern post its hours on a channel everyone reads
auto impl_scenario_hours_post(ImplScenarioData & data) -> void
{
	csim::CommsChannel const channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "public hours" }
		)
	);
	data.channels.emplace_back(channel);
	for (entt::entity const character : data.characters) {
		csim::comms_channel_member_add(channel, character);
	}
	for (csim::Workplace const workplace : data.workplaces) {
		std::optional<csim::PublicHours> const hours = (
			csim::public_hours_of_site(csim::workplace_site(workplace))
		);
		if (!hours) { continue; }
		csim::comms_post(
			csim::CommsPostInfo {
				.channel = channel,
				.message = csim::CommsMessage {
					.content = {
						.kind = csim::CommunicationKind::Hours,
						.plan = {},
						.hours = *hours,
					},
					.sender = entt::null,
					.timestamp = { 0u },
					.replyTo = csim::skCommsMessageSentinel,
				},
				.worker = 0u,
			}
		);
	}
}

// returns how a generated town of the size is laid out, from the seed
static
auto impl_scenario_city_plan_info(
	u64 const worldSeed,
	bool const metropolis
) -> csim::CityPlanCreateInfo
{
	// -- the map, and the middle of town a little off its center
	u32v2 const dim = metropolis ? u32v2 { 1600u, 1280u } : u32v2 { 960u, 768u };
	i32 const reach = metropolis ? 560 : 340;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = 0u,
			.entity = 0u,
			.tag = csim::hash_tag("scenario-city-layout"),
		}
	);
	i32v2 const middle {
		static_cast<i32>(dim.x) / 2,
		static_cast<i32>(dim.y) / 2,
	};
	i32v2 const center {
		middle.x + static_cast<i32>(stream.nextU32Range(0u, 61u)) - 30,
		middle.y + static_cast<i32>(stream.nextU32Range(0u, 41u)) - 20,
	};

	// -- villages out along the avenues, on a few of their sides
	std::vector<csim::CityVillage> villages {};
	srat::array<i32v2, 4> const sides {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	}};
	u32 const first = stream.nextU32Range(0u, 4u);
	u32 const count = metropolis ? 4u : 2u;
	for (u32 index = 0u; index < count; ++index) {
		i32v2 const side = sides[(first + index) % 4u];
		i32 const room = (
			side.x != 0
			? (side.x > 0 ? static_cast<i32>(dim.x) - center.x : center.x)
			: (side.y > 0 ? static_cast<i32>(dim.y) - center.y : center.y)
		);
		i32 const radius = metropolis ? 120 : 90;
		i32 const out = i32_min(reach + radius, room - radius / 2);
		if (out <= reach) { continue; }
		i32 const sway = static_cast<i32>(stream.nextU32Range(0u, 61u)) - 30;
		villages.emplace_back(
			csim::CityVillage {
				.center = {
					center.x + side.x * out + (side.x == 0 ? sway : 0),
					center.y + side.y * out + (side.y == 0 ? sway : 0),
				},
				.radius = radius,
			}
		);
	}
	return csim::CityPlanCreateInfo {
		.seed = worldSeed,
		.dim = dim,
		.center = center,
		.reach = reach,
		.villages = villages,
		.peopleMax = metropolis ? 6000u : 2500u,
	};
}

// what a build is on, in the order it goes
enum struct ImplScenarioStage : u8 {
	World,
	Buildings,
	Town,
	Staff,
	Transit,
	Houses,
	Doors,
	Depots,
	Hours,
	Genesis,
	Done,
};

static constexpr usize skImplScenarioStageCount = (
	static_cast<usize>(ImplScenarioStage::Done)
);

// what each stage is shown as
static constexpr srat::array<char const *, skImplScenarioStageCount>
skImplScenarioStageNames {{
	"laying out the world",
	"raising buildings",
	"moving people in",
	"hiring staff",
	"linking transit",
	"watching houses",
	"hanging doors",
	"opening parcel depots",
	"posting hours",
	"playing out the past",
}};

// rough share of a build each stage takes, in milliseconds of a metropolis;
//   the past is given per year played out, or once when made up
static constexpr srat::array<f32, skImplScenarioStageCount>
skImplScenarioStageWeights {{
	30.0f, 110.0f, 25.0f, 1.0f, 4.0f, 130.0f, 8.0f, 225.0f, 1.0f, 0.0f,
}};
static constexpr f32 skImplScenarioGenesisYearWeight = 1500.0f;
static constexpr f32 skImplScenarioGenesisMadeUpWeight = 20.0f;

struct csim::ScenarioBuild {
	ScenarioCreateInfo info;
	ImplScenarioData data;
	ImplScenarioStage stage { ImplScenarioStage::World };
	// a generated town's next building, and who moved into those before it
	usize building { 0u };
	std::vector<ImplScenarioCityResidents> residents {};
	SocialGenesisRun * genesis { nullptr };
};

// returns true for the kinds generated from a city plan
static
auto impl_scenario_generated(csim::ScenarioKind const kind) -> bool
{
	return (
		kind == csim::ScenarioKind::City
		|| kind == csim::ScenarioKind::Metropolis
	);
}

// builds the world of a scenario, or the plan and ground of a generated one
static
auto impl_scenario_world_create(csim::ScenarioBuild & build) -> void
{
	ImplScenarioData & data = build.data;
	csim::ScenarioCreateInfo const & createInfo = build.info;
	switch (createInfo.kind) {
		case csim::ScenarioKind::Doorway:
			impl_scenario_doorway_create(data, createInfo);
			break;
		case csim::ScenarioKind::Eavesdrop:
			impl_scenario_eavesdrop_create(data, createInfo);
			break;
		case csim::ScenarioKind::Plaza:
			impl_scenario_plaza_create(data, createInfo);
			break;
		case csim::ScenarioKind::SmallTown:
			impl_scenario_town_create(data, createInfo);
			break;
		case csim::ScenarioKind::MediumTown:
			impl_scenario_medium_create(data, createInfo);
			break;
		case csim::ScenarioKind::LargeTown:
			impl_scenario_large_create(data, createInfo, { 2u, 1u });
			break;
		case csim::ScenarioKind::HugeTown:
			impl_scenario_large_create(data, createInfo, { 2u, 2u });
			break;
		case csim::ScenarioKind::City:
			impl_scenario_city_begin(
				data,
				impl_scenario_city_plan_info(createInfo.worldSeed, false)
			);
			break;
		case csim::ScenarioKind::Metropolis:
			impl_scenario_city_begin(
				data,
				impl_scenario_city_plan_info(createInfo.worldSeed, true)
			);
			break;
	}
}

// builds the next piece of the scenario, given the time left for it
static
auto impl_scenario_build_piece(
	csim::ScenarioBuild & build,
	f64 const milliseconds
) -> void
{
	using Stage = ImplScenarioStage;
	ImplScenarioData & data = build.data;
	auto const next = [&build]() {
		build.stage = static_cast<Stage>(static_cast<u8>(build.stage) + 1u);
	};
	bool const generated = impl_scenario_generated(build.info.kind);
	switch (build.stage) {
		case Stage::World:
			impl_scenario_world_create(build);
			next();
			return;

		// -- a generated town's buildings, one at a time
		case Stage::Buildings:
			if (
				generated
				&& build.building < impl_scenario_city_building_count(data)
			) {
				impl_scenario_city_building_add(
					data,
					build.info,
					build.building,
					build.residents
				);
				build.building += 1u;
				return;
			}
			next();
			return;
		case Stage::Town:
			if (generated) {
				impl_scenario_city_finish(data, build.info, build.residents);
				build.residents = {};
			}
			next();
			return;

		// -- ways between stops, and homes to be watched
		case Stage::Staff:
			impl_scenario_staff_create(data);
			next();
			return;
		case Stage::Transit:
			csim::transit_network_build();
			next();
			return;
		case Stage::Houses:
			csim::houses_create();
			next();
			return;
		case Stage::Doors:
			csim::doors_create();
			csim::computers_install();
			next();
			return;
		case Stage::Depots:
			impl_scenario_parcel_depots_create(data);
			next();
			return;
		case Stage::Hours:
			impl_scenario_hours_post(data);
			next();
			return;

		// -- who everyone already is to each other
		case Stage::Genesis:
			if (!build.genesis) {
				build.genesis = csim::social_genesis_begin(
					csim::SocialGenesisInfo {
						.registry = build.info.registry,
						.worldSeed = build.info.worldSeed,
						.households = {
							data.households.data(),
							data.households.size(),
						},
						.timestamp = {},
						.historyYears = build.info.historyYears,
					}
				);
			}
			if (!csim::social_genesis_step(*build.genesis, milliseconds)) {
				return;
			}
			csim::social_genesis_end(build.genesis);
			build.genesis = nullptr;
			next();
			return;

		case Stage::Done:
			return;
	}
}

auto csim::scenario_create(
	ScenarioCreateInfo const & createInfo,
	std::source_location const loc
) -> Scenario
{
	ScenarioBuild * const build = scenario_build_begin(createInfo);
	while (!scenario_build_step(*build, 1000.0)) {}
	return scenario_build_end(build, loc);
}

auto csim::scenario_build_begin(
	ScenarioCreateInfo const & createInfo
) -> ScenarioBuild *
{
	// -- start with no speech from earlier scenarios
	speech_clear();
	return new ScenarioBuild {
		.info = createInfo,
		.data = ImplScenarioData {
			.kind = createInfo.kind,
			.registry = &createInfo.registry,
			.zone = {},
			.floors = {},
			.regions = {},
			.characters = {},
			.channels = {},
			.households = {},
			.workplaces = {},
			.sites = {},
			.venues = {},
			.strollSpots = {},
			.crosswalks = {},
			.transitLines = {},
			.churches = {},
			.parcelDepots = {},
			.police = std::nullopt,
		},
	};
}

auto csim::scenario_build_step(
	ScenarioBuild & build,
	f64 const milliseconds
) -> bool
{
	auto const start = std::chrono::steady_clock::now();
	f64 left = milliseconds;
	while (build.stage != ImplScenarioStage::Done) {
		impl_scenario_build_piece(build, std::max(left, 0.0));
		std::chrono::duration<f64, std::milli> const spent = (
			std::chrono::steady_clock::now() - start
		);
		left = milliseconds - spent.count();
		if (left <= 0.0) { break; }
	}
	return build.stage == ImplScenarioStage::Done;
}

auto csim::scenario_build_progress(
	ScenarioBuild const & build
) -> ScenarioBuildProgress
{
	// -- how much of its stage is done
	f32 part = 0.0f;
	if (build.stage == ImplScenarioStage::Buildings && build.data.cityPlan) {
		usize const count = impl_scenario_city_building_count(build.data);
		if (count > 0u) {
			part = static_cast<f32>(build.building) / static_cast<f32>(count);
		}
	}
	if (build.stage == ImplScenarioStage::Genesis && build.genesis) {
		part = social_genesis_progress(*build.genesis);
	}

	// -- and how much of the whole that is, by each stage's share
	bool const generated = impl_scenario_generated(build.info.kind);
	f32 total = 0.0f;
	f32 done = 0.0f;
	for (usize index = 0u; index < skImplScenarioStageCount; ++index) {
		auto const stage = static_cast<ImplScenarioStage>(index);
		f32 weight = skImplScenarioStageWeights[index];
		if (stage == ImplScenarioStage::Genesis) {
			weight = (
				build.info.historyYears == 0u
				? skImplScenarioGenesisMadeUpWeight
				: (
					skImplScenarioGenesisYearWeight
					* static_cast<f32>(build.info.historyYears)
				)
			);
		}
		bool const cityOnly = (
			stage == ImplScenarioStage::Buildings
			|| stage == ImplScenarioStage::Town
		);
		if (cityOnly && !generated) { weight = 0.0f; }
		total += weight;
		if (index < static_cast<usize>(build.stage)) { done += weight; }
		if (index == static_cast<usize>(build.stage)) { done += weight * part; }
	}
	bool const over = build.stage == ImplScenarioStage::Done;
	return ScenarioBuildProgress {
		.stage = (
			over
			? "done"
			: skImplScenarioStageNames[static_cast<usize>(build.stage)]
		),
		.fraction = over || total <= 0.0f ? 1.0f : done / total,
	};
}

auto csim::scenario_build_end(
	ScenarioBuild * const build,
	std::source_location const loc
) -> Scenario
{
	SRAT_ASSERT(build->stage == ImplScenarioStage::Done);
	Scenario const scenario = (
		impl_scenario_pool().allocate(std::move(build->data), loc)
	);
	delete build;
	return scenario;
}

auto csim::scenario_build_cancel(ScenarioBuild * const build) -> void
{
	if (build->genesis) { social_genesis_end(build->genesis); }

	// -- nothing built yet, nothing to undo
	if (build->stage == ImplScenarioStage::World) {
		delete build;
		return;
	}
	Scenario const scenario = (
		impl_scenario_pool().allocate(std::move(build->data), {})
	);
	delete build;
	scenario_destroy(scenario);
}

auto csim::scenario_destroy(Scenario const scenario) -> void
{
	ImplScenarioData & data = impl_scenario_data(scenario);
	characters_contacts_clear(*data.registry);
	for (entt::entity const character : data.characters) {
		character_destroy(*data.registry, character);
	}
	for (TransitLine const line : data.transitLines) {
		transit_line_destroy(line);
	}
	transit_network_build();
	parcels_clear();
	delivery_depots_clear();
	delivery_streets_clear();
	traffic_clear();
	for (Crosswalk const crosswalk : data.crosswalks) {
		crosswalk_destroy(crosswalk);
	}
	characters_transit_stats_clear();
	matches_clear();
	faith_churches_clear();
	cults_clear();
	crimes_clear();
	police_clear();
	city_hall_clear();
	houses_clear();
	footage_clear();
	computers_clear();
	doors_clear();
	character_appointments_clear();
	for (Household const household : data.households) {
		household_destroy(household);
	}
	for (Workplace const workplace : data.workplaces) {
		workplace_destroy(workplace);
	}
	for (Venue const venue : data.venues) {
		venue_destroy(venue);
	}
	for (WorldSite const site : data.sites) {
		world_site_destroy(site);
	}
	for (CommsChannel const channel : data.channels) {
		comms_channel_destroy(channel);
	}
	for (ZoneRegion const region : data.regions) {
		zone_region_destroy(region);
	}
	for (Zone const floor : data.floors) {
		zone_destroy(floor);
	}
	zone_destroy(data.zone);
	if (data.cityPlan) { city_plan_destroy(*data.cityPlan); }
	addresses_clear();

	// -- conversations left running
	srat::slice<Conversation const> const activeSlice = conversations_active();
	std::vector<Conversation> const active(
		activeSlice.begin(),
		activeSlice.end()
	);
	for (Conversation const conversation : active) {
		conversation_destroy(conversation);
	}
	impl_scenario_pool().free(scenario);
	speech_clear();
	memory_events_clear();
	bonds_clear();
	lore_clear();
	persons_clear();
}

// -----------------------------------------------------------------------------
// -- queries
// -----------------------------------------------------------------------------

auto csim::scenario_kind(Scenario const scenario) -> ScenarioKind
{
	return impl_scenario_data(scenario).kind;
}

auto csim::scenario_zone(Scenario const scenario) -> Zone
{
	return impl_scenario_data(scenario).zone;
}

auto csim::scenario_zones(Scenario const scenario) -> std::vector<Zone>
{
	ImplScenarioData const & data = impl_scenario_data(scenario);
	std::vector<Zone> zones { data.zone };
	zones.insert(zones.end(), data.floors.begin(), data.floors.end());
	return zones;
}

auto csim::scenario_zone_regions(
	Scenario const scenario
) -> srat::slice<ZoneRegion const>
{
	std::vector<ZoneRegion> const & regions = (
		impl_scenario_data(scenario).regions
	);
	if (regions.empty()) { return {}; }
	return { regions.data(), regions.size() };
}

auto csim::scenario_city_plan(
	Scenario const scenario
) -> std::optional<CityPlan>
{
	return impl_scenario_data(scenario).cityPlan;
}

auto csim::scenario_characters(
	Scenario const scenario
) -> srat::slice<entt::entity const>
{
	std::vector<entt::entity> const & characters = (
		impl_scenario_data(scenario).characters
	);
	if (characters.empty()) { return {}; }
	return { characters.data(), characters.size() };
}
