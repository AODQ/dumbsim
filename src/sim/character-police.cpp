#include <sim/character-police.hpp>
#include <sim/city-hall.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-question.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-crime-talk.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/comms.hpp>
#include <sim/conversation.hpp>
#include <sim/faith.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>
#include <sim/zone.hpp>
#include <sim/crime-investigation.hpp>
#include <sim/crime.hpp>
#include <sim/household.hpp>
#include <sim/house.hpp>
#include <sim/sampler.hpp>
#include <sim/workplace.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between people thinking about calling the police
static constexpr u64 skImplPoliceReportInterval = 5u;

// how recently something must have been seen to be called in as happening
static constexpr csim::CalendarDuration skImplPoliceLive = (
	csim::calendar_minutes(20u)
);

// inclination under which people call in what they saw
static constexpr i32 skImplPoliceLawful = 40;

// liking from which a witness covers for someone, and dislike from which even
//   a crook tells on them
static constexpr i32 skImplPoliceCover = 40;
static constexpr i32 skImplPoliceSpite = -30;

// how long anyone held pending a verdict is planned to stay, renewed
static constexpr csim::CalendarDuration skImplPoliceHold = (
	csim::calendar_days(30u)
);

static
auto impl_police_name(
	entt::registry const & registry,
	entt::entity const character
) -> csim::CharacterName
{
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(character)
	);
	return name ? name->value : csim::CharacterName {};
}





// returns true if the character is held in the cell
static
auto impl_police_jailed(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	return registry.all_of<csim::CharacterComponentJailed>(character);
}

static
auto impl_police_action(csim::CrimeKind const kind) -> csim::MemoryAction
{
	return (
		kind == csim::CrimeKind::Burglary
		? csim::MemoryAction::BreakIn
		: csim::MemoryAction::Theft
	);
}

// returns who someone seen is taken for, by name, unknown when nobody
static
auto impl_police_describe(
	csim::CrimeNotice const * const notice
) -> csim::MemoryReportActor
{
	csim::MemoryReportActor actor {
		.kind = csim::MemoryReportActorKind::Unknown,
		.name = {},
		.looks = {},
	};
	if (!notice || !notice->name) { return actor; }
	actor.kind = csim::MemoryReportActorKind::Named;
	actor.name = *notice->name;
	return actor;
}

// adds what was made out of someone seen to a call, apart from who they were
//   taken for
static
auto impl_police_seen(
	csim::CommunicationPolice police,
	csim::CrimeNotice const * const notice
) -> csim::CommunicationPolice
{
	if (!notice) { return police; }
	csim::api::Description const said = csim::police_notice_description(*notice);
	police.looks = said.looks;
	police.looksConfidence = said.looksConfidence;
	police.suspectedConfidence = said.suspectedConfidence;
	police.faceSeen = said.faceSeen;
	return police;
}

// returns the most telling notice of the crime, if any
static
auto impl_police_notice_best(
	entt::registry const & registry,
	entt::entity const character,
	u32 const crime
) -> csim::CrimeNotice const *
{
	auto const * const witness = (
		registry.try_get<csim::CharacterComponentWitness>(character)
	);
	if (!witness) { return nullptr; }
	csim::CrimeNotice const * best = nullptr;
	for (csim::CrimeNotice const & notice : witness->notices) {
		if (notice.crime != crime) { continue; }
		if (!csim::crime_notice_telling(notice)) { continue; }
		bool const better = (
			!best
			|| csim::crime_notice_worth(notice)
				> csim::crime_notice_worth(*best)
		);
		if (better) { best = &notice; }
	}
	return best;
}

// how long after seeing something people stop thinking of calling it in
static constexpr csim::CalendarDuration skImplPoliceForget = (
	csim::calendar_hours(1u)
);

// returns true if the site is someone's home, where anyone else being inside
//   is worth something
static
auto impl_police_private(csim::WorldSite const site) -> bool
{
	return (
		csim::world_site_valid(site)
		&& csim::world_site_kind(site) == csim::WorldSiteKind::Home
	);
}

// returns the notice of the crime about whoever the character is watching
//   for being up to something, if any
static
auto impl_police_notice_watched(
	entt::registry const & registry,
	entt::entity const character,
	u32 const crime,
	csim::CalendarTimestamp const now
) -> csim::CrimeNotice const *
{
	auto const * const watch = (
		registry.try_get<csim::CharacterComponentWatch>(character)
	);
	auto const * const witness = (
		registry.try_get<csim::CharacterComponentWitness>(character)
	);
	if (!watch || !witness || watch->subject == entt::null) { return nullptr; }
	if (now >= watch->until) { return nullptr; }
	for (csim::CrimeNotice const & notice : witness->notices) {
		if (notice.crime == crime && notice.entity == watch->subject) {
			return &notice;
		}
	}
	return nullptr;
}

