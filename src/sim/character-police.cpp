#include <sim/character-police.hpp>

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

// inclination under which people call in what they saw, and under which they
//   show their id
static constexpr i32 skImplPoliceLawful = 40;
static constexpr i32 skImplPoliceCompliant = 60;

// liking from which a witness covers for someone, and dislike from which even
//   a crook tells on them
static constexpr i32 skImplPoliceCover = 40;
static constexpr i32 skImplPoliceSpite = -30;

// how long officers look around a scene, how far they look, and the ticks
//   each talk takes
static constexpr csim::CalendarDuration skImplPoliceCanvass = (
	csim::calendar_minutes(40u)
);
static constexpr i32 skImplPoliceCanvassRange = 8;
static constexpr u64 skImplPoliceTalkTicks = 6u;

// how long an officer waits at a door, and gives a lead before trying it
//   again, and how many tries it gets
static constexpr csim::CalendarDuration skImplPoliceDoorPatience = (
	csim::calendar_minutes(20u)
);
static constexpr csim::CalendarDuration skImplPoliceRetry = (
	csim::calendar_hours(3u)
);
static constexpr u32 skImplPoliceTries = 4u;

// longest it takes to get anywhere, before giving up on it
static constexpr csim::CalendarDuration skImplPoliceTravelMost = (
	csim::calendar_hours(2u)
);

// how long desk work on a lead takes
static constexpr csim::CalendarDuration skImplPoliceDeskWork = (
	csim::calendar_minutes(20u)
);

// how much each kind of statement counts against whoever it is about
static constexpr i32 skImplPoliceSeenInside = 40;
static constexpr i32 skImplPoliceSeenNear = 12;
static constexpr i32 skImplPoliceArrested = 50;
static constexpr i32 skImplPoliceIdRefused = 8;
static constexpr i32 skImplPoliceAlibiRefused = 10;
static constexpr i32 skImplPoliceAtScene = 20;
static constexpr i32 skImplPoliceContradicted = 30;
static constexpr i32 skImplPoliceCorroborated = -30;
static constexpr i32 skImplPoliceOtherCase = 10;

// how far apart in time two accounts of where someone was may be
static constexpr csim::CalendarDuration skImplPoliceAlibiWindow = (
	csim::calendar_hours(1u)
);

// most people a description may fit to be worth anything
static constexpr usize skImplPoliceLooksMost = 4u;

// score it takes to send a case to the judge, how far ahead of the next the
//   suspect has to be, in tenths, and the score that does without an alibi
static constexpr i32 skImplPoliceSure = 50;
static constexpr i32 skImplPoliceAhead = 13;
static constexpr i32 skImplPoliceCertain = 90;

// how long a case goes without anything new, and at the most, before it is
//   cold
static constexpr csim::CalendarDuration skImplPoliceStale = (
	csim::calendar_hours(6u)
);
static constexpr csim::CalendarDuration skImplPoliceOld = (
	csim::calendar_days(2u)
);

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

// returns the home of the character, if it has one
static
auto impl_police_home(
	entt::registry const & registry,
	entt::entity const character
) -> std::optional<csim::WorldSite>
{
	auto const * const member = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	if (!member || !csim::household_valid(member->household)) {
		return std::nullopt;
	}
	return csim::household_home(member->household);
}

// returns where to stand to see to the site, outside its door for a house
static
auto impl_police_site_region(
	csim::WorldSite const site
) -> std::optional<csim::ZoneRegion>
{
	if (!csim::world_site_valid(site)) { return std::nullopt; }
	csim::House const * const house = csim::house_of_site(site);
	if (house) { return house->doorstep; }
	srat::slice<csim::WorldSiteArea const> const areas = (
		csim::world_site_areas(site)
	);
	if (areas.empty()) { return std::nullopt; }
	return areas[0].region;
}

// returns the distance in tiles between two positions, or nothing on
//   different floors
static
auto impl_police_distance(
	csim::ZonePosition const & a,
	csim::ZonePosition const & b
) -> std::optional<i32>
{
	if (a.zone.id != b.zone.id) { return std::nullopt; }
	i32v2 const offset = a.position - b.position;
	return std::max(std::abs(offset.x), std::abs(offset.y));
}

static
auto impl_police_position(
	entt::registry const & registry,
	entt::entity const character
) -> csim::ZonePosition
{
	return registry.get<csim::CharacterComponentPosition>(character).value;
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

// returns how someone seen would be described, by name or looks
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
	if (!notice) { return actor; }
	if (notice->name) {
		actor.kind = csim::MemoryReportActorKind::Named;
		actor.name = *notice->name;
		return actor;
	}
	actor.kind = csim::MemoryReportActorKind::Looks;
	actor.looks = notice->traits;
	return actor;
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
	auto const worth = [](csim::CrimeNotice const & notice) {
		return (
			(notice.inside ? 1000u : 0u)
			+ (notice.name ? 100u : 0u)
			+ notice.traits.count()
		);
	};
	for (csim::CrimeNotice const & notice : witness->notices) {
		if (notice.crime != crime) { continue; }
		if (!best || worth(notice) > worth(*best)) { best = &notice; }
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
				csim::CommunicationPolice {
					.kind = (
						live
						? csim::CommunicationPoliceKind::Live
						: csim::CommunicationPoliceKind::Past
					),
					.debugCrime = known.crime,
				}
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
			csim::CommunicationPolice {
				.kind = (
					now - best->timestamp <= skImplPoliceLive
					? csim::CommunicationPoliceKind::Live
					: csim::CommunicationPoliceKind::Past
				),
				.debugCrime = notice.crime,
				.anonymous = !lawful,
			}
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
	auto const * const job = registry.try_get<CharacterComponentJob>(officer);
	if (!job) { return false; }
	u64 const day = calendar_day_index(now);
	u64 const time = now.tick % skCalendarTicksPerDay;
	u64 const start = job->shift.start.ticks;
	u64 const end = start + job->shift.length.ticks;
	bool const today = (
		work_shift_on_weekday(job->shift, calendar_weekday(day))
		&& time >= start
		&& time < end
	);
	bool const lastNight = (
		day > 0u
		&& end > skCalendarTicksPerDay
		&& work_shift_on_weekday(job->shift, calendar_weekday(day - 1u))
		&& time < end - skCalendarTicksPerDay
	);
	return today || lastNight;
}

// returns when the officer's shift ends, if it is on
static
auto impl_police_shift_end(
	entt::registry const & registry,
	entt::entity const officer,
	csim::CalendarTimestamp const now
) -> std::optional<csim::CalendarTimestamp>
{
	if (!csim::character_officer_on_shift(registry, officer, now)) {
		return std::nullopt;
	}
	auto const & job = registry.get<csim::CharacterComponentJob>(officer);
	u64 const time = now.tick % csim::skCalendarTicksPerDay;
	u64 const today = now.tick - time;
	u64 const start = job.shift.start.ticks;
	u64 const length = job.shift.length.ticks;
	u64 const from = (
		time >= start
		? today + start
		: today - csim::skCalendarTicksPerDay + start
	);
	return csim::CalendarTimestamp { from + length };
}

// keeps an officer with nothing to do at its desk until the shift ends
static
auto impl_police_desk_keep(
	csim::CharactersPoliceInfo const & info,
	entt::entity const officer
) -> void
{
	csim::CalendarTimestamp const now = info.timestamp;
	auto & agenda = info.registry.get<csim::CharacterComponentAgenda>(officer);
	if (agenda.agendaAtTimestamp(now)) { return; }
	std::optional<csim::CalendarTimestamp> const end = (
		impl_police_shift_end(info.registry, officer, now)
	);
	if (!end || *end <= now) { return; }
	agenda.clearCasual(now, *end);
	if (agenda.overlaps(now, *end)) { return; }
	(void)agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Work,
			.region = csim::police_station()->desks,
			.start = now,
			.end = *end,
		}
	);
}

