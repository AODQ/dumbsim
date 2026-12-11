#include <sim/character-mood.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-transit.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/venue.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <optional>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// middle of what the least and most sociable are comfortable with, and how far
//   either way they stay so
static constexpr u32 skImplMoodComfortLeast = 25u;
static constexpr u32 skImplMoodComfortMost = 75u;
static constexpr u32 skImplMoodComfortAround = 12u;

// company gained each tick of talking, and lost each tick alone by the least
//   sociable and for each point more
static constexpr i32 skImplMoodTalking = 130;
static constexpr i32 skImplMoodAlone = 10;
static constexpr i32 skImplMoodAlonePer = 50;

// happiness everything starts from, and what adds to it
static constexpr i32 skImplMoodContent = 65;
static constexpr i32 skImplMoodHungover = -15;
static constexpr i32 skImplMoodTipsy = 10;
static constexpr i32 skImplMoodChat = 5;
static constexpr i32 skImplMoodUncomfortableMax = 40;

// ticks it takes to get most of the way to feeling that way
static constexpr i32 skImplMoodTicks = 1500;

// happiness lost each tick of arguing, in thousandths of a percent
static constexpr i32 skImplMoodArguing = 120;

// drunkenness that is fun
static constexpr u32 skImplMoodTipsyMin = 15u;
static constexpr u32 skImplMoodTipsyMax = 60u;

static
auto impl_mood_clamp(i32 const value) -> u32
{
	return static_cast<u32>(
		std::clamp(value, 0, static_cast<i32>(csim::skCharacterMoodMax))
	);
}

// moves the character's mood on by a tick
static
auto impl_mood_update(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterComponentMood & mood
) -> void
{
	// -- nothing changes for those who aren't there
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const unconscious = (
		activity && csim::character_activity_unconscious(activity->kind)
	);
	if (unconscious) { return; }

	// -- company
	auto const * const talk = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	bool const talking = (
		talk
		&& talk->conversation.id != 0u
		&& csim::conversation_valid(talk->conversation)
	);
	bool const arguing = (
		talking
		&& csim::conversation_kind(talk->conversation)
			== csim::ConversationKind::Argument
	);
	i32 const sociable = (
		csim::character_personality_base(registry, character).sociability
	);
	i32 const alone = skImplMoodAlone + sociable * skImplMoodAlonePer / 100;
	mood.company = impl_mood_clamp(
		static_cast<i32>(mood.company) + (talking ? skImplMoodTalking : -alone)
	);

	// -- what it ought to feel like
	csim::CharacterComfort const comfort = (
		csim::character_comfort(registry, character)
	);
	i32 const company = static_cast<i32>(
		mood.company / (csim::skCharacterMoodMax / 100u)
	);
	i32 const off = std::max(
		{ static_cast<i32>(comfort.low) - company,
		company - static_cast<i32>(comfort.high),
		0 }
	);
	u32 const drunk = csim::character_intoxication(registry, character);
	i32 target = skImplMoodContent;
	target -= std::min(off * 2, skImplMoodUncomfortableMax);
	if (csim::character_hungover(registry, character)) {
		target += skImplMoodHungover;
	}
	if (drunk >= skImplMoodTipsyMin && drunk <= skImplMoodTipsyMax) {
		target += skImplMoodTipsy;
	}
	if (talking && !arguing) { target += skImplMoodChat; }

	// -- and slowly does
	i32 const now = static_cast<i32>(mood.happiness);
	i32 const step = (
		(target * static_cast<i32>(csim::skCharacterMoodMax / 100u) - now)
		/ skImplMoodTicks
	);
	mood.happiness = impl_mood_clamp(
		now + step - (arguing ? skImplMoodArguing : 0)
	);
}

// -----------------------------------------------------------------------------
// -- character mood
// -----------------------------------------------------------------------------

auto csim::character_comfort(
	entt::registry const & registry,
	entt::entity const character
) -> CharacterComfort
{
	u32 const sociable = std::min<u32>(
		character_personality_base(registry, character).sociability,
		100u
	);
	u32 const range = skImplMoodComfortMost - skImplMoodComfortLeast;
	u32 const middle = skImplMoodComfortLeast + sociable * range / 100u;
	return {
		.low = middle - skImplMoodComfortAround,
		.high = middle + skImplMoodComfortAround,
	};
}