// has the character call the tip line
static
auto impl_police_call(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryReport const & report,
	csim::CommunicationPolice const & police
) -> void
{
	csim::PoliceStationCreateInfo const * const station = csim::police_station();
	if (!station) { return; }
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::PoliceReport,
		.plan = {},
	};
	content.report = report;
	content.police = police;
	(void)csim::character_phone_send(
		registry,
		character,
		station->tipLine,
		content
	);
}

// -----------------------------------------------------------------------------
// -- reporting
// -----------------------------------------------------------------------------

// has a victim tell the police what happened, and later who it thinks did it
static
auto impl_police_victim_report(
	csim::CharactersPoliceInfo const & info,
	entt::entity const victim
) -> void
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	auto const & investigation = (
		registry.get<csim::CharacterComponentInvestigation>(victim)
	);
	auto & reporter = registry.get<csim::CharacterComponentReporter>(victim);
	for (csim::CrimeInvestigation const & known : investigation.cases) {
		if (known.crime >= csim::crimes().size()) { continue; }
		csim::Crime const & crime = csim::crimes()[known.crime];

		// -- what happened, and anything it saw
		if (!std::ranges::contains(reporter.reported, known.crime)) {
			reporter.reported.emplace_back(known.crime);
			csim::CrimeNotice const * const notice = (
				impl_police_notice_best(registry, victim, known.crime)
			);
			bool const live = (
				notice && now - notice->timestamp <= skImplPoliceLive
			);
			csim::MemoryReport report {};
			report.action = impl_police_action(crime.kind);
			report.actorCount = 2u;
			report.actors[0] = impl_police_describe(notice);
			report.actors[1].kind = csim::MemoryReportActorKind::Teller;
			report.site = known.home;
			report.timestamp = notice ? notice->timestamp : known.noticed;
			report.confidence = (
				!notice || notice->inside ? u8 { 100u } : u8 { 60u }
			);
			impl_police_call(
				registry,
				victim,
				report,
				impl_police_seen(
					csim::CommunicationPolice {
						.kind = (
							live
							? csim::CommunicationPoliceKind::Live
							: csim::CommunicationPoliceKind::Past
						),
						.debugCrime = known.crime,
					},
					notice
				)
			);
		}

		// -- and who it made up its mind did it
		bool const accuses = (
			known.accused != entt::null
			&& !std::ranges::contains(reporter.accused, known.crime)
		);
		if (!accuses) { continue; }
		reporter.accused.emplace_back(known.crime);
		auto const & memory = (
			registry.get<csim::CharacterComponentMemory>(victim)
		);
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(known.accused)
		);
		if (!persona || !memory.personas().data(*persona).name) { continue; }
		csim::MemoryReport report {};
		report.action = impl_police_action(crime.kind);
		report.actorCount = 2u;
		report.actors[0] = csim::MemoryReportActor {
			.kind = csim::MemoryReportActorKind::Named,
			.name = *memory.personas().data(*persona).name,
			.looks = {},
		};
		report.actors[1].kind = csim::MemoryReportActorKind::Teller;
		report.site = known.home;
		report.timestamp = known.noticed;
		report.confidence = 100u;
		impl_police_call(
			registry,
			victim,
			report,
			csim::CommunicationPolice {
				.kind = csim::CommunicationPoliceKind::Accusation,
				.debugCrime = known.crime,
			}
		);
	}
}