// has the officer say something on the case, over the radio to its partner
static
auto impl_police_radio(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	std::string text
) -> void
{
	csim::police_case_note(
		policeCase,
		info.timestamp,
		officer,
		std::move(text)
	);
	if (policeCase.pair >= csim::police_pairs().size()) { return; }
	csim::CommsChannel const radio = csim::police_pairs()[policeCase.pair].radio;
	if (!csim::comms_channel_valid(radio)) { return; }
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Radio,
		.plan = {},
	};
	content.police = csim::CommunicationPolice {
		.kind = csim::CommunicationPoliceKind::Radio,
		.caseId = policeCase.id,
		.note = static_cast<u32>(policeCase.notes.size() - 1u),
	};
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = radio,
			.message = {
				.content = content,
				.sender = officer,
				.timestamp = info.timestamp,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = info.worker,
		}
	);
}

// sends the officer on foot to the region, for as long as it may take
static
auto impl_police_go(
	csim::CharactersPoliceInfo const & info,
	entt::entity const officer,
	csim::ZoneRegion const region
) -> void
{
	csim::CalendarTimestamp const now = info.timestamp;
	csim::CalendarTimestamp const end = now + skImplPoliceTravelMost;
	auto & agenda = info.registry.get<csim::CharacterComponentAgenda>(officer);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	bool const going = (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Investigate
		&& entry->region == region
		&& entry->end > now + csim::calendar_minutes(10u)
	);
	if (going) { return; }
	agenda.clear(now, end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Investigate,
			.region = region,
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
}

// stops whatever the officer was sent out for
static
auto impl_police_stop(
	csim::CharactersPoliceInfo const & info,
	entt::entity const officer
) -> void
{
	auto & agenda = info.registry.get<csim::CharacterComponentAgenda>(officer);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(info.timestamp)
	);
	if (entry && entry->purpose == csim::CharacterAgendaPurpose::Investigate) {
		agenda.endEntryInProgress(info.timestamp);
	}
}

// returns where the officer has to be for the lead
static
auto impl_police_lead_region(
	csim::PoliceLead const & lead
) -> std::optional<csim::ZoneRegion>
{
	csim::PoliceStationCreateInfo const * const station = csim::police_station();
	if (csim::police_lead_desk(lead.kind)) { return station->desks; }
	if (lead.kind == csim::PoliceLeadKind::Canvass) {
		return lead.site ? impl_police_site_region(*lead.site) : std::nullopt;
	}
	csim::PolicePerson const & person = (
		csim::police_people()[csim::police_person_resolve(lead.person)]
	);
	if (!person.home) { return std::nullopt; }
	return impl_police_site_region(*person.home);
}

// returns true if the officer is where it has to be in the region
static
auto impl_police_there(
	csim::CharactersPoliceInfo const & info,
	entt::entity const officer,
	csim::ZoneRegion const region
) -> bool
{
	return csim::zone_region_contains(
		region,
		impl_police_position(info.registry, officer)
	);
}

// -----------------------------------------------------------------------------
// -- interviews
// -----------------------------------------------------------------------------

// returns the person the report actor describes, or skPoliceNone
static
auto impl_police_person_of_actor(
	csim::PoliceCase const & policeCase,
	csim::MemoryReportActor const & actor,
	csim::CalendarTimestamp const now
) -> u32
{
	switch (actor.kind) {
		case csim::MemoryReportActorKind::Named:
			return csim::police_person_of_name(actor.name, now);
		case csim::MemoryReportActorKind::Looks:
			if (actor.looks.count() < 3u) { return csim::skPoliceNone; }
			return csim::police_person_described_in(
				policeCase,
				actor.looks,
				now
			);
		case csim::MemoryReportActorKind::Unknown:
		case csim::MemoryReportActorKind::Teller:
			break;
	}
	return csim::skPoliceNone;
}

// adds what to look into about someone just named or described
static
auto impl_police_person_leads(
	csim::PoliceCase & policeCase,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	if (index == csim::skPoliceNone) { return; }
	u32 const resolved = csim::police_person_resolve(index);
	csim::PolicePerson const & person = csim::police_people()[resolved];
	csim::PoliceLeadKind kind = csim::PoliceLeadKind::Visit;
	if (person.entity == entt::null) {
		kind = (
			person.name
			? csim::PoliceLeadKind::Records
			: csim::PoliceLeadKind::Looks
		);
	}
	csim::police_case_lead_add(
		policeCase,
		csim::PoliceLead { .kind = kind, .person = resolved, .added = now }
	);
}

// returns true if the person is suspected at all
static
auto impl_police_suspected(
	csim::PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	u32 const resolved = csim::police_person_resolve(person);
	return std::ranges::contains(
		policeCase.suspects,
		resolved,
		&csim::PoliceSuspect::person
	);
}

// returns true if the person was already asked where it was
static
auto impl_police_alibi_asked(
	csim::PoliceCase const & policeCase,
	u32 const person
) -> bool
{
	u32 const resolved = csim::police_person_resolve(person);
	return std::ranges::any_of(
		policeCase.statements,
		[&](csim::PoliceStatement const & statement) {
			bool const own = (
				statement.subject != csim::skPoliceNone
				&& csim::police_person_resolve(statement.subject) == resolved
			);
			return own && (
				statement.kind == csim::PoliceStatementKind::Alibi
				|| (
					statement.kind == csim::PoliceStatementKind::Refused
					&& statement.source == statement.subject
				)
			);
		}
	);
}

// returns a question from the officer to the person
static
auto impl_police_question(
	entt::entity const officer,
	entt::entity const person,
	csim::MemoryTopic const topic,
	csim::PoliceCase const & policeCase
) -> csim::ConversationQuestion
{
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Question,
		.plan = {},
	};
	content.question.topic = topic;
	content.report.action = policeCase.action;
	content.report.actorCount = 1u;
	content.report.site = policeCase.site;
	content.report.timestamp = policeCase.happened;
	return csim::ConversationQuestion {
		.asker = officer,
		.asked = person,
		.content = content,
	};
}

// asks the person where it was at the time
static
auto impl_police_ask_alibi(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	entt::entity const entity,
	u32 const person
) -> void
{
	csim::CommunicationContent const answer = csim::character_question_answer(
		info.registry,
		impl_police_question(
			officer,
			entity,
			csim::MemoryTopic::Whereabouts,
			policeCase
		)
	);
	bool const told = (
		answer.question.answer == csim::CommunicationAnswer::Told
		&& answer.report.site
	);
	std::string const name = csim::police_person_text(person);
	if (!told) {
		(void)csim::police_case_statement_add(
			policeCase,
			csim::PoliceStatement {
				.kind = csim::PoliceStatementKind::Refused,
				.source = person,
				.subject = person,
				.site = std::nullopt,
				.at = policeCase.happened,
				.taken = info.timestamp,
				.credibility = 100u,
				.officer = officer,
			},
			csim::PoliceLinkReason::About,
			skImplPoliceAlibiRefused
		);
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format("{} won't say where they were", name)
		);
		return;
	}
	bool const there = *answer.report.site == policeCase.site;
	(void)csim::police_case_statement_add(
		policeCase,
		csim::PoliceStatement {
			.kind = csim::PoliceStatementKind::Alibi,
			.source = person,
			.subject = person,
			.site = answer.report.site,
			.at = policeCase.happened,
			.taken = info.timestamp,
			.credibility = 100u,
			.officer = officer,
		},
		csim::PoliceLinkReason::About,
		there ? skImplPoliceAtScene : 0
	);
	csim::police_case_lead_add(
		policeCase,
		csim::PoliceLead {
			.kind = csim::PoliceLeadKind::Alibi,
			.person = person,
			.added = info.timestamp,
		}
	);
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{} says they were at {}",
			name,
			csim::world_site_name(*answer.report.site)
		)
	);
}

