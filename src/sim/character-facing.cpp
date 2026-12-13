#include <sim/character-facing.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-glance.hpp>
#include <sim/character-police.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/crime-plan.hpp>
#include <sim/house.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns the direction from one position to another in the same zone
static
auto impl_facing_towards(
	csim::ZonePosition const & from,
	csim::ZonePosition const & to
) -> std::optional<i32v2>
{
	if (from.zone.id != to.zone.id) { return std::nullopt; }
	i32v2 const direction = to.position - from.position;
	if (direction == i32v2 { 0, 0 }) { return std::nullopt; }
	return direction;
}

// returns the direction towards the character's next step
static
auto impl_facing_walking(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position
) -> std::optional<i32v2>
{
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor >= path.steps.size()) { return std::nullopt; }
	return impl_facing_towards(position, path.steps[path.cursor]);
}

// returns the direction towards the other participant of a pair, or the
//   middle of a group
static
auto impl_facing_conversation(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position
) -> std::optional<i32v2>
{
	auto const * const component = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	if (!component || component->conversation.id == 0u) { return std::nullopt; }
	csim::Conversation const conversation = component->conversation;
	if (!csim::conversation_valid(conversation)) { return std::nullopt; }
	srat::slice<entt::entity const> const participants = (
		csim::conversation_participants(conversation)
	);

	// -- a pair faces each other
	if (participants.size() == 2u) {
		entt::entity const other = (
			participants[0] == character ? participants[1] : participants[0]
		);
		return impl_facing_towards(
			position,
			registry.get<csim::CharacterComponentPosition>(other).value
		);
	}

	// -- a group faces its middle, at double scale to stay exact
	if (participants.size() > 2u) {
		csim::ConversationFootprint const footprint = (
			csim::conversation_footprint(conversation)
		);
		if (footprint.zone.id != position.zone.id) { return std::nullopt; }
		i32v2 const direction = (
			csim::conversation_center_doubled(conversation)
			- (position.position + position.position)
		);
		if (direction == i32v2 { 0, 0 }) { return std::nullopt; }
		return direction;
	}
	return std::nullopt;
}

// returns the direction towards the nearest argument the character can see
static
auto impl_facing_argument(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position
) -> std::optional<i32v2>
{
	// -- check if awake
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const asleep = (
		activity && csim::character_activity_unconscious(activity->kind)
	);
	if (asleep) { return std::nullopt; }

	// -- nearest within earshot, at double scale to stay exact
	i32 const range = static_cast<i32>(csim::skCharacterArgumentRange) * 2;
	i32 nearest = range * range + 1;
	std::optional<i32v2> direction {};
	for (csim::Conversation const conversation : csim::conversations_active()) {
		bool const argument = (
			csim::conversation_kind(conversation)
			== csim::ConversationKind::Argument
		);
		if (!argument) { continue; }
		csim::ConversationFootprint const footprint = (
			csim::conversation_footprint(conversation)
		);
		if (footprint.zone.id != position.zone.id) { continue; }
		i32v2 const offset = (
			csim::conversation_center_doubled(conversation)
			- (position.position + position.position)
		);
		i32 const distance = offset.x * offset.x + offset.y * offset.y;
		if (distance >= nearest || distance == 0) { continue; }
		bool const inSight = (
			csim::zone_line_of_sight(
				position.zone,
				position.position,
				footprint.bounds.min
			)
		);
		if (!inSight) { continue; }
		nearest = distance;
		direction = offset;
	}
	return direction;
}

// returns the direction towards whoever the character follows or watches
static
auto impl_facing_watched(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position
) -> std::optional<i32v2>
{
	auto const * const watch = (
		registry.try_get<csim::CharacterComponentWatch>(character)
	);
	auto const * const follow = (
		registry.try_get<csim::CharacterComponentFollow>(character)
	);
	entt::entity const followed = follow ? follow->target : entt::null;
	entt::entity const watched = watch ? watch->subject : entt::null;
	entt::entity const subject = (
		registry.valid(followed) ? followed : watched
	);
	if (!registry.valid(subject)) {
		if (!watch || !watch->stare) { return std::nullopt; }
		return impl_facing_towards(position, *watch->stare);
	}
	return impl_facing_towards(
		position,
		registry.get<csim::CharacterComponentPosition>(subject).value
	);
}

// returns the direction towards the door a burglar is trying or picking, which
//   takes all of its attention
static
auto impl_facing_door(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position
) -> std::optional<i32v2>
{
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(character)
	);
	if (!burglar || !burglar->atDoor) { return std::nullopt; }
	csim::CrimePlanStep const * const step = (
		csim::crime_plan_step(burglar->plan)
	);
	bool const working = (
		step
		&& (
			step->kind == csim::CrimePlanStepKind::TryDoor
			|| step->kind == csim::CrimePlanStepKind::PickLock
		)
	);
	if (!working) { return std::nullopt; }
	csim::House const * const house = csim::house_of_site(burglar->belief.site);
	if (!house) { return std::nullopt; }
	return impl_facing_towards(position, csim::house_door(*house).tile);
}