// has a witness tell the police about anyone it saw in someone else's house,
//   unless it is covering for them, or would rather stay out of it
static
auto impl_police_witness_report(
	csim::CharactersPoliceInfo const & info,
	entt::entity const witness
) -> void
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	auto const & notices = (
		registry.get<csim::CharacterComponentWitness>(witness).notices
	);
	auto & reporter = registry.get<csim::CharacterComponentReporter>(witness);
	auto const & memory = registry.get<csim::CharacterComponentMemory>(witness);
	for (csim::CrimeNotice const & notice : notices) {
		// -- someone inside a house it doesn't live in
		if (!notice.inside || notice.crime >= csim::crimes().size()) {
			continue;
		}
		if (std::ranges::contains(reporter.reported, notice.crime)) {
			continue;
		}
		csim::Crime const & crime = csim::crimes()[notice.crime];
		if (csim::crime_lives(registry, witness, crime.household)) { continue; }

		// -- anyone inside someone's home, or whoever it caught up to
		//   something somewhere open to all, while it still remembers
		csim::CrimeNotice const * best = (
			impl_police_notice_best(registry, witness, notice.crime)
		);
		if (!impl_police_private(crime.home)) {
			best = impl_police_notice_watched(
				registry,
				witness,
				notice.crime,
				now
			);
			if (!best) {
				if (now - notice.timestamp > skImplPoliceForget) {
					reporter.reported.emplace_back(notice.crime);
				}
				continue;
			}
		}
		reporter.reported.emplace_back(notice.crime);

		// -- told by the law abiding, unless covering for a friend, and by
		//   crooks only about someone they can't stand
		std::optional<csim::MemoryPersona> const persona = (
			best->name ? memory.personas().named(*best->name) : std::nullopt
		);
		i32 const liking = persona ? memory.liking(*persona) : 0;
		bool const lawful = (
			csim::character_inclination(registry, witness) < skImplPoliceLawful
		);
		bool const spite = liking <= skImplPoliceSpite;
		if (liking >= skImplPoliceCover || (!lawful && !spite)) { continue; }
		csim::MemoryReport report {};
		report.action = impl_police_action(crime.kind);
		report.actorCount = 2u;
		report.actors[0] = impl_police_describe(best);
		report.site = crime.home;
		report.timestamp = best->timestamp;
		report.confidence = 80u;
		impl_police_call(
			registry,
			witness,
			report,
			impl_police_seen(
				csim::CommunicationPolice {
					.kind = (
						now - best->timestamp <= skImplPoliceLive
						? csim::CommunicationPoliceKind::Live
						: csim::CommunicationPoliceKind::Past
					),
					.debugCrime = notice.crime,
					.anonymous = !lawful,
				},
				best
			)
		);
	}
}

auto csim::characters_police_report(CharactersPoliceInfo const & info) -> void
{
	if (!police_station() || crimes().empty()) { return; }
	if (info.timestamp.tick % skImplPoliceReportInterval != 0u) { return; }
	entt::registry & registry = info.registry;
	auto const victims = registry.view<
		CharacterComponentInvestigation,
		CharacterComponentReporter
	>();
	for (entt::entity const victim : victims) {
		if (!crime_awake(registry, victim)) { continue; }
		if (impl_police_jailed(registry, victim)) { continue; }
		impl_police_victim_report(info, victim);
	}
	auto const witnesses = registry.view<
		CharacterComponentWitness,
		CharacterComponentReporter
	>();
	for (entt::entity const witness : witnesses) {
		if (!crime_awake(registry, witness)) { continue; }
		if (impl_police_jailed(registry, witness)) { continue; }
		impl_police_witness_report(info, witness);
	}
}

// -----------------------------------------------------------------------------
// -- officer
// -----------------------------------------------------------------------------

auto csim::character_officer_on_shift(
	entt::registry const & registry,
	entt::entity const officer,
	CalendarTimestamp const now
) -> bool
{
	return character_on_shift(registry, officer, now);
}

auto csim::character_officer_doing_text(
	entt::registry const & registry,
	entt::entity const officer,
	CalendarTimestamp const now
) -> std::optional<std::string>
{
	auto const * const state = (
		registry.try_get<CharacterComponentOfficer>(officer)
	);
	if (!state || now >= state->doingUntil) { return std::nullopt; }
	auto const name = [&]() -> std::string {
		bool const known = (
			registry.valid(state->with)
			&& registry.all_of<CharacterComponentName>(state->with)
		);
		if (!known) { return "someone"; }
		return character_name_text(
			registry.get<CharacterComponentName>(state->with).value
		);
	};
	switch (state->doing) {
		case OfficerDoing::Nothing: return std::nullopt;
		case OfficerDoing::Knocking: {
			bool const there = state->doingAt && world_site_valid(*state->doingAt);
			if (!there) { return "knocking"; }
			return std::format(
				"knocking at {}",
				world_site_name(*state->doingAt)
			);
		}
		case OfficerDoing::Talking:
			return std::format("talking to {}", name());
		case OfficerDoing::Approaching:
			return std::format("walking up to {}", name());
		case OfficerDoing::LookingAround: return "looking around";
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- custody
// -----------------------------------------------------------------------------

// moves the character onto a free tile of the region
// returns false when there is none
static
auto impl_police_place(
	csim::CharactersPoliceInfo const & info,
	entt::entity const character,
	csim::ZoneRegion const region
) -> bool
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = info.worldSeed,
			.time = info.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("police-place"),
		}
	);
	std::optional<csim::ZonePosition> const tile = (
		csim::zone_region_free_tile_pick(region, stream)
	);
	if (!tile) { return false; }
	entt::registry & registry = info.registry;
	auto const * const talk = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	if (talk && talk->conversation.id != 0u) {
		csim::character_conversation_exit(registry, character);
	}
	csim::character_place(registry, character, *tile);
	return true;
}