// asks the person where someone else was at the time
static
auto impl_police_ask_about(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	entt::entity const entity,
	u32 const person,
	u32 const subject
) -> void
{
	csim::PolicePerson const & about = (
		csim::police_people()[csim::police_person_resolve(subject)]
	);
	if (!about.name) { return; }
	csim::ConversationQuestion question = impl_police_question(
		officer,
		entity,
		csim::MemoryTopic::Whereabouts,
		policeCase
	);
	question.content.report.actors[0] = csim::MemoryReportActor {
		.kind = csim::MemoryReportActorKind::Named,
		.name = *about.name,
		.looks = {},
	};
	csim::CommunicationContent const answer = (
		csim::character_question_answer(info.registry, question)
	);
	bool const told = (
		answer.question.answer == csim::CommunicationAnswer::Told
		&& answer.report.site
	);
	if (!told) {
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format(
				"{} doesn't know where {} was",
				csim::police_person_text(person),
				csim::police_person_text(subject)
			)
		);
		return;
	}
	(void)csim::police_case_statement_add(
		policeCase,
		csim::PoliceStatement {
			.kind = csim::PoliceStatementKind::Whereabouts,
			.source = person,
			.subject = subject,
			.site = answer.report.site,
			.at = answer.report.timestamp,
			.taken = info.timestamp,
			.credibility = 70u,
			.officer = officer,
		},
		csim::PoliceLinkReason::About,
		0
	);
	csim::police_case_lead_add(
		policeCase,
		csim::PoliceLead {
			.kind = csim::PoliceLeadKind::Alibi,
			.person = subject,
			.added = info.timestamp,
		}
	);
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{} says {} was at {}",
			csim::police_person_text(person),
			csim::police_person_text(subject),
			csim::world_site_name(*answer.report.site)
		)
	);
}

// asks the person for its id, returns the person as the police know them and
//   whether it answers anything at all
static
auto impl_police_identify(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	entt::entity const entity,
	bool const forced
) -> std::pair<u32, bool>
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	std::optional<csim::WorldSite> const home = (
		impl_police_home(registry, entity)
	);
	bool const lives = home && *home == policeCase.site;
	bool const willing = (
		forced
		|| lives
		|| csim::character_inclination(registry, entity) < skImplPoliceCompliant
	);
	csim::CharacterTraits const looks = (
		registry.get<csim::CharacterComponentAppearance>(entity).value.traits
	);

	// -- turned away, which is noted along with its looks
	if (!willing) {
		u32 const person = csim::police_person_described(looks, now);
		(void)csim::police_case_statement_add(
			policeCase,
			csim::PoliceStatement {
				.kind = csim::PoliceStatementKind::IdRefused,
				.source = csim::skPoliceNone,
				.subject = person,
				.site = std::nullopt,
				.at = now,
				.taken = now,
				.credibility = 100u,
				.officer = officer,
			},
			csim::PoliceLinkReason::About,
			skImplPoliceIdRefused
		);
		csim::police_case_lead_add(
			policeCase,
			csim::PoliceLead {
				.kind = csim::PoliceLeadKind::Looks,
				.person = person,
				.added = now,
			}
		);
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format("{} won't show id", csim::police_person_text(person))
		);
		return { person, false };
	}

	// -- or known for certain from now on
	u32 const person = csim::police_person_of_entity(
		entity,
		impl_police_name(registry, entity),
		now
	);
	csim::PolicePerson & known = csim::police_person_mut(person);
	known.looks = looks;
	if (home) { known.home = home; }
	(void)csim::police_case_statement_add(
		policeCase,
		csim::PoliceStatement {
			.kind = csim::PoliceStatementKind::IdChecked,
			.source = csim::skPoliceNone,
			.subject = person,
			.site = home,
			.at = now,
			.taken = now,
			.credibility = 100u,
			.officer = officer,
		},
		csim::PoliceLinkReason::About,
		0
	);
	if (lives) {
		csim::police_case_link_add(
			policeCase,
			csim::PoliceLink {
				.reason = csim::PoliceLinkReason::LivesAt,
				.from = { csim::PoliceNodeKind::Person, person },
				.to = { csim::PoliceNodeKind::Place, policeCase.site.id },
				.weight = 0,
			}
		);
	}
	return { person, true };
}

// talks to the person about the case, after asking for its id
static
auto impl_police_interview(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	entt::entity const entity
) -> u32
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	auto & component = registry.get<csim::CharacterComponentOfficer>(officer);
	if (component.talkedCase != policeCase.id) {
		component.talkedCase = policeCase.id;
		component.talkedTo.clear();
	}
	component.talkedTo.emplace_back(entity);
	auto const [person, willing] = (
		impl_police_identify(info, policeCase, officer, entity, false)
	);
	if (!willing) { return person; }

	// -- what it saw
	csim::CommunicationContent const answer = csim::character_crime_answer(
		registry,
		impl_police_question(
			officer,
			entity,
			csim::MemoryTopic::Prowler,
			policeCase
		)
	);
	std::string const name = csim::police_person_text(person);
	bool const told = answer.question.answer == csim::CommunicationAnswer::Told;
	u32 const subject = (
		told
		? impl_police_person_of_actor(policeCase, answer.report.actors[0], now)
		: csim::skPoliceNone
	);
	bool const self = (
		subject != csim::skPoliceNone
		&& csim::police_person_resolve(subject) == person
	);
	if (subject != csim::skPoliceNone && !self) {
		bool const inside = (
			answer.report.confidence >= 100u
			&& impl_police_private(policeCase.site)
		);
		(void)csim::police_case_statement_add(
			policeCase,
			csim::PoliceStatement {
				.kind = (
					inside
					? csim::PoliceStatementKind::SeenInside
					: csim::PoliceStatementKind::SeenNear
				),
				.source = person,
				.subject = subject,
				.site = policeCase.site,
				.at = answer.report.timestamp,
				.taken = now,
				.credibility = 75u,
				.officer = officer,
			},
			csim::PoliceLinkReason::About,
			inside ? skImplPoliceSeenInside : skImplPoliceSeenNear
		);
		impl_police_person_leads(policeCase, subject, now);
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format(
				"{} saw {} {}",
				name,
				csim::police_person_text(subject),
				inside ? "inside" : "hanging about"
			)
		);
	} else {
		(void)csim::police_case_statement_add(
			policeCase,
			csim::PoliceStatement {
				.kind = csim::PoliceStatementKind::NothingSeen,
				.source = person,
				.subject = csim::skPoliceNone,
				.site = policeCase.site,
				.at = policeCase.happened,
				.taken = now,
				.credibility = 100u,
				.officer = officer,
			},
			csim::PoliceLinkReason::About,
			0
		);
	}

	// -- and where it was, if it is suspected
	csim::police_case_suspects_update(policeCase);
	bool const suspect = (
		impl_police_suspected(policeCase, person)
		&& !impl_police_alibi_asked(policeCase, person)
	);
	if (suspect) {
		impl_police_ask_alibi(info, policeCase, officer, entity, person);
	}
	return person;
}