auto csim::character_company(
	entt::registry const & registry,
	entt::entity const character
) -> u32
{
	auto const * const mood = (
		registry.try_get<CharacterComponentMood>(character)
	);
	if (mood) { return mood->company / (skCharacterMoodMax / 100u); }
	CharacterComfort const comfort = character_comfort(registry, character);
	return (comfort.low + comfort.high) / 2u;
}

auto csim::character_happiness(
	entt::registry const & registry,
	entt::entity const character
) -> u32
{
	auto const * const mood = (
		registry.try_get<CharacterComponentMood>(character)
	);
	if (!mood) { return static_cast<u32>(skImplMoodContent); }
	return mood->happiness / (skCharacterMoodMax / 100u);
}

auto csim::character_social_desire(
	entt::registry const & registry,
	entt::entity const character
) -> f32
{
	if (!registry.all_of<CharacterComponentMood>(character)) { return 1.0f; }
	CharacterComfort const comfort = character_comfort(registry, character);
	f32 const company = static_cast<f32>(
		character_company(registry, character)
	);
	f32 const high = static_cast<f32>(comfort.high);
	f32 const range = high - static_cast<f32>(comfort.low);
	return std::clamp((high - company) / range, 0.0f, 2.0f);
}

auto csim::character_social_place(
	entt::registry const & registry,
	entt::entity const character
) -> f32
{
	// -- at work
	auto const * const activity = (
		registry.try_get<CharacterComponentActivity>(character)
	);
	bool const working = (
		activity && activity->kind == CharacterActivityKind::Working
	);
	if (working) { return 0.05f; }

	// -- on the tram, or waiting for it
	if (registry.all_of<CharacterComponentTransit>(character)) {
		if (character_transit_idle(registry, character)) { return 0.3f; }
	}

	// -- or anywhere else
	ZonePosition const position = (
		registry.get<CharacterComponentPosition>(character).value
	);
	std::optional<WorldSite> const site = world_site_at(position);
	if (!site) { return 0.6f; }
	switch (world_site_kind(*site)) {
		case WorldSiteKind::Workplace: return 0.1f;
		case WorldSiteKind::Store: return 0.15f;
		case WorldSiteKind::Vehicle: return 0.3f;
		case WorldSiteKind::Home: return 0.6f;
		case WorldSiteKind::Meeting: break;
	}
	std::optional<Venue> const venue = venue_at(position);
	if (!venue) { return 0.6f; }
	switch (venue_info(*venue).kind) {
		case VenueKind::Tavern:
		case VenueKind::GamesHall:
			return 1.0f;
		case VenueKind::Restaurant:
		case VenueKind::SportsField:
		case VenueKind::Park:
		case VenueKind::Square:
			return 0.8f;
		case VenueKind::Cafe: return 0.6f;
		case VenueKind::Newsstand: return 0.4f;
	}
	return 0.6f;
}

auto csim::character_mood_shift(
	entt::registry & registry,
	entt::entity const character,
	i32 const change
) -> void
{
	auto * const mood = registry.try_get<CharacterComponentMood>(character);
	if (!mood) { return; }
	mood->happiness = impl_mood_clamp(
		static_cast<i32>(mood->happiness)
		+ change * static_cast<i32>(skCharacterMoodMax / 100u)
	);
}

auto csim::characters_mood_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 5> const sections {{
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_write<CharacterComponentMood>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-mood",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				auto & moods = (
					context.registry.storage<CharacterComponentMood>()
				);
				entt::entity const * const characters = moods.data();
				executor_parallel_for(
					context.executor,
					static_cast<u32>(moods.size()),
					[&](u32 const begin, u32 const end, u32 const) {
						// a character only writes its own mood
						for (u32 index = begin; index < end; ++index) {
							impl_mood_update(
								context.registry,
								characters[index],
								moods.get(characters[index])
							);
						}
					}
				);
			},
		}
	);
}