// keeps the character in the cell and asleep, until the time
static
auto impl_police_hold(
	csim::CharactersPoliceInfo const & info,
	entt::entity const character,
	csim::CalendarTimestamp const until
) -> void
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	csim::ZoneRegion const cell = csim::police_station()->cell;
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	bool const planned = (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Jail
		&& entry->end >= until
	);
	if (!planned) {
		agenda.clear(now, until);
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Jail,
				.region = cell,
				.start = now,
				.end = until,
			}
		);
		SRAT_ASSERT(added);
	}
	registry.get<csim::CharacterComponentActivity>(character) = {
		.kind = csim::CharacterActivityKind::Sleeping,
		.until = until,
	};
	auto * const follow = (
		registry.try_get<csim::CharacterComponentFollow>(character)
	);
	if (follow) { follow->target = entt::null; }
}

auto csim::characters_police_custody(CharactersPoliceInfo const & info) -> void
{
	PoliceStationCreateInfo const * const station = police_station();
	if (!station) { return; }
	entt::registry & registry = info.registry;
	CalendarTimestamp const now = info.timestamp;
	std::vector<PoliceCustody> & custody = police_custody_mut();
	for (usize index = 0u; index < custody.size();) {
		PoliceCustody & held = custody[index];
		if (!registry.valid(held.entity)) {
			custody.erase(custody.begin() + static_cast<i64>(index));
			continue;
		}

		// -- let out, outside the station
		bool const done = held.until && now >= *held.until;
		if (done) {
			if (held.held) {
				(void)impl_police_place(info, held.entity, station->release);
				auto & agenda = registry.get<CharacterComponentAgenda>(held.entity);
				std::optional<CharacterAgendaEntry> const entry = (
					agenda.agendaAtTimestamp(now)
				);
				if (entry && entry->purpose == CharacterAgendaPurpose::Jail) {
					agenda.endEntryInProgress(now);
				}
				registry.get<CharacterComponentActivity>(held.entity) = {
					.kind = CharacterActivityKind::Idle,
					.until = {},
				};
				registry.remove<CharacterComponentJailed>(held.entity);
			}
			custody.erase(custody.begin() + static_cast<i64>(index));
			continue;
		}

		// -- put in the cell, and kept there
		CalendarTimestamp const until = (
			held.until.value_or(now + skImplPoliceHold)
		);
		bool const inside = zone_region_contains(
			station->cell,
			registry.get<CharacterComponentPosition>(held.entity).value
		);
		if (!inside && !impl_police_place(info, held.entity, station->cell)) {
			index += 1u;
			continue;
		}
		if (!held.held) {
			held.held = true;
			held.since = now;
			registry.emplace_or_replace<CharacterComponentJailed>(
				held.entity,
				CharacterComponentJailed { .caseId = held.caseId }
			);
		}
		impl_police_hold(info, held.entity, until);
		index += 1u;
	}
}

// -----------------------------------------------------------------------------
// -- schedule
// -----------------------------------------------------------------------------

auto csim::characters_police_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	srat::array<ScheduleSection, 40> const sections {{
		schedule_section_read<Tile>(),
		schedule_section_read<Household>(),
		schedule_section_read<Workplace>(),
		schedule_section_read<Crime>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentName>(),
		schedule_section_read<CharacterComponentAppearance>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentInclination>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentWitness>(),
		schedule_section_read<CharacterComponentInvestigation>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentWatch>(),
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentFaith>(),
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<MemoryEvent>(),
		schedule_section_read<Venue>(),
		schedule_section_write<Occupant>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<CommsChannel>(),
		schedule_section_write<CommsMessage>(),
		schedule_section_write<logic::PoliceCase>(),
		schedule_section_write<CharacterComponentReporter>(),
		schedule_section_write<CharacterComponentOfficer>(),
		schedule_section_write<CharacterComponentJailed>(),
		schedule_section_write<CharacterComponentComms>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentTrail>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
		schedule_section_write<SpeechAction>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-police",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				CharactersPoliceInfo const info {
					.registry = context.registry,
					.timestamp = context.timestamp,
					.worldSeed = worldSeed,
					.worker = executor_worker_index(context.executor),
				};
				characters_police_report(info);
				city_hall_update(
					CityHallUpdateInfo {
						.registry = info.registry,
						.timestamp = info.timestamp,
						.worker = info.worker,
					}
				);
				police_bridge_update(
					PoliceBridgeInfo {
						.registry = info.registry,
						.timestamp = info.timestamp,
						.worldSeed = info.worldSeed,
						.worker = info.worker,
					}
				);
				characters_police_custody(info);
			},
		}
	);
}