// holds whoever is seen running from the scene
static
auto impl_police_arrest(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	entt::entity const entity
) -> void
{
	csim::CalendarTimestamp const now = info.timestamp;
	bool const held = std::ranges::any_of(
		csim::police_custody(),
		[&](csim::PoliceCustody const & custody) {
			return custody.entity == entity;
		}
	);
	if (held) { return; }
	auto const [person, willing] = (
		impl_police_identify(info, policeCase, officer, entity, true)
	);
	(void)willing;
	(void)csim::police_case_statement_add(
		policeCase,
		csim::PoliceStatement {
			.kind = csim::PoliceStatementKind::Arrested,
			.source = csim::skPoliceNone,
			.subject = person,
			.site = policeCase.site,
			.at = now,
			.taken = now,
			.credibility = 100u,
			.officer = officer,
		},
		csim::PoliceLinkReason::About,
		skImplPoliceArrested
	);
	csim::police_custody_mut().emplace_back(
		csim::PoliceCustody {
			.entity = entity,
			.caseId = policeCase.id,
			.until = std::nullopt,
			.since = now,
			.held = false,
		}
	);
	csim::police_tally_mut().arrests += 1u;
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"caught {} running from the scene",
			csim::police_person_text(person)
		)
	);
}

// returns the next person around the scene to talk to, or entt::null
static
auto impl_police_canvass_pick(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase const & policeCase,
	entt::entity const officer
) -> entt::entity
{
	entt::registry const & registry = info.registry;
	csim::ZonePosition const at = impl_police_position(registry, officer);
	auto const & component = (
		registry.get<csim::CharacterComponentOfficer>(officer)
	);
	entt::entity best = entt::null;
	i32 nearest = INT32_MAX;
	auto const view = registry.view<
		csim::CharacterComponentPosition,
		csim::CharacterComponentMemory
	>();
	for (entt::entity const other : view) {
		if (other == officer) { continue; }
		if (registry.all_of<csim::CharacterComponentOfficer>(other)) { continue; }
		if (impl_police_jailed(registry, other)) { continue; }
		bool const talked = (
			component.talkedCase == policeCase.id
			&& std::ranges::contains(component.talkedTo, other)
		);
		if (talked || !csim::crime_awake(registry, other)) { continue; }
		csim::ZonePosition const position = impl_police_position(registry, other);
		bool const inside = csim::world_site_contains(policeCase.site, position);
		std::optional<i32> const distance = impl_police_distance(at, position);
		bool const near = (
			distance
			&& *distance <= skImplPoliceCanvassRange
			&& csim::crime_sees(registry, officer, other)
		);
		if (!inside && !near) { continue; }
		i32 const far = distance.value_or(INT32_MAX - 1);
		if (far < nearest) {
			nearest = far;
			best = other;
		}
	}
	return best;
}

// returns anyone in sight running away, or entt::null
static
auto impl_police_runner(
	csim::CharactersPoliceInfo const & info,
	entt::entity const officer
) -> entt::entity
{
	entt::registry const & registry = info.registry;
	csim::ZonePosition const at = impl_police_position(registry, officer);
	auto const & perception = (
		registry.get<csim::CharacterComponentPerception>(officer)
	);
	(void)perception;
	auto const & memory = registry.get<csim::CharacterComponentMemory>(officer);
	for (csim::MemoryInView const & seen : memory.inView()) {
		if (!registry.valid(seen.entity)) { continue; }
		if (registry.all_of<csim::CharacterComponentOfficer>(seen.entity)) {
			continue;
		}
		std::optional<i32> const distance = impl_police_distance(
			at,
			impl_police_position(registry, seen.entity)
		);
		if (!distance || *distance > skImplPoliceCanvassRange) { continue; }
		csim::CharacterDemeanour const demeanour = (
			csim::character_demeanour(registry, seen.entity)
		);
		if (demeanour.kind == csim::CharacterDemeanourKind::Fleeing) {
			return seen.entity;
		}
	}
	return entt::null;
}

// -----------------------------------------------------------------------------
// -- desk work
// -----------------------------------------------------------------------------

// looks up who lives at the scene
static
auto impl_police_desk_residents(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer
) -> void
{
	entt::registry const & registry = info.registry;
	u32 count = 0u;
	for (csim::Household const household : csim::households()) {
		if (csim::household_home(household) != policeCase.site) { continue; }
		for (entt::entity const member : csim::household_members(household)) {
			u32 const person = csim::police_person_of_entity(
				member,
				impl_police_name(registry, member),
				info.timestamp
			);
			csim::police_person_mut(person).home = policeCase.site;
			csim::police_case_link_add(
				policeCase,
				csim::PoliceLink {
					.reason = csim::PoliceLinkReason::LivesAt,
					.from = { csim::PoliceNodeKind::Person, person },
					.to = { csim::PoliceNodeKind::Place, policeCase.site.id },
					.weight = 0,
				}
			);
			count += 1u;
		}
	}

	// -- or works there
	std::optional<csim::Workplace> const workplace = (
		csim::workplace_of_site(policeCase.site)
	);
	u32 staff = 0u;
	if (workplace) {
		for (entt::entity const worker : csim::workplace_workers(*workplace)) {
			u32 const person = csim::police_person_of_entity(
				worker,
				impl_police_name(registry, worker),
				info.timestamp
			);
			csim::police_case_link_add(
				policeCase,
				csim::PoliceLink {
					.reason = csim::PoliceLinkReason::WorksAt,
					.from = { csim::PoliceNodeKind::Person, person },
					.to = { csim::PoliceNodeKind::Place, policeCase.site.id },
					.weight = 0,
				}
			);
			staff += 1u;
		}
	}
	impl_police_radio(
		info,
		policeCase,
		officer,
		(
			workplace
			? std::format("records show {} working at the scene", staff)
			: std::format("records show {} living at the scene", count)
		)
	);
}

// looks up who has the name, and where they live
static
auto impl_police_desk_records(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	u32 const index
) -> void
{
	entt::registry const & registry = info.registry;
	u32 const resolved = csim::police_person_resolve(index);
	csim::PolicePerson const person = csim::police_people()[resolved];
	if (person.entity != entt::null || !person.name) {
		impl_police_person_leads(policeCase, resolved, info.timestamp);
		return;
	}
	entt::entity found = entt::null;
	for (
		auto const [entity, name]
		: registry.view<csim::CharacterComponentName>().each()
	) {
		if (name.value == *person.name) {
			found = entity;
			break;
		}
	}
	if (found == entt::null) {
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format(
				"nobody on record called {}",
				csim::police_person_text(resolved)
			)
		);
		return;
	}
	csim::PolicePerson & known = csim::police_person_mut(resolved);
	known.entity = found;
	known.home = impl_police_home(registry, found);
	(void)csim::police_case_statement_add(
		policeCase,
		csim::PoliceStatement {
			.kind = csim::PoliceStatementKind::Records,
			.source = csim::skPoliceNone,
			.subject = resolved,
			.site = known.home,
			.at = info.timestamp,
			.taken = info.timestamp,
			.credibility = 100u,
			.officer = officer,
		},
		csim::PoliceLinkReason::About,
		0
	);
	csim::police_case_lead_add(
		policeCase,
		csim::PoliceLead {
			.kind = csim::PoliceLeadKind::Visit,
			.person = resolved,
			.added = info.timestamp,
		}
	);
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{} lives at {}, go talk to them",
			csim::police_person_text(resolved),
			known.home ? csim::world_site_name(*known.home) : "no fixed address"
		)
	);
}

// returns how much the case holds against the person as it is
static
auto impl_police_score(
	csim::PoliceCase const & policeCase,
	u32 const person
) -> i32
{
	u32 const resolved = csim::police_person_resolve(person);
	auto const it = std::ranges::find(
		policeCase.suspects,
		resolved,
		&csim::PoliceSuspect::person
	);
	return it == policeCase.suspects.end() ? 0 : it->score;
}