// returns the direction towards whoever the character caught watching it
static
auto impl_facing_glance(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZonePosition const & position,
	csim::CalendarTimestamp const timestamp
) -> std::optional<i32v2>
{
	auto const * const glance = (
		registry.try_get<csim::CharacterComponentGlance>(character)
	);
	bool const looks = (
		glance && timestamp < glance->until && registry.valid(glance->at)
	);
	if (!looks) { return std::nullopt; }
	return impl_facing_towards(
		position,
		registry.get<csim::CharacterComponentPosition>(glance->at).value
	);
}

// ticks between each turn of an officer looking all about it
static constexpr u64 skImplFacingScanInterval = 8u;

// returns the next way to face for an officer looking all about it, turning
//   an eighth of the way round each time and holding still between turns,
//   unless it is on its way somewhere
static
auto impl_facing_scan(
	entt::registry const & registry,
	entt::entity const character,
	i32v2 const facing,
	csim::CalendarTimestamp const timestamp
) -> std::optional<i32v2>
{
	auto const * const officer = (
		registry.try_get<csim::CharacterComponentOfficer>(character)
	);
	if (!officer || timestamp >= officer->lookingAround) {
		return std::nullopt;
	}
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor < path.steps.size()) { return std::nullopt; }
	static constexpr srat::array<i32v2, 8> skAround {{
		{ 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 },
		{ -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 },
	}};
	i32v2 const now {
		(facing.x > 0) - (facing.x < 0),
		(facing.y > 0) - (facing.y < 0),
	};
	usize index = 0u;
	for (usize each = 0u; each < skAround.size(); ++each) {
		if (skAround[each] == now) { index = each; }
	}
	if (timestamp.tick % skImplFacingScanInterval != 0u) {
		return skAround[index];
	}
	return skAround[(index + 1u) % skAround.size()];
}

// ticks between looking some other way
static constexpr u64 skImplFacingAroundInterval = 60u;

// returns somewhere else to look now and then, with nothing in particular to
//   look at
static
auto impl_facing_around(
	entt::registry const & registry,
	entt::entity const character,
	csim::CalendarTimestamp const timestamp
) -> std::optional<i32v2>
{
	// -- once in a while, awake
	u64 const id = entt::to_integral(character);
	if ((timestamp.tick + id) % skImplFacingAroundInterval != 0u) {
		return std::nullopt;
	}
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const awake = (
		activity && !csim::character_activity_unconscious(activity->kind)
	);
	if (!awake) { return std::nullopt; }
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = timestamp.tick,
			.entity = id,
			.tag = csim::hash_tag("facing-around"),
		}
	);
	i32v2 const direction {
		static_cast<i32>(stream.nextU32Range(0u, 3u)) - 1,
		static_cast<i32>(stream.nextU32Range(0u, 3u)) - 1,
	};
	if (direction == i32v2 { 0, 0 }) { return std::nullopt; }
	return direction;
}

// returns the direction towards the last speaker to address the character
static
auto impl_facing_addressed(
	entt::entity const character,
	csim::ZonePosition const & position,
	csim::CalendarTimestamp const timestamp
) -> std::optional<i32v2>
{
	std::vector<csim::SpeechAction> const heard = (
		csim::speech_heard(position, timestamp)
	);
	std::optional<i32v2> direction {};
	for (csim::SpeechAction const & action : heard) {
		if (action.addressee != character) { continue; }
		std::optional<i32v2> const towards = (
			impl_facing_towards(position, action.position)
		);
		if (towards) { direction = towards; }
	}
	return direction;
}

// -----------------------------------------------------------------------------
// -- character facing
// -----------------------------------------------------------------------------

auto csim::characters_face(CharactersFaceInfo const & faceInfo) -> void
{
	entt::registry & registry = faceInfo.registry;
	auto & facings = registry.storage<CharacterComponentFacing>();
	auto const & positions = registry.storage<CharacterComponentPosition>();
	entt::entity const * const characters = facings.data();

	executor_parallel_for(
		faceInfo.executor,
		static_cast<u32>(facings.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- find what to face
				// a character only writes its own facing
				entt::entity const character = characters[index];
				ZonePosition const position = positions.get(character).value;
				std::optional<i32v2> direction = impl_facing_scan(
					registry,
					character,
					facings.get(character).direction,
					faceInfo.timestamp
				);
				if (!direction) {
					direction = impl_facing_door(registry, character, position);
				}
				if (!direction) {
					direction = impl_facing_glance(
						registry,
						character,
						position,
						faceInfo.timestamp
					);
				}
				if (!direction) {
					direction = impl_facing_walking(registry, character, position);
				}
				if (!direction) {
					direction = (
						impl_facing_conversation(registry, character, position)
					);
				}
				if (!direction) {
					direction = (
						impl_facing_argument(registry, character, position)
					);
				}
				if (!direction) {
					direction = (
						impl_facing_addressed(
							character,
							position,
							faceInfo.timestamp
						)
					);
				}
				if (!direction) {
					direction = impl_facing_watched(registry, character, position);
				}
				if (!direction) {
					direction = impl_facing_around(
						registry,
						character,
						faceInfo.timestamp
					);
				}
				if (!direction) { continue; }
				facings.get(character).direction = *direction;
			}
		}
	);
}

auto csim::characters_facing_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 13> const sections {{
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentOfficer>(),
		schedule_section_read<CharacterComponentGlance>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentWatch>(),
		schedule_section_read<Tile>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_write<CharacterComponentFacing>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-facing",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_face(
					CharactersFaceInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}
