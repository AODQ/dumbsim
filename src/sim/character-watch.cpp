#include <sim/character-watch.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character.hpp>
#include <sim/conversation-space.hpp>
#include <sim/conversation.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <optional>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between looking for someone to watch
static constexpr u64 skImplWatchInterval = 8u;

// how long someone stays interesting
static constexpr csim::CalendarDuration skImplWatchLength = (
	csim::calendar_minutes(20u)
);

// how interesting someone acting oddly is, or a complete stranger, how much
//   less for each trait known of them, and how much more for saying something
static constexpr i32 skImplWatchScoreOdd = 1000;
static constexpr i32 skImplWatchScoreStranger = 300;
static constexpr i32 skImplWatchScoreTrait = 5;
static constexpr i32 skImplWatchScoreTalking = 30;

// familiarity in percent from which nobody is a stranger
static constexpr i32 skImplWatchFamiliar = 15;

// distance to keep while listening in
static constexpr i32 skImplWatchNear = 3;
static constexpr i32 skImplWatchFar = 5;

// most tiles a search for the way to whoever is watched visits: someone deep
//   in a crowd, or somewhere out of reach, would cost a search of the city
static constexpr u32 skImplWatchVisits = 16384u;

struct ImplWatchDistance {
	i32 near;
	i32 far;
	// changes course on the way
	bool hurries;
};

// and while going after someone unnoticed
static constexpr ImplWatchDistance skImplWatchListen {
	skImplWatchNear, skImplWatchFar, false,
};
static constexpr ImplWatchDistance skImplWatchTail { 3, 4, true };

static
auto impl_watch_distance(i32v2 const a, i32v2 const b) -> i32
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

// returns true if the character has the time to watch people
static
auto impl_watch_idle(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const & talk = (
		registry.get<csim::CharacterComponentConversation>(character)
	);
	if (talk.conversation.id != 0u) { return false; }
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
	return !busy;
}

// returns how interesting someone is, the less known the more so, or nothing
//   when they are no stranger
static
auto impl_watch_interest(
	csim::CharacterComponentMemory const & memory,
	entt::entity const other
) -> std::optional<i32>
{
	// -- someone never met
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(other)
	);
	if (!persona) { return skImplWatchScoreStranger; }
	csim::MemoryPersonaData const & data = memory.personas().data(*persona);
	i32 const familiar = static_cast<i32>(
		csim::memory_persona_familiarity_percent(data.familiarity)
	);
	bool const stranger = !data.name && familiar < skImplWatchFamiliar;
	if (!stranger) { return std::nullopt; }

	// -- or however little is known of them
	i32 const traits = static_cast<i32>(data.appearance.traits.count());
	return skImplWatchScoreStranger - familiar - traits * skImplWatchScoreTrait;
}

// returns true if someone's behaviour catches the character's eye
static
auto impl_watch_stands_out(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other,
	csim::CalendarTimestamp const now
) -> bool
{
	f32 const chance = [&]() {
		switch (csim::character_demeanour(registry, other).kind) {
			case csim::CharacterDemeanourKind::Calm: return 0.0f;
			case csim::CharacterDemeanourKind::Following: return 0.1f;
			case csim::CharacterDemeanourKind::Staring: return 0.15f;
			case csim::CharacterDemeanourKind::Sneaking: return 0.4f;
			case csim::CharacterDemeanourKind::Fleeing: return 0.6f;
			case csim::CharacterDemeanourKind::Trespassing: return 0.25f;
		}
		return 0.0f;
	}();
	if (chance == 0.0f) { return false; }
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = entt::to_integral(other),
			.time = now.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("watch-stands-out"),
		}
	);
	return stream.nextChance(chance);
}