// finds who among those already known fits the description
// returns false when nobody does yet, to try again later
static
auto impl_police_desk_looks(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	u32 const index
) -> bool
{
	u32 const resolved = csim::police_person_resolve(index);
	csim::PolicePerson const person = csim::police_people()[resolved];
	if (person.entity != entt::null) { return true; }
	std::vector<u32> fitting = (
		csim::police_people_fitting(person.looks, resolved)
	);

	// -- and whoever any officer knows by name who looks like that
	for (csim::PolicePair const & pair : csim::police_pairs()) {
		for (entt::entity const each : { pair.field, pair.desk }) {
			if (!info.registry.valid(each)) { continue; }
			auto const & memory = (
				info.registry.get<csim::CharacterComponentMemory>(each)
			);
			for (csim::MemoryPersona const known : memory.personas().personas()) {
				csim::MemoryPersonaData const & data = (
					memory.personas().data(known)
				);
				csim::CharacterTraits const & traits = data.appearance.traits;
				bool const fits = (
					data.name
					&& data.believed != entt::null
					&& info.registry.valid(data.believed)
					&& !info.registry.all_of<csim::CharacterComponentOfficer>(
						data.believed
					)
					&& traits.shared(person.looks) >= 3u
					&& traits.agrees(person.looks)
				);
				if (!fits) { continue; }
				u32 const other = csim::police_person_of_entity(
					data.believed,
					*data.name,
					info.timestamp
				);
				csim::PolicePerson & noted = csim::police_person_mut(other);
				noted.looks.learn(traits);
				if (!noted.home) {
					noted.home = impl_police_home(info.registry, data.believed);
				}
				if (other != resolved && !std::ranges::contains(fitting, other)) {
					fitting.emplace_back(other);
				}
			}
		}
	}
	std::erase_if(
		fitting,
		[&](u32 const other) {
			std::optional<csim::WorldSite> const home = (
				csim::police_people()[other].home
			);
			return home && *home == policeCase.site;
		}
	);
	std::string const name = csim::police_person_text(resolved);
	bool const first = std::ranges::none_of(
		policeCase.leadsDone,
		[&](csim::PoliceLead const & lead) {
			return (
				lead.kind == csim::PoliceLeadKind::Looks
				&& csim::police_person_resolve(lead.person) == resolved
				&& lead.tries > 0u
			);
		}
	);
	if (fitting.empty() || fitting.size() > skImplPoliceLooksMost) {
		if (!first) { return false; }
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format(
				"the description of {} fits {} on file",
				name,
				fitting.empty() ? "nobody" : "too many"
			)
		);
		return false;
	}

	// -- them for sure, if only one does
	csim::police_case_suspects_update(policeCase);
	i32 const score = impl_police_score(policeCase, resolved);
	if (fitting.size() == 1u) {
		csim::police_case_link_add(
			policeCase,
			csim::PoliceLink {
				.reason = csim::PoliceLinkReason::LooksMatch,
				.from = { csim::PoliceNodeKind::Person, resolved },
				.to = { csim::PoliceNodeKind::Person, fitting[0] },
				.weight = 0,
			}
		);
		csim::police_person_merge(fitting[0], resolved);
		impl_police_person_leads(policeCase, fitting[0], info.timestamp);
		impl_police_radio(
			info,
			policeCase,
			officer,
			std::format(
				"{} matches the description of {}",
				csim::police_person_text(fitting[0]),
				name
			)
		);
		return true;
	}

	// -- or could be any of a few
	for (u32 const other : fitting) {
		csim::police_case_link_add(
			policeCase,
			csim::PoliceLink {
				.reason = csim::PoliceLinkReason::LooksLike,
				.from = { csim::PoliceNodeKind::Person, resolved },
				.to = { csim::PoliceNodeKind::Person, other },
				.weight = score / static_cast<i32>(fitting.size()),
			}
		);
		impl_police_person_leads(policeCase, other, info.timestamp);
	}
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{} people on file fit the description of {}",
			fitting.size(),
			name
		)
	);
	return true;
}

// weighs where the person says it was against what others say
static
auto impl_police_desk_alibi(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	u32 const index
) -> void
{
	u32 const resolved = csim::police_person_resolve(index);
	std::vector<csim::PoliceStatement> const & statements = (
		policeCase.statements
	);
	auto const about = [&](csim::PoliceStatement const & statement) {
		return (
			statement.subject != csim::skPoliceNone
			&& csim::police_person_resolve(statement.subject) == resolved
		);
	};
	auto const near = [](
		csim::CalendarTimestamp const a,
		csim::CalendarTimestamp const b
	) {
		return (a > b ? a - b : b - a) <= skImplPoliceAlibiWindow;
	};
	std::string const name = csim::police_person_text(resolved);
	u32 contradicted = 0u;
	u32 corroborated = 0u;
	for (u32 alibi = 0u; alibi < statements.size(); ++alibi) {
		csim::PoliceStatement const & claim = statements[alibi];
		bool const own = (
			claim.kind == csim::PoliceStatementKind::Alibi
			&& about(claim)
			&& claim.site
		);
		if (!own) { continue; }
		for (u32 other = 0u; other < statements.size(); ++other) {
			csim::PoliceStatement const & said = statements[other];
			if (other == alibi || !about(said) || !said.site) { continue; }
			if (said.source == claim.source) { continue; }
			bool const places = (
				said.kind == csim::PoliceStatementKind::SeenInside
				|| said.kind == csim::PoliceStatementKind::SeenNear
				|| said.kind == csim::PoliceStatementKind::Whereabouts
				|| said.kind == csim::PoliceStatementKind::Arrested
			);
			if (!places || !near(said.at, claim.at)) { continue; }
			bool const agrees = *said.site == *claim.site;
			csim::police_case_link_add(
				policeCase,
				csim::PoliceLink {
					.reason = (
						agrees
						? csim::PoliceLinkReason::Corroborates
						: csim::PoliceLinkReason::Contradicts
					),
					.from = { csim::PoliceNodeKind::Statement, other },
					.to = { csim::PoliceNodeKind::Person, resolved },
					.weight = (
						agrees ? skImplPoliceCorroborated : skImplPoliceContradicted
					),
				}
			);
			(agrees ? corroborated : contradicted) += 1u;
		}

		// -- someone to ask who would know, if it was at someone's home
		for (csim::Household const household : csim::households()) {
			if (csim::household_home(household) != *claim.site) { continue; }
			for (entt::entity const member : csim::household_members(household)) {
				u32 const resident = csim::police_person_of_entity(
					member,
					impl_police_name(info.registry, member),
					info.timestamp
				);
				csim::police_person_mut(resident).home = claim.site;
				if (csim::police_person_resolve(resident) == resolved) { continue; }
				csim::police_case_lead_add(
					policeCase,
					csim::PoliceLead {
						.kind = csim::PoliceLeadKind::AskAbout,
						.person = resident,
						.subject = resolved,
						.added = info.timestamp,
					}
				);
				break;
			}
		}
	}
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{}'s alibi: {} against it, {} for it",
			name,
			contradicted,
			corroborated
		)
	);
}

