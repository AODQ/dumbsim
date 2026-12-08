#include <sim/character-agenda.hpp>

#include <sim/character.hpp>
#include <sim/sampler.hpp>

#include <algorithm>

auto csim::CharacterComponentAgenda::overlaps(
	CalendarTimestamp const start,
	CalendarTimestamp const end
) const -> bool
{
	SRAT_ASSERT(start < end);
	return std::ranges::any_of(
		implEntries,
		[start, end](CharacterAgendaEntry const & entry) {
			return entry.start < end && start < entry.end;
		}
	);
}

auto csim::CharacterComponentAgenda::add(
	CharacterAgendaEntry const & entry
) -> bool
{
	if (overlaps(entry.start, entry.end)) { return false; }
	auto const position = std::ranges::upper_bound(
		implEntries,
		entry.start,
		{},
		&CharacterAgendaEntry::start
	);
	implEntries.emplace(position, entry);
	return true;
}

auto csim::CharacterComponentAgenda::current(
	CalendarTimestamp const timestamp
) const -> std::optional<CharacterAgendaEntry>
{
	for (CharacterAgendaEntry const & entry : implEntries) {
		if (entry.start > timestamp) { break; }
		if (timestamp < entry.end) { return entry; }
	}
	return std::nullopt;
}

auto csim::CharacterComponentAgenda::prune(
	CalendarTimestamp const timestamp
) -> void
{
	std::erase_if(
		implEntries,
		[timestamp](CharacterAgendaEntry const & entry) {
			return entry.end <= timestamp;
		}
	);
}

auto csim::CharacterComponentAgenda::entries(
) const -> srat::slice<CharacterAgendaEntry const>
{
	if (implEntries.empty()) { return {}; }
	return { implEntries.data(), implEntries.size() };
}

// -----------------------------------------------------------------------------
// -- character agenda follow
// -----------------------------------------------------------------------------

auto csim::characters_agenda_follow(
	CharactersAgendaFollowInfo const & followInfo
) -> void
{
	entt::registry & registry = followInfo.registry;
	auto & agendas = registry.storage<CharacterComponentAgenda>();
	entt::entity const * const characters = agendas.data();

	executor_parallel_for(
		followInfo.executor,
		static_cast<u32>(agendas.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch character/agenda
				entt::entity const character = characters[index];
				CharacterComponentAgenda & agenda = agendas.get(character);

				// -- prune agenda to current entry
				agenda.prune(followInfo.timestamp);
				std::optional<CharacterAgendaEntry> const entry = (
					agenda.current(followInfo.timestamp)
				);
				if (!entry) { continue; }

				// -- create sample stream
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = followInfo.worldSeed,
						.time = followInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("character-agenda-follow"),
					}
				);

				// -- travel to region
				character_travel_to_region(
					CharacterTravelToRegionInfo {
						.registry = registry,
						.character = character,
						.region = entry->region,
						.scratch = path_scratch_worker(worker),
						.stream = stream,
					}
				);
			}
		}
	);
}

auto csim::characters_agenda_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- REVIEW occupancy is read to pick free tiles
	srat::array<ScheduleSection, 6> const sections {{
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-agenda-follow",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_agenda_follow(
					CharactersAgendaFollowInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
