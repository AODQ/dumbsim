#include <sim/character-intoxication.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character.hpp>
#include <sim/transit.hpp>
#include <sim/sampler.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between having another drink or not, and the chance of it
static constexpr u64 skImplIntoxicationInterval = 20u;
static constexpr f32 skImplIntoxicationChance = 0.4f;

// what a drink adds for someone ordinary, and the most there is
static constexpr u32 skImplIntoxicationDrink = 150u;
static constexpr u32 skImplIntoxicationMax = 1000u;

// returns true if the character is somewhere people drink
static
auto impl_intoxication_drinks(
	entt::registry const & registry,
	entt::entity const character,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	// -- awake and not busy
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const busy = (
		activity
		&& (
			csim::character_activity_unconscious(activity->kind)
			|| activity->kind == csim::CharacterActivityKind::Working
		)
	);
	if (busy) { return false; }

	// -- at a tavern
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	std::optional<csim::Venue> const venue = csim::venue_at(position);
	if (venue && csim::venue_serves_drinks(csim::venue_info(*venue).kind)) {
		return true;
	}

	// -- or watching a match
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	if (!agenda) { return false; }
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda->agendaAtTimestamp(timestamp)
	);
	return (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Watch
		&& csim::zone_region_contains(entry->region, position)
	);
}

// -----------------------------------------------------------------------------
// -- character intoxication
// -----------------------------------------------------------------------------

auto csim::character_intoxication(
	entt::registry const & registry,
	entt::entity const character
) -> u32
{
	auto const * const intoxication = (
		registry.try_get<CharacterComponentIntoxication>(character)
	);
	return intoxication ? intoxication->level / 10u : 0u;
}

auto csim::character_hungover(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const intoxication = (
		registry.try_get<CharacterComponentIntoxication>(character)
	);
	return (
		intoxication
		&& intoxication->hangover > 0u
		&& intoxication->level == 0u
	);
}

// ticks between seeing what drinking does to people
static constexpr u64 skImplIntoxicationEffects = 10u;

// level it has to fall to before getting wasted is news again
static constexpr u32 skImplIntoxicationSober = 30u;

// how long someone wanders, and time until they do again
static constexpr csim::CalendarDuration skImplIntoxicationWander = (
	csim::calendar_minutes(30u)
);
static constexpr csim::CalendarDuration skImplIntoxicationWanderApart = (
	csim::calendar_minutes(60u)
);

// makes what the character is like something to remember
static
auto impl_intoxication_show(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryAction const action,
	csim::CalendarTimestamp const now
) -> void
{
	registry.get<csim::CharacterComponentIntoxication>(character).event = (
		csim::memory_event_create(
			csim::MemoryEventCreateInfo {
				.action = action,
				.actorCount = 1u,
				.actors = { character, entt::null, entt::null },
				.place = (
					registry.get<csim::CharacterComponentPosition>(character).value
				),
				.timestamp = now,
			}
		)
	);
}

// passes out on the spot, unless that is in everyone's way
static
auto impl_intoxication_pass_out(
	entt::registry & registry,
	entt::entity const character,
	csim::CalendarTimestamp const now
) -> void
{
	auto & activity = registry.get<csim::CharacterComponentActivity>(character);
	if (csim::character_activity_unconscious(activity.kind)) { return; }
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::Tile const tile = csim::zone_tile(position.zone, position.position);
	bool const inTheWay = (
		tile.kind != csim::TileKind::Floor
		|| !csim::tile_standable(tile)
		|| csim::transit_vehicle_of_zone(position.zone)
	);
	if (inTheWay) { return; }
	auto const & conversation = (
		registry.get<csim::CharacterComponentConversation>(character)
	);
	if (conversation.conversation.id != 0u) {
		csim::character_conversation_exit(registry, character);
	}
	csim::character_path_set(registry, character, {});
	csim::character_mood_shift(registry, character, -10);
	activity = {
		.kind = csim::CharacterActivityKind::PassedOut,
		.until = now,
	};
	impl_intoxication_show(
		registry,
		character,
		csim::MemoryAction::PassedOut,
		now
	);
}

// loses its way to wherever it should be going
static
auto impl_intoxication_wander(
	entt::registry & registry,
	entt::entity const character,
	srat::slice<csim::ZoneRegion const> const spots,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	// -- on the way somewhere
	auto & intoxication = (
		registry.get<csim::CharacterComponentIntoxication>(character)
	);
	if (spots.empty() || now < intoxication.nextWander) { return; }
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	bool const travelling = (
		entry && !csim::zone_region_contains(entry->region, position)
	);
	if (!travelling || csim::transit_vehicle_of_zone(position.zone)) { return; }

	// -- somewhere else instead
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = now.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("intoxication-wander"),
		}
	);
	intoxication.nextWander = now + skImplIntoxicationWanderApart;
	csim::CalendarTimestamp const end = now + skImplIntoxicationWander;
	agenda.clear(now, end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Wander,
			.region = spots[
				stream.nextU32Range(0u, static_cast<u32>(spots.size()))
			],
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
}