// looks for the person in other cases
static
auto impl_police_desk_other_cases(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	u32 const index
) -> void
{
	u32 const resolved = csim::police_person_resolve(index);
	u32 found = 0u;
	for (csim::PoliceCase const & other : csim::police_cases()) {
		if (other.id == policeCase.id) { continue; }
		bool const suspected = std::ranges::any_of(
			other.suspects,
			[&](csim::PoliceSuspect const & suspect) {
				return csim::police_person_resolve(suspect.person) == resolved;
			}
		);
		bool const convicted = (
			other.status == csim::PoliceCaseStatus::Guilty
			&& other.accused != csim::skPoliceNone
			&& csim::police_person_resolve(other.accused) == resolved
		);
		if (!suspected && !convicted) { continue; }
		csim::police_case_link_add(
			policeCase,
			csim::PoliceLink {
				.reason = csim::PoliceLinkReason::OtherCase,
				.from = { csim::PoliceNodeKind::Place, other.site.id },
				.to = { csim::PoliceNodeKind::Person, resolved },
				.weight = (
					convicted ? skImplPoliceOtherCase * 2 : skImplPoliceOtherCase
				),
			}
		);
		found += 1u;
	}
	impl_police_radio(
		info,
		policeCase,
		officer,
		std::format(
			"{} comes up in {} other cases",
			csim::police_person_text(resolved),
			found
		)
	);
}

// finishes desk work on the lead
// returns false when it is to be tried again later
static
auto impl_police_desk_resolve(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer,
	csim::PoliceLead const & lead
) -> bool
{
	switch (lead.kind) {
		case csim::PoliceLeadKind::Residents:
			impl_police_desk_residents(info, policeCase, officer);
			return true;
		case csim::PoliceLeadKind::Records:
			impl_police_desk_records(info, policeCase, officer, lead.person);
			return true;
		case csim::PoliceLeadKind::Looks:
			return impl_police_desk_looks(info, policeCase, officer, lead.person);
		case csim::PoliceLeadKind::Alibi:
			impl_police_desk_alibi(info, policeCase, officer, lead.person);
			return true;
		case csim::PoliceLeadKind::OtherCases:
			impl_police_desk_other_cases(info, policeCase, officer, lead.person);
			return true;
		case csim::PoliceLeadKind::Canvass:
		case csim::PoliceLeadKind::Visit:
		case csim::PoliceLeadKind::AskAbout:
		case csim::PoliceLeadKind::Count:
			break;
	}
	return true;
}

// -----------------------------------------------------------------------------
// -- officer work
// -----------------------------------------------------------------------------

// puts the lead back to try later, unless it was tried enough
static
auto impl_police_lead_retry(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	csim::PoliceLead lead
) -> void
{
	lead.tries += 1u;
	if (lead.tries >= skImplPoliceTries) { return; }
	lead.added = info.timestamp + skImplPoliceRetry;
	policeCase.leads.emplace_back(lead);
}

// gives the officer the next lead it can work, if any
static
auto impl_police_lead_take(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer
) -> bool
{
	auto & component = (
		info.registry.get<csim::CharacterComponentOfficer>(officer)
	);
	auto const it = std::ranges::find_if(
		policeCase.leads,
		[&](csim::PoliceLead const & lead) {
			return (
				lead.added <= info.timestamp
				&& csim::police_lead_desk(lead.kind) == component.desk
				&& impl_police_lead_region(lead)
			);
		}
	);
	if (it == policeCase.leads.end()) { return false; }
	component.lead = *it;
	policeCase.leadsDone.emplace_back(*it);
	policeCase.leads.erase(it);
	component.headed = impl_police_lead_region(*component.lead);
	component.stage = csim::PoliceOfficerStage::Going;
	component.since = info.timestamp;
	return true;
}

// returns the character held to be the person, or entt::null
static
auto impl_police_entity(u32 const person) -> entt::entity
{
	if (person == csim::skPoliceNone) { return entt::null; }
	return csim::police_people()[csim::police_person_resolve(person)].entity;
}

// works the lead once the officer is there
// returns true once it is done with it
static
auto impl_police_lead_work(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer
) -> bool
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	auto & component = registry.get<csim::CharacterComponentOfficer>(officer);
	csim::PoliceLead const lead = *component.lead;
	switch (lead.kind) {
		// -- talks to whoever is around, one at a time, and holds anyone
		//   running away from something just called in
		case csim::PoliceLeadKind::Canvass: {
			bool const fresh = (
				policeCase.live
				&& now - policeCase.happened <= csim::calendar_hours(1u)
			);
			if (fresh) {
				entt::entity const runner = impl_police_runner(info, officer);
				if (runner != entt::null) {
					impl_police_arrest(info, policeCase, officer, runner);
				}
			}
			if ((now - component.since).ticks % skImplPoliceTalkTicks == 0u) {
				entt::entity const other = (
					impl_police_canvass_pick(info, policeCase, officer)
				);
				if (other != entt::null) {
					(void)impl_police_interview(info, policeCase, officer, other);
				}
			}
			return now >= component.busyUntil;
		}

		// -- knocks, and talks to them once they are in
		case csim::PoliceLeadKind::Visit:
		case csim::PoliceLeadKind::AskAbout: {
			entt::entity const entity = impl_police_entity(lead.person);
			csim::PolicePerson const & visited = (
				csim::police_people()[csim::police_person_resolve(lead.person)]
			);
			// anyone at home answers the door, even if woken by it
			bool const valid = (
				entity != entt::null
				&& registry.valid(entity)
				&& !impl_police_jailed(registry, entity)
			);
			bool const home = (
				valid
				&& visited.home
				&& csim::world_site_contains(
					*visited.home,
					impl_police_position(registry, entity)
				)
			);
			bool const near = (
				valid
				&& csim::crime_awake(registry, entity)
				&& impl_police_distance(
					impl_police_position(registry, officer),
					impl_police_position(registry, entity)
				).value_or(INT32_MAX) <= 3
			);
			bool const in = home || near;
			if (!in) {
				if (now < component.busyUntil) { return false; }
				impl_police_radio(
					info,
					policeCase,
					officer,
					std::format(
						"nobody answers for {}",
						csim::police_person_text(lead.person)
					)
				);
				impl_police_lead_retry(info, policeCase, lead);
				component.lead.reset();
				return true;
			}
			if (lead.kind == csim::PoliceLeadKind::Visit) {
				(void)impl_police_interview(info, policeCase, officer, entity);
			} else {
				impl_police_ask_about(
					info,
					policeCase,
					officer,
					entity,
					lead.person,
					lead.subject
				);
			}
			return true;
		}

		// -- desk work, done once the time is up
		case csim::PoliceLeadKind::Residents:
		case csim::PoliceLeadKind::Records:
		case csim::PoliceLeadKind::Looks:
		case csim::PoliceLeadKind::Alibi:
		case csim::PoliceLeadKind::OtherCases: {
			if (now < component.busyUntil) { return false; }
			bool const done = (
				impl_police_desk_resolve(info, policeCase, officer, lead)
			);
			if (!done) {
				impl_police_lead_retry(info, policeCase, lead);
				component.lead.reset();
			}
			return true;
		}
		case csim::PoliceLeadKind::Count: break;
	}
	return true;
}

// returns how long the lead is worked for at the most, once there
static
auto impl_police_lead_length(
	csim::PoliceLeadKind const kind
) -> csim::CalendarDuration
{
	switch (kind) {
		case csim::PoliceLeadKind::Canvass: return skImplPoliceCanvass;
		case csim::PoliceLeadKind::Visit:
		case csim::PoliceLeadKind::AskAbout:
			return skImplPoliceDoorPatience;
		case csim::PoliceLeadKind::Residents:
		case csim::PoliceLeadKind::Records:
		case csim::PoliceLeadKind::Looks:
		case csim::PoliceLeadKind::Alibi:
		case csim::PoliceLeadKind::OtherCases:
		case csim::PoliceLeadKind::Count:
			break;
	}
	return skImplPoliceDeskWork;
}