// returns the most interesting person in view, if any
static
auto impl_watch_pick(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const last,
	csim::CalendarTimestamp const now
) -> entt::entity
{
	// -- whoever is the most interesting
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(character)
	);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	entt::entity best = entt::null;
	i32 most = INT32_MIN;
	for (
		entt::entity const other
		: registry.get<csim::CharacterComponentPerception>(character)
			.visibleCharacters()
	) {
		// -- anyone acting oddly, or else anyone new
		bool const odd = impl_watch_stands_out(
			registry,
			character,
			other,
			now
		);
		if (other == last && !odd) { continue; }
		auto const * const talk = (
			registry.try_get<csim::CharacterComponentConversation>(other)
		);
		bool const talking = talk && talk->conversation.id != 0u;

		// -- the closer the better
		std::optional<i32> const interest = (
			odd
			? std::optional { skImplWatchScoreOdd }
			: impl_watch_interest(memory, other)
		);
		if (!interest) { continue; }
		i32 const louder = talking ? skImplWatchScoreTalking : 0;
		i32 const score = *interest + louder - impl_watch_distance(
			position.position,
			registry.get<csim::CharacterComponentPosition>(other)
				.value.position
		);
		if (score <= most) { continue; }
		best = other;
		most = score;
	}
	return best;
}

// returns true if the position is somewhere strangers have no business being
static
auto impl_watch_private(csim::ZonePosition const & position) -> bool
{
	std::optional<csim::WorldSite> const site = csim::world_site_at(position);
	if (!site) { return false; }
	switch (csim::world_site_kind(*site)) {
		case csim::WorldSiteKind::Home:
		case csim::WorldSiteKind::Workplace:
		case csim::WorldSiteKind::Vehicle:
			return true;
		case csim::WorldSiteKind::Store:
		case csim::WorldSiteKind::Meeting:
			return false;
	}
	return false;
}

// walks within earshot, without leaving the region if there is any
static
auto impl_watch_approach(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const subject,
	std::optional<csim::ZoneRegion> const within,
	ImplWatchDistance const distance,
	u32 const worker
) -> void
{
	// -- check if too far
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	bool const walking = path.cursor < path.steps.size();
	if (walking && !distance.hurries) { return; }
	csim::ZonePosition const from = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::ZonePosition const to = (
		registry.get<csim::CharacterComponentPosition>(subject).value
	);
	if (from.zone.id != to.zone.id) { return; }
	if (impl_watch_distance(from.position, to.position) <= distance.far) {
		return;
	}

	// -- or getting close anyway
	bool const closing = (
		walking
		&& path.steps.back().zone.id == to.zone.id
		&& impl_watch_distance(
			path.steps.back().position,
			to.position
		) <= distance.far + 2
	);
	if (closing) { return; }

	// -- the closest free tile within earshot
	i32v2 const facing = (
		registry.get<csim::CharacterComponentFacing>(subject).direction
	);
	std::optional<csim::ZonePosition> spot {};
	i32 closest = INT32_MAX;
	for (i32 y = -distance.far; y <= distance.far; ++y) {
		for (i32 x = -distance.far; x <= distance.far; ++x) {
			i32v2 const offset { x, y };
			if (impl_watch_distance(offset, {}) < distance.near) { continue; }
			csim::ZonePosition const tile {
				.zone = to.zone,
				.position = to.position + offset,
			};
			bool const allowed = (
				within
				? csim::zone_region_contains(*within, tile)
				: !impl_watch_private(tile)
			);
			if (!allowed) { continue; }

			// nobody who is followed should notice
			bool const noticed = (
				!within
				&& csim::character_perception_ahead(facing, offset)
			);
			if (noticed) { continue; }
			bool const standable = csim::tile_standable(
				csim::zone_tile(tile.zone, tile.position)
			);
			if (!standable) { continue; }
			bool const taken = (
				!(csim::zone_occupant(tile.zone, tile.position)
					== csim::skOccupantSentinel)
				|| csim::conversation_space_reserved(tile).id != 0u
			);
			if (taken) { continue; }
			i32 const away = impl_watch_distance(tile.position, from.position);
			if (away >= closest) { continue; }
			closest = away;
			spot = tile;
		}
	}
	// -- or straight after them when there is none, keeping some distance
	if (!spot && !distance.hurries) { return; }
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = from,
			.dst = spot.value_or(to),
			.scratch = csim::path_scratch_worker(worker),
			.visitMax = skImplWatchVisits,
		}
	);
	usize const apart = spot ? 0u : static_cast<usize>(distance.near);
	if (steps.size() <= apart) { return; }
	csim::character_path_set(
		registry,
		character,
		{ steps.ptr(), steps.size() - apart }
	);
}