// lets drinking too much have consequences
static
auto impl_intoxication_effects(
	csim::ScheduleSystemContext const & context,
	srat::slice<csim::ZoneRegion const> const spots,
	u64 const worldSeed
) -> void
{
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	auto const view = registry.view<
		csim::CharacterComponentIntoxication,
		csim::CharacterComponentActivity,
		csim::CharacterComponentAgenda,
		csim::CharacterComponentConversation
	>();
	for (entt::entity const character : view) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skImplIntoxicationEffects != 0u) { continue; }
		auto & intoxication = (
			view.get<csim::CharacterComponentIntoxication>(character)
		);
		auto & activity = (
			view.get<csim::CharacterComponentActivity>(character)
		);
		u32 const drunk = intoxication.level / 10u;

		// -- come to
		if (activity.kind == csim::CharacterActivityKind::PassedOut) {
			if (drunk >= csim::skCharacterComesTo) { continue; }
			activity = {
				.kind = csim::CharacterActivityKind::Idle,
				.until = {},
			};
			intoxication.hangover = static_cast<u16>(
				csim::calendar_hours(8u).ticks
			);
		}

		// -- what others see
		if (drunk < skImplIntoxicationSober) { intoxication.event = { 0u }; }
		bool const shows = (
			drunk >= csim::skCharacterWasted && intoxication.event.id == 0u
		);
		if (shows) {
			impl_intoxication_show(
				registry,
				character,
				csim::MemoryAction::Drunk,
				now
			);
		}

		// -- and what it does to them
		if (drunk >= csim::skCharacterPassesOut) {
			impl_intoxication_pass_out(registry, character, now);
			continue;
		}
		bool const lost = (
			drunk >= csim::skCharacterLost
			&& activity.kind == csim::CharacterActivityKind::Idle
		);
		if (lost) {
			impl_intoxication_wander(registry, character, spots, now, worldSeed);
		}
	}
}

// how much they mean to drink, going by what they are like and the day
static constexpr i32 skImplIntoxicationSwingMin = -50;
static constexpr u32 skImplIntoxicationSwing = 66u;

// returns how drunk the character lets itself get that day
static
auto impl_intoxication_limit(
	entt::registry const & registry,
	entt::entity const character,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> i32
{
	csim::CharacterPersonality const personality = (
		csim::character_personality_base(registry, character)
	);
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = csim::calendar_day_index(now - csim::calendar_hours(6u)),
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("intoxication-limit"),
		}
	);
	i32 const swing = skImplIntoxicationSwingMin + static_cast<i32>(
		stream.nextU32Range(0u, skImplIntoxicationSwing)
	);
	i32 const sorrow = (
		50 - static_cast<i32>(csim::character_happiness(registry, character))
	);
	return (
		(personality.sociability + 100 - personality.patience) / 2
		+ swing
		+ std::max(sorrow, 0) / 2
	);
}

auto csim::characters_intoxication_schedule_add(
	Schedule const schedule,
	u64 const worldSeed,
	srat::slice<ZoneRegion const> const strollSpots
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 5> const sections {{
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentIntoxication>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-intoxication",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				entt::registry & registry = context.registry;
				auto & levels = registry.storage<CharacterComponentIntoxication>();
				entt::entity const * const characters = levels.data();
				executor_parallel_for(
					context.executor,
					static_cast<u32>(levels.size()),
					[&](u32 const begin, u32 const end, u32 const) {
						for (u32 index = begin; index < end; ++index) {
							// -- sober up
							// a character only writes its own level
							entt::entity const character = characters[index];
							u16 & level = levels.get(character).level;
							if (level > 0u) { level -= 1u; }
							u16 & hangover = levels.get(character).hangover;
							if (hangover > 0u) { hangover -= 1u; }

							// -- have another
							u64 const id = entt::to_integral(character);
							u64 const tick = context.timestamp.tick;
							if ((tick + id) % skImplIntoxicationInterval != 0u) {
								continue;
							}
							bool const drinks = (
								impl_intoxication_drinks(
									registry,
									character,
									context.timestamp
								)
							);
							if (!drinks || tick < csim::calendar_hours(6u).ticks) {
								continue;
							}
							i32 const limit = (
								impl_intoxication_limit(
									registry,
									character,
									context.timestamp,
									worldSeed
								)
							);
							if (static_cast<i32>(level / 10u) >= limit) { continue; }
							SampleStream stream = SampleStream::create(
								SampleStreamCreateInfo {
									.worldSeed = worldSeed,
									.time = tick,
									.entity = id,
									.tag = hash_tag("intoxication"),
								}
							);
							if (!stream.nextChance(skImplIntoxicationChance)) {
								continue;
							}
							u32 const resistance = (
								character_personality(registry, character)
								.resistance
							);
							u32 const drink = (
								skImplIntoxicationDrink * (150u - resistance) / 100u
							);
							level = static_cast<u16>(
								std::min(level + drink, skImplIntoxicationMax)
							);
						}
					}
				);
			},
		}
	);

	// -- what it does to people
	std::vector<ZoneRegion> const spots(strollSpots.begin(), strollSpots.end());
	srat::array<ScheduleSection, 12> const effectSections {{
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_read<Tile>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentIntoxication>(),
		schedule_section_write<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<MemoryEvent>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-intoxication-effects",
			.sections = { effectSections.ptr(), effectSections.size() },
			.fn = [worldSeed, spots](ScheduleSystemContext const & context) {
				impl_intoxication_effects(
					context,
					{ spots.data(), spots.size() },
					worldSeed
				);
			},
		}
	);
}