// moves the officer through its work on the case
static
auto impl_police_officer_update(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	entt::entity const officer
) -> void
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	csim::PoliceStationCreateInfo const & station = *csim::police_station();
	auto & component = registry.get<csim::CharacterComponentOfficer>(officer);
	using Stage = csim::PoliceOfficerStage;

	// -- something new to do, when free
	bool const free = (
		component.stage == Stage::Station || component.stage == Stage::Returning
	);
	if (free && !impl_police_lead_take(info, policeCase, officer)) {
		if (component.stage == Stage::Returning) {
			impl_police_go(info, officer, station.desks);
			if (impl_police_there(info, officer, station.desks)) {
				impl_police_stop(info, officer);
				component.stage = Stage::Station;
			}
		}
		return;
	}

	// -- on the way
	if (component.stage == Stage::Going) {
		csim::ZoneRegion const region = *component.headed;
		if (!impl_police_there(info, officer, region)) {
			if (now - component.since >= skImplPoliceTravelMost) {
				impl_police_lead_retry(info, policeCase, *component.lead);
				component.lead.reset();
				component.stage = Stage::Returning;
				return;
			}
			impl_police_go(info, officer, region);

			// -- anyone running, on the way to something just called in
			bool const live = (
				policeCase.live
				&& component.lead->kind == csim::PoliceLeadKind::Canvass
				&& now - policeCase.happened <= csim::calendar_hours(1u)
			);
			if (live) {
				entt::entity const runner = impl_police_runner(info, officer);
				if (runner != entt::null) {
					impl_police_arrest(info, policeCase, officer, runner);
				}
			}
			return;
		}
		component.stage = Stage::Working;
		component.since = now;
		component.busyUntil = now + impl_police_lead_length(component.lead->kind);
	}

	// -- there, until done
	if (component.stage != Stage::Working) { return; }
	impl_police_go(info, officer, *component.headed);
	if (!impl_police_lead_work(info, policeCase, officer)) { return; }
	component.lead.reset();
	component.stage = component.desk ? Stage::Station : Stage::Returning;
	if (
		!component.desk
		|| impl_police_there(info, officer, station.desks)
	) {
		return;
	}
	component.stage = Stage::Returning;
	impl_police_radio(info, policeCase, officer, "heading back to the station");
}

// takes the officer off whatever it was doing
static
auto impl_police_officer_release(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase * const policeCase,
	entt::entity const officer,
	csim::PoliceOfficerStage const stage
) -> void
{
	auto & component = (
		info.registry.get<csim::CharacterComponentOfficer>(officer)
	);
	if (component.lead && policeCase) {
		policeCase->leads.emplace_back(*component.lead);
	}
	component.lead.reset();
	if (stage == csim::PoliceOfficerStage::Off) {
		impl_police_stop(info, officer);
	}
	component.stage = stage;
}

// gives the pair the case, sending both out to the scene
static
auto impl_police_assign(
	csim::CharactersPoliceInfo const & info,
	u32 const pairIndex,
	csim::PoliceCase & policeCase
) -> void
{
	csim::PolicePair & pair = csim::police_pair_mut(pairIndex);
	pair.caseId = policeCase.id;
	policeCase.pair = pairIndex;
	policeCase.status = csim::PoliceCaseStatus::Active;

	// -- both look around the scene at first, if it wasn't yet
	auto const canvass = std::ranges::find(
		policeCase.leads,
		csim::PoliceLeadKind::Canvass,
		&csim::PoliceLead::kind
	);
	if (canvass != policeCase.leads.end()) {
		csim::PoliceLead const lead = *canvass;
		policeCase.leads.erase(canvass);
		policeCase.leadsDone.emplace_back(lead);
		for (entt::entity const officer : { pair.field, pair.desk }) {
			auto & component = (
				info.registry.get<csim::CharacterComponentOfficer>(officer)
			);
			component.lead = lead;
			component.headed = impl_police_lead_region(lead);
			component.stage = csim::PoliceOfficerStage::Going;
			component.since = info.timestamp;
			if (!component.headed) {
				component.lead.reset();
				component.stage = csim::PoliceOfficerStage::Returning;
			}
		}
	}
	impl_police_radio(
		info,
		policeCase,
		pair.field,
		std::format(
			"taking the {} at {}",
			policeCase.live ? "call" : "report",
			csim::world_site_name(policeCase.site)
		)
	);
}

// puts the case back in the queue, taken off its pair
static
auto impl_police_unassign(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase,
	csim::PoliceOfficerStage const stage
) -> void
{
	if (policeCase.pair >= csim::police_pairs().size()) { return; }
	csim::PolicePair & pair = csim::police_pair_mut(policeCase.pair);
	for (entt::entity const officer : { pair.field, pair.desk }) {
		impl_police_officer_release(info, &policeCase, officer, stage);
	}
	pair.caseId = csim::skPoliceNone;
	policeCase.pair = csim::skPoliceNone;
	if (policeCase.status == csim::PoliceCaseStatus::Active) {
		policeCase.status = csim::PoliceCaseStatus::Queued;
	}
}

// returns true if the pair is on shift
static
auto impl_police_pair_on(
	csim::CharactersPoliceInfo const & info,
	csim::PolicePair const & pair
) -> bool
{
	return (
		info.registry.valid(pair.field)
		&& info.registry.valid(pair.desk)
		&& csim::character_officer_on_shift(
			info.registry,
			pair.field,
			info.timestamp
		)
		&& !impl_police_jailed(info.registry, pair.field)
		&& !impl_police_jailed(info.registry, pair.desk)
	);
}

// hands queued cases to free pairs, calls in progress first, taking a pair off
//   an older case for one if nobody is free
static
auto impl_police_dispatch(csim::CharactersPoliceInfo const & info) -> void
{
	// -- shifts that ended
	for (u32 index = 0u; index < csim::police_pairs().size(); ++index) {
		csim::PolicePair const pair = csim::police_pairs()[index];
		if (impl_police_pair_on(info, pair)) {
			for (entt::entity const officer : { pair.field, pair.desk }) {
				if (!info.registry.valid(officer)) { continue; }
				auto & component = (
					info.registry.get<csim::CharacterComponentOfficer>(officer)
				);
				if (component.stage == csim::PoliceOfficerStage::Off) {
					component.stage = csim::PoliceOfficerStage::Station;
				}
			}
			continue;
		}
		if (pair.caseId != csim::skPoliceNone) {
			csim::PoliceCase & policeCase = csim::police_case_mut(pair.caseId);
			csim::police_case_note(
				policeCase,
				info.timestamp,
				entt::null,
				"shift over, back in the queue"
			);
			impl_police_unassign(info, policeCase, csim::PoliceOfficerStage::Off);
			continue;
		}
		for (entt::entity const officer : { pair.field, pair.desk }) {
			if (!info.registry.valid(officer)) { continue; }
			impl_police_officer_release(
				info,
				nullptr,
				officer,
				csim::PoliceOfficerStage::Off
			);
		}
	}

	// -- what is waiting, calls first, then the oldest
	std::vector<u32> queue {};
	for (csim::PoliceCase const & policeCase : csim::police_cases()) {
		if (policeCase.status == csim::PoliceCaseStatus::Queued) {
			queue.emplace_back(policeCase.id);
		}
	}
	std::ranges::stable_sort(
		queue,
		[](u32 const a, u32 const b) {
			return (
				csim::police_cases()[a].live && !csim::police_cases()[b].live
			);
		}
	);
	for (u32 const id : queue) {
		csim::PoliceCase & policeCase = csim::police_case_mut(id);
		std::optional<u32> free {};
		std::optional<u32> busy {};
		for (u32 index = 0u; index < csim::police_pairs().size(); ++index) {
			csim::PolicePair const & pair = csim::police_pairs()[index];
			if (!impl_police_pair_on(info, pair)) { continue; }
			if (pair.caseId == csim::skPoliceNone) {
				free = index;
				break;
			}
			if (!busy && !csim::police_cases()[pair.caseId].live) { busy = index; }
		}
		if (!free && policeCase.live && busy) {
			csim::PolicePair const & pair = csim::police_pairs()[*busy];
			csim::PoliceCase & older = csim::police_case_mut(pair.caseId);
			csim::police_case_note(
				older,
				info.timestamp,
				entt::null,
				"put aside for a call"
			);
			impl_police_unassign(
				info,
				older,
				csim::PoliceOfficerStage::Returning
			);
			free = busy;
		}
		if (!free) { break; }
		impl_police_assign(info, *free, policeCase);
	}
}