// -----------------------------------------------------------------------------
// -- character watch
// -----------------------------------------------------------------------------

auto csim::character_watch_subject(
	entt::registry const & registry,
	entt::entity const character
) -> entt::entity
{
	auto const * const watch = (
		registry.try_get<CharacterComponentWatch>(character)
	);
	return watch ? watch->subject : entt::entity { entt::null };
}

auto csim::characters_watch(CharactersWatchInfo const & watchInfo) -> void
{
	entt::registry & registry = watchInfo.registry;
	CalendarTimestamp const now = watchInfo.timestamp;
	auto & watches = registry.storage<CharacterComponentWatch>();
	entt::entity const * const characters = watches.data();
	executor_parallel_for(
		watchInfo.executor,
		static_cast<u32>(watches.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- check if there is still someone to watch
				// a character only writes its own watch and path
				entt::entity const character = characters[index];
				CharacterComponentWatch & watch = watches.get(character);
				auto const & perception = (
					registry.get<CharacterComponentPerception>(character)
				);
				bool const idle = impl_watch_idle(registry, character);
				bool const ashamed = now < watch.awayUntil;
				bool const pinned = (
					idle
					&& !(ashamed && watch.pinned == watch.last)
					&& watch.pinned != entt::null
					&& perception.sees(watch.pinned)
				);
				if (pinned) {
					watch.subject = watch.pinned;
					watch.until = now + skImplWatchLength;
				}
				bool const over = (
					watch.subject != entt::null
					&& (
						!idle
						|| now >= watch.until
						|| !perception.sees(watch.subject)
					)
				);
				if (over) {
					watch.last = watch.subject;
					watch.subject = entt::null;
				}
				if (!idle) { continue; }

				// -- or find someone, now and then
				u64 const stagger = now.tick + entt::to_integral(character);
				if (stagger % skImplWatchInterval != 0u) { continue; }
				if (watch.subject == entt::null) {
					watch.subject = (
						impl_watch_pick(registry, character, watch.last, now)
					);
					watch.until = now + skImplWatchLength;
				}
				if (watch.subject == entt::null) { continue; }

				// -- without leaving wherever it is meant to be
				auto const * const agenda = (
					registry.try_get<CharacterComponentAgenda>(character)
				);
				std::optional<CharacterAgendaEntry> const entry = (
					agenda ? agenda->agendaAtTimestamp(now) : std::nullopt
				);
				bool const there = (
					entry
					&& zone_region_contains(
						entry->region,
						registry.get<CharacterComponentPosition>(character).value
					)
				);

				// nor without anything to hear
				auto const * const talk = (
					registry.try_get<CharacterComponentConversation>(
						watch.subject
					)
				);
				bool const talking = talk && talk->conversation.id != 0u;
				if (!there || !talking) { continue; }
				impl_watch_approach(
					registry,
					character,
					watch.subject,
					entry->region,
					skImplWatchListen,
					worker
				);
			}
		}
	);
}

auto csim::character_following(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const follow = (
		registry.try_get<CharacterComponentFollow>(character)
	);
	return follow && follow->target != entt::null;
}

auto csim::character_shirking(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const follow = (
		registry.try_get<CharacterComponentFollow>(character)
	);
	return follow && follow->target != entt::null && follow->shirks;
}

// ticks between catching up with whoever is followed
static constexpr u64 skImplFollowInterval = 4u;
static constexpr u64 skImplFollowTailInterval = 1u;

// how long someone can be out of sight
static constexpr csim::CalendarDuration skImplFollowLost { 40u };

// how long it is clear where someone out of sight went
static constexpr csim::CalendarDuration skImplFollowGuess { 5u };

// close enough to where someone was last seen, how much further to look from
//   there, and the most steps that may take
static constexpr i32 skImplFollowLookNear = 1;
static constexpr i32 skImplFollowLookAhead = 7;
static constexpr usize skImplFollowLookDetour = 12u;
// most tiles a search for where a lost subject went visits, when they were
//   last seen close by and only a short way there will do
static constexpr u32 skImplFollowLookNearVisits = 512u;

