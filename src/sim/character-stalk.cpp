#include <sim/character-stalk.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-cult.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how long someone is followed, and time until doing it again
static constexpr csim::CalendarDuration skImplStalkFollowTime = (
	csim::calendar_minutes(45u)
);
static constexpr csim::CalendarDuration skImplStalkFollowApart = (
	csim::calendar_hours(2u)
);

// furthest away to go looking for someone
static constexpr csim::CalendarDuration skImplStalkFollowFar = (
	csim::calendar_minutes(60u)
);

// ticks between stalkers thinking about it
static constexpr u64 skImplStalkInterval = 20u;

// liking at which someone stops being interesting, and time after which anyone
//   does
static constexpr i32 skImplStalkDisliked = -8;
static constexpr csim::CalendarDuration skImplStalkLongest = (
	csim::calendar_days(12u)
);

// -----------------------------------------------------------------------------
// -- character stalk
// -----------------------------------------------------------------------------

auto csim::character_stalk_seek(CharacterStalkSeekInfo const & seekInfo) -> bool
{
	entt::registry & registry = seekInfo.registry;
	entt::entity const character = seekInfo.character;
	CalendarTimestamp const now = seekInfo.timestamp;

	// -- with nothing better to do
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	bool const busy = (
		agenda.agendaAtTimestamp(now).has_value()
		|| (
			registry.get<csim::CharacterComponentConversation>(character)
			.conversation.id != 0u
		)
		|| (
			registry.get<csim::CharacterComponentActivity>(character).kind
			!= csim::CharacterActivityKind::Idle
		)
	);
	if (busy) { return false; }

	// -- after them, if in sight
	bool const sees = (
		registry.get<csim::CharacterComponentPerception>(character)
		.sees(seekInfo.target)
	);
	if (sees) {
		auto & follow = (
			registry.get<csim::CharacterComponentFollow>(character)
		);
		follow.target = seekInfo.target;
		follow.until = now + skImplStalkFollowTime;
		follow.lastSeen = now;
		return true;
	}

	// -- or where they usually are, or were last
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(character)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(seekInfo.target)
	);
	if (!persona) { return false; }
	std::optional<csim::WorldSite> site = (
		memory.whereabouts().expectedAt(*persona, now)
	);
	if (!site) {
		for (
			csim::MemorySpotted const & spotted
			: memory.whereabouts().spotted()
		) {
			bool const out = (
				spotted.persona == *persona
				&& spotted.stay.site
				&& csim::world_site_valid(*spotted.stay.site)
				&& (
					csim::world_site_kind(*spotted.stay.site)
					== csim::WorldSiteKind::Meeting
				)
			);
			if (out) { site = spotted.stay.site; }
		}
	}
	if (!site || !csim::world_site_valid(*site)) { return false; }

	// -- if it is open to everyone
	for (csim::Venue const venue : csim::venues()) {
		csim::ZoneRegion const region = csim::venue_info(venue).region;
		if (csim::world_site_of_region(region) != site) { continue; }
		csim::CalendarDuration const travel = (
			csim::character_agenda_travel_estimate(
				registry.get<csim::CharacterComponentPosition>(character).value,
				region,
				registry.get<csim::CharacterComponentMovement>(character).speed
			)
		);
		if (travel > skImplStalkFollowFar) { return false; }
		csim::CalendarTimestamp const end = (
			now + travel + skImplStalkFollowTime
		);
		if (agenda.overlaps(now, end)) { return false; }
		if (!csim::venue_open(venue, now, end)) { return false; }
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Follow,
				.region = region,
				.start = now,
				.end = end,
			}
		);
		SRAT_ASSERT(added);
		return true;
	}
	return false;
}

auto csim::character_stalk_pick(
	entt::registry const & registry,
	entt::entity const character,
	srat::slice<entt::entity const> const excluded,
	SampleStream & stream
) -> entt::entity
{
	auto const & memory = registry.get<CharacterComponentMemory>(character);
	std::vector<entt::entity> anyone {};
	auto const * const home = (
		registry.try_get<CharacterComponentHousehold>(character)
	);
	auto const livesWith = [&](entt::entity const other) {
		auto const * const theirs = (
			registry.try_get<CharacterComponentHousehold>(other)
		);
		return (
			home && theirs && home->household.id == theirs->household.id
		);
	};
	for (MemoryPersona const persona : memory.personas().personas()) {
		// family may be taken for strangers until recognised
		entt::entity const other = memory.personas().data(persona).believed;
		bool const fits = (
			other != entt::null
			&& registry.valid(other)
			&& !livesWith(other)
			&& memory.liking(persona) > skImplStalkDisliked
			&& !std::ranges::contains(excluded, other)
		);
		if (fits) { anyone.emplace_back(other); }
	}
	if (anyone.empty()) { return entt::null; }
	return anyone[stream.nextU32Range(0u, static_cast<u32>(anyone.size()))];
}

// lets the stalker look for someone, or go after them
static
auto impl_stalk_update(
	entt::registry & registry,
	entt::entity const character,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	auto & stalker = registry.get<csim::CharacterComponentStalker>(character);
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);

	// -- tired of them
	if (stalker.target != entt::null) {
		std::optional<csim::MemoryPersona> const persona = (
			registry.valid(stalker.target)
			? memory.personas().believedPersona(stalker.target)
			: std::nullopt
		);
		bool const over = (
			!persona
			|| memory.liking(*persona) <= skImplStalkDisliked
			|| now > stalker.since + skImplStalkLongest
		);
		if (over) {
			stalker.target = entt::null;
			stalker.nextTarget = now + csim::calendar_hours(6u);
		}
	}

	// -- someone new
	if (stalker.target == entt::null && now >= stalker.nextTarget) {
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = now.tick,
				.entity = entt::to_integral(character),
				.tag = csim::hash_tag("stalk-pick"),
			}
		);
		stalker.target = (
			csim::character_stalk_pick(registry, character, {}, stream)
		);
		stalker.since = now;
		stalker.nextTarget = now + csim::calendar_hours(2u);
	}

	// -- keeps an eye on them
	auto * const watch = (
		registry.try_get<csim::CharacterComponentWatch>(character)
	);
	if (watch) { watch->pinned = stalker.target; }
	memory.whereaboutsMut().pin(
		stalker.target == entt::null
		? std::nullopt
		: memory.personas().believedPersona(stalker.target)
	);
	if (stalker.target == entt::null || now < stalker.nextFollow) { return; }
	bool const seeks = csim::character_stalk_seek(
		csim::CharacterStalkSeekInfo {
			.registry = registry,
			.character = character,
			.target = stalker.target,
			.timestamp = now,
		}
	);
	if (seeks) { stalker.nextFollow = now + skImplStalkFollowApart; }
}

auto csim::characters_stalk_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 14> const sections {{
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentCult>(),
		schedule_section_write<CharacterComponentStalker>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentAgenda>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-stalk",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				entt::registry & registry = context.registry;
				auto const view = registry.view<CharacterComponentStalker>();
				for (entt::entity const character : view) {
					u64 const stagger = (
						context.timestamp.tick + entt::to_integral(character)
					);
					if (stagger % skImplStalkInterval != 0u) { continue; }
					auto const * const member = (
						registry.try_get<CharacterComponentCult>(character)
					);
					if (member && member->cult.id != 0u) { continue; }
					impl_stalk_update(
						registry,
						character,
						context.timestamp,
						worldSeed
					);
				}
			},
		}
	);
}