// -----------------------------------------------------------------------------
// -- case upkeep
// -----------------------------------------------------------------------------

// lets go of anyone held for the case
static
auto impl_police_custody_end(
	u32 const id,
	csim::CalendarTimestamp const now
) -> void
{
	for (csim::PoliceCustody & custody : csim::police_custody_mut()) {
		if (custody.caseId == id && !custody.until) { custody.until = now; }
	}
}

// weighs up the case, follows up on whoever it points to, and sends it to the
//   judge or lets it go cold
static
auto impl_police_case_update(
	csim::CharactersPoliceInfo const & info,
	csim::PoliceCase & policeCase
) -> void
{
	csim::CalendarTimestamp const now = info.timestamp;
	bool const working = (
		policeCase.status == csim::PoliceCaseStatus::Queued
		|| policeCase.status == csim::PoliceCaseStatus::Active
	);
	if (!working) { return; }
	csim::police_case_suspects_update(policeCase);

	// -- following up on the worst of them
	if (!policeCase.suspects.empty()) {
		u32 const top = policeCase.suspects[0].person;
		impl_police_person_leads(policeCase, top, now);
		if (csim::police_people()[top].entity != entt::null) {
			csim::police_case_lead_add(
				policeCase,
				csim::PoliceLead {
					.kind = csim::PoliceLeadKind::OtherCases,
					.person = top,
					.added = now,
				}
			);
		}
	}

	// -- sure enough to go to the judge
	entt::entity const officer = (
		policeCase.pair < csim::police_pairs().size()
		? csim::police_pairs()[policeCase.pair].desk
		: entt::null
	);
	if (!policeCase.suspects.empty()) {
		csim::PoliceSuspect const top = policeCase.suspects[0];
		i32 const second = (
			policeCase.suspects.size() > 1u ? policeCase.suspects[1].score : 0
		);
		bool const known = (
			csim::police_people()[top.person].entity != entt::null
		);
		bool const ahead = top.score * 10 >= second * skImplPoliceAhead;
		bool const checked = (
			impl_police_alibi_asked(policeCase, top.person)
			|| top.score >= skImplPoliceCertain
		);
		if (known && ahead && checked && top.score >= skImplPoliceSure) {
			policeCase.accused = top.person;
			impl_police_radio(
				info,
				policeCase,
				officer,
				std::format(
					"sending the case against {} to the judge",
					csim::police_person_text(top.person)
				)
			);
			impl_police_unassign(
				info,
				policeCase,
				csim::PoliceOfficerStage::Returning
			);
			policeCase.status = csim::PoliceCaseStatus::Review;
			return;
		}
	}

	// -- or nowhere left to go
	bool idle = policeCase.leads.empty();
	if (policeCase.pair < csim::police_pairs().size()) {
		csim::PolicePair const & pair = csim::police_pairs()[policeCase.pair];
		for (entt::entity const each : { pair.field, pair.desk }) {
			auto const & component = (
				info.registry.get<csim::CharacterComponentOfficer>(each)
			);
			idle = idle && !component.lead;
		}
	}
	bool const stale = idle && now - policeCase.progressed >= skImplPoliceStale;
	bool const old = now - policeCase.reported >= skImplPoliceOld;
	if (!stale && !old) { return; }
	impl_police_radio(
		info,
		policeCase,
		officer,
		stale ? "nothing left to go on, the case goes cold" : "too old, gone cold"
	);
	impl_police_unassign(info, policeCase, csim::PoliceOfficerStage::Returning);
	policeCase.status = csim::PoliceCaseStatus::Cold;
	policeCase.retired = now;
	csim::police_tally_mut().cold += 1u;
	impl_police_custody_end(policeCase.id, now);
}

// takes in whatever came in over the tip line
static
auto impl_police_intake(csim::CharactersPoliceInfo const & info) -> void
{
	csim::PoliceStationCreateInfo const & station = *csim::police_station();
	if (!csim::comms_channel_valid(station.tipLine)) { return; }
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(station.tipLine)
	);
	u32 & read = csim::police_tip_read_mut();
	for (; read < messages.size(); ++read) {
		csim::CommsMessage const & message = messages[read];
		if (message.content.kind != csim::CommunicationKind::PoliceReport) {
			continue;
		}
		bool const known = info.registry.valid(message.sender);
		u32 const id = csim::police_report_take(
			csim::PoliceReportInfo {
				.caller = known ? message.sender : entt::null,
				.callerName = (
					known
					? impl_police_name(info.registry, message.sender)
					: csim::CharacterName {}
				),
				.callerHome = (
					known
					? impl_police_home(info.registry, message.sender)
					: std::nullopt
				),
				.content = message.content,
				.now = info.timestamp,
			}
		);
		(void)id;
	}
}

auto csim::characters_police_work(CharactersPoliceInfo const & info) -> void
{
	if (!police_station()) { return; }
	impl_police_intake(info);
	impl_police_dispatch(info);
	for (PolicePair const & pair : police_pairs()) {
		for (entt::entity const officer : { pair.field, pair.desk }) {
			if (!info.registry.valid(officer)) { continue; }
			auto const & component = (
				info.registry.get<CharacterComponentOfficer>(officer)
			);
			if (component.stage == PoliceOfficerStage::Station) {
				impl_police_desk_keep(info, officer);
			}
		}
	}
	for (u32 index = 0u; index < police_pairs().size(); ++index) {
		PolicePair const pair = police_pairs()[index];
		if (pair.caseId == skPoliceNone) {
			for (entt::entity const officer : { pair.field, pair.desk }) {
				if (!info.registry.valid(officer)) { continue; }
				auto & component = (
					info.registry.get<CharacterComponentOfficer>(officer)
				);
				if (component.stage == PoliceOfficerStage::Off) { continue; }
				if (component.stage != PoliceOfficerStage::Station) {
					component.stage = PoliceOfficerStage::Returning;
					impl_police_go(info, officer, police_station()->desks);
					if (impl_police_there(info, officer, police_station()->desks)) {
						impl_police_stop(info, officer);
						component.stage = PoliceOfficerStage::Station;
					}
				}
			}
			continue;
		}
		PoliceCase & policeCase = police_case_mut(pair.caseId);
		for (entt::entity const officer : { pair.field, pair.desk }) {
			impl_police_officer_update(info, policeCase, officer);
		}
	}
	if (info.timestamp.tick % 10u != 0u) { return; }
	for (u32 id = 0u; id < police_cases().size(); ++id) {
		impl_police_case_update(info, police_case_mut(id));
	}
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
		schedule_section_write<PoliceCase>(),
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
				characters_police_work(info);
				characters_police_custody(info);
			},
		}
	);
}