// walks to where someone was last seen
static
auto impl_follow_look(
	entt::registry & registry,
	entt::entity const character,
	csim::ZonePosition const & last,
	// the way they were going
	i32v2 const heading,
	u32 const worker
) -> void
{
	// -- check if on the way
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	if (path.cursor < path.steps.size()) { return; }
	csim::ZonePosition const from = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	bool const near = (
		from.zone.id == last.zone.id
		&& impl_watch_distance(from.position, last.position)
			<= skImplFollowLookNear
	);

	// -- there, or a bit further the way they went
	csim::ZonePosition goal = last;
	i32 const longest = impl_watch_distance(heading, {});
	for (i32 step = skImplFollowLookAhead; near && step > 0; --step) {
		if (longest == 0) { return; }
		i32v2 const offset {
			heading.x * step / longest,
			heading.y * step / longest,
		};
		csim::ZonePosition const tile {
			.zone = last.zone,
			.position = last.position + offset,
		};
		bool const walkable = (
			csim::tile_passable(csim::zone_tile(tile.zone, tile.position))
			&& !impl_watch_private(tile)
		);
		if (!walkable) { continue; }
		goal = tile;
		break;
	}
	if (goal == from || impl_watch_private(goal)) { return; }
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = from,
			.dst = goal,
			.scratch = csim::path_scratch_worker(worker),
			.visitMax = (
				near ? skImplFollowLookNearVisits : skImplWatchVisits
			),
		}
	);

	// -- unless that is a long way round
	if (near && steps.size() > skImplFollowLookDetour) { return; }
	if (steps.empty()) { return; }
	csim::character_path_set(registry, character, steps);
}

auto csim::characters_follow(CharactersWatchInfo const & watchInfo) -> void
{
	entt::registry & registry = watchInfo.registry;
	CalendarTimestamp const now = watchInfo.timestamp;
	auto & follows = registry.storage<CharacterComponentFollow>();
	entt::entity const * const characters = follows.data();
	executor_parallel_for(
		watchInfo.executor,
		static_cast<u32>(follows.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- check if following anyone
				// a character only writes its own follow and path
				entt::entity const character = characters[index];
				CharacterComponentFollow & follow = follows.get(character);
				if (follow.target == entt::null) { continue; }

				// -- until it loses them, or has something else to do
				bool const sees = (
					registry.get<CharacterComponentPerception>(character)
					.sees(follow.target)
				);
				if (sees) { follow.lastSeen = now; }

				// -- or can tell where they went, for a moment
				ZonePosition const there = (
					registry.get<CharacterComponentPosition>(follow.target).value
				);
				bool const tells = (
					now <= follow.lastSeen + skImplFollowGuess
					&& !impl_watch_private(there)
				);
				if (sees || tells) {
					follow.lastPosition = there;
					follow.heading = (
						registry.get<CharacterComponentFacing>(follow.target)
						.direction
					);
				}
				auto const * const agenda = (
					registry.try_get<CharacterComponentAgenda>(character)
				);
				bool const over = (
					now >= follow.until
					|| now > follow.lastSeen + skImplFollowLost
					|| !impl_watch_idle(registry, character)
					|| (
						!follow.shirks && agenda && agenda->agendaAtTimestamp(now)
					)
				);
				if (over) {
					follow.target = entt::null;
					follow.shirks = false;
					continue;
				}

				// -- catch up
				u64 const interval = (
					follow.shirks ? skImplFollowTailInterval : skImplFollowInterval
				);
				if (now.tick % interval != 0u) { continue; }
				if (!sees && follow.lastPosition) {
					impl_follow_look(
						registry,
						character,
						*follow.lastPosition,
						follow.heading,
						worker
					);
				}
				if (!sees) { continue; }
				impl_watch_approach(
					registry,
					character,
					follow.target,
					std::nullopt,
					follow.shirks ? skImplWatchTail : skImplWatchListen,
					worker
				);
			}
		}
	);
}

auto csim::characters_watch_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 15> const sections {{
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentFacing>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-watch",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				CharactersWatchInfo const watchInfo {
					.registry = context.registry,
					.executor = context.executor,
					.timestamp = context.timestamp,
				};
				characters_watch(watchInfo);
				characters_follow(watchInfo);
			},
		}
	);
}
