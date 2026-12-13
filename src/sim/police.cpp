#include <sim/police.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-crime-talk.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-police.hpp>
#include <sim/character-question.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-traits.hpp>
#include <sim/character-watch.hpp>
#include <sim/city-hall.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/crime.hpp>
#include <sim/crime-investigation.hpp>
#include <sim/household.hpp>
#include <sim/house.hpp>
#include <sim/speech.hpp>

#include <algorithm>
#include <format>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace api = csim::api;

// how far officers can talk to anyone they see
static constexpr i32 skImplPoliceTalkRange = 8;

// ticks between the lines of a talk, how long each takes to say, and how far
//   off it is heard
static constexpr u64 skImplPoliceLineGap = 1u;
static constexpr csim::CalendarDuration skImplPoliceLineLength { 2u };
static constexpr u32 skImplPoliceLineRange = 8u;

// how long an officer is shown doing something after it last did it
static constexpr csim::CalendarDuration skImplPoliceDoing = (
	csim::calendar_minutes(2u)
);

// how often an officer knocks while nobody comes, and how long it waits for
//   whoever does
static constexpr csim::CalendarDuration skImplPoliceKnockEvery = (
	csim::calendar_minutes(1u)
);
static constexpr csim::CalendarDuration skImplPoliceAnswering = (
	csim::calendar_minutes(5u)
);

// how long before it stops waiting it talks to whoever came, without the rest
static constexpr csim::CalendarDuration skImplPoliceAnsweringRest = (
	csim::calendar_minutes(2u)
);

// how far from the officer whoever comes to the door can be, anywhere on the
//   doorstep
static constexpr i32 skImplPoliceDoorRange = 12;

// knocks it takes to wake someone asleep, when nobody else is up
static constexpr u32 skImplPoliceKnocksWake = 3u;

// how long an officer turns about, to see all around it
static constexpr csim::CalendarDuration skImplPoliceLookAround = (
	csim::calendar_minutes(1u)
);

// how many homes nearest somewhere are its neighbours
static constexpr usize skImplPoliceNeighbours = 4u;

// how long an officer keeps walking up to someone, unless asked again
static constexpr csim::CalendarDuration skImplPoliceApproach = (
	csim::calendar_minutes(2u)
);

// inclination under which people show their id to an officer
static constexpr i32 skImplPoliceCompliant = 60;

// how long an officer is sent out for at a time
static constexpr csim::CalendarDuration skImplPoliceTravelMost = (
	csim::calendar_hours(2u)
);

// a line said out loud by an officer, or by whoever it talks to, waiting its
//   turn so a talk is said a line at a time
struct ImplPoliceLine {
	// whose talk it is part of
	entt::entity officer;
	entt::entity speaker;
	entt::entity addressee;
	csim::CommunicationContent content;
	u64 due;
};

struct ImplPoliceState {
	std::optional<csim::PoliceStationCreateInfo> station {};
	// lines not said yet, and the next tick each officer's talk is free to
	//   go on
	std::vector<ImplPoliceLine> lines {};
	std::unordered_map<entt::entity, u64> talkFree {};
	std::vector<csim::PolicePair> pairs {};
	std::vector<csim::PoliceCustody> custody {};
	// how many of the tip line's messages were read
	u32 tipRead { 0u };
	// ids, handed out in the order people are first asked
	std::unordered_map<entt::entity, u32> ids {};
	std::vector<entt::entity> idEntities {};
	// the crime each tip line call was about, by its ticket, and each case
	u32 debugTicketBase { 0u };
	std::vector<u32> debugTicketCrimes {};
	std::vector<u32> debugCaseCrimes {};
	csim::PoliceTruthTally truth {};
	// what was said over the radios, by message
	std::vector<std::string> radio {};
};

static
auto impl_police() -> ImplPoliceState &
{
	static ImplPoliceState sState {};
	return sState;
}

// ids start well away from zero, so they don't pass for anything else
static constexpr u32 skImplPoliceIdBase = 10000u;

// -----------------------------------------------------------------------------
// -- police station
// -----------------------------------------------------------------------------

auto csim::police_station_create(
	PoliceStationCreateInfo const & createInfo
) -> void
{
	impl_police().station = createInfo;
}

auto csim::police_station() -> PoliceStationCreateInfo const *
{
	ImplPoliceState const & state = impl_police();
	return state.station ? &*state.station : nullptr;
}

auto csim::police_clear() -> void
{
	impl_police() = ImplPoliceState {};
	logic::police_clear();
}

auto csim::police_pair_add(PolicePair const & pair) -> u32
{
	std::vector<PolicePair> & pairs = impl_police().pairs;
	pairs.emplace_back(pair);
	return static_cast<u32>(pairs.size() - 1u);
}

auto csim::police_pairs() -> srat::slice<PolicePair const>
{
	std::vector<PolicePair> const & pairs = impl_police().pairs;
	return { pairs.data(), pairs.size() };
}

// -----------------------------------------------------------------------------
// -- police identities and places
// -----------------------------------------------------------------------------

auto csim::police_id_of(entt::entity const character) -> api::IdNumber
{
	ImplPoliceState & state = impl_police();
	auto const found = state.ids.find(character);
	if (found != state.ids.end()) { return { found->second }; }
	u32 const id = (
		skImplPoliceIdBase + static_cast<u32>(state.idEntities.size())
	);
	state.ids.emplace(character, id);
	state.idEntities.emplace_back(character);
	return { id };
}

auto csim::police_entity_of(api::IdNumber const id) -> entt::entity
{
	std::vector<entt::entity> const & entities = impl_police().idEntities;
	if (id.value < skImplPoliceIdBase) { return entt::null; }
	u32 const index = id.value - skImplPoliceIdBase;
	return index < entities.size() ? entities[index] : entt::null;
}

auto csim::police_place_of(WorldSite const site) -> api::Place
{
	return { site.id };
}

auto csim::police_site_of(api::Place const place) -> WorldSite
{
	return { place.id };
}

// -----------------------------------------------------------------------------
// -- police witnesses
// -----------------------------------------------------------------------------

// how sure a witness is of looks made out inside, from outside, and from
//   outside of someone only hanging about
static constexpr u8 skImplPoliceLooksInside = 85u;
static constexpr u8 skImplPoliceLooksOutside = 55u;
static constexpr u8 skImplPoliceLooksLoitering = 35u;

// how sure a witness is of who it was going by everything but the face, and
//   at least, and at most, when it made out the face
static constexpr u8 skImplPoliceNameGuess = 15u;
static constexpr u8 skImplPoliceNameFace = 40u;
static constexpr u8 skImplPoliceNameMost = 95u;

// traits said of someone, the most telling first, and how many at most
static constexpr srat::array<csim::CharacterTrait, 10> skImplPoliceTold {{
	csim::CharacterTrait::Height,
	csim::CharacterTrait::HairColor,
	csim::CharacterTrait::Top,
	csim::CharacterTrait::Hat,
	csim::CharacterTrait::Beard,
	csim::CharacterTrait::Glasses,
	csim::CharacterTrait::Scar,
	csim::CharacterTrait::Age,
	csim::CharacterTrait::Weight,
	csim::CharacterTrait::Bottom,
}};
static constexpr usize skImplPoliceToldMost = 3u;

// returns the phrases joined as said, such as "a, b and c"
static
auto impl_police_joined(std::vector<std::string> const & said) -> std::string
{
	std::string text {};
	for (usize index = 0u; index < said.size(); ++index) {
		if (index > 0u) { text += index + 1u == said.size() ? " and " : ", "; }
		text += said[index];
	}
	return text;
}

// returns looks as said, such as "someone tall, with red hair and a blue
//   top": what they are like first, then what they have
static
auto impl_police_looks_text(csim::CharacterTraits const & looks) -> std::string
{
	std::vector<std::string> like {};
	std::vector<std::string> with {};
	for (csim::CharacterTrait const trait : skImplPoliceTold) {
		if (like.size() + with.size() >= skImplPoliceToldMost) { break; }
		u32 const value = looks.get(trait);
		if (value == 0u) { continue; }
		std::string const phrase = csim::character_trait_phrase(trait, value);
		// -- nobody says what someone doesn't have, such as no hat
		if (phrase.starts_with("no ")) { continue; }
		bool const describes = (
			trait == csim::CharacterTrait::Height
			|| trait == csim::CharacterTrait::Weight
			|| trait == csim::CharacterTrait::Age
		);
		if (describes) {
			like.emplace_back(phrase);
		} else {
			with.emplace_back(phrase);
		}
	}
	std::string text = "someone";
	if (!like.empty()) { text += " " + impl_police_joined(like); }
	if (!with.empty()) {
		text += like.empty() ? " with " : ", with ";
		text += impl_police_joined(with);
	}
	return text;
}

auto csim::police_talk_text(CommunicationContent const & content) -> std::string
{
	CommunicationPolice const & police = content.police;
	CalendarDate const date = calendar_date(content.report.timestamp);
	std::string const when = std::format("{:02}:{:02}", date.hour, date.minute);
	bool const named = (
		content.report.actorCount > 0u
		&& content.report.actors[0].kind == MemoryReportActorKind::Named
	);
	std::string const name = (
		named ? character_name_text(content.report.actors[0].name)
		: std::string {}
	);
	std::string const others = (
		police.others == 0u ? std::string {}
		: std::format(" and {} more", police.others)
	);
	using Kind = CommunicationPoliceKind;
	switch (police.kind) {
		case Kind::Knock: return "*knock knock* police!";
		case Kind::AskId: return "police. can i see some id?";
		case Kind::ShowId: return "here you go";
		case Kind::RefuseId: return "i'd rather not";
		case Kind::AskSeen:
			return std::format("did you see anything around {}?", when);
		case Kind::Saw:
			return named
				? std::format(
					"{}, i think it was {}",
					impl_police_looks_text(police.looks),
					name
				)
				: impl_police_looks_text(police.looks);
		case Kind::SawNothing: return "no, nothing";
		case Kind::AskWhere:
			return named
				? std::format("where was {} around {}?", name, when)
				: std::format("where were you around {}?", when);
		case Kind::Where:
			return content.report.site
				? std::format("at {}", world_site_name(*content.report.site))
				: std::string { "somewhere" };
		case Kind::DontKnow: return "i don't know";
		case Kind::WontSay: return "that's none of your business";
		case Kind::AskDescribe:
			return std::format("what does {} look like?", name);
		case Kind::Describe: return impl_police_looks_text(police.looks);
		case Kind::AskRelatives:
			return std::format("who is {} close to?", name);
		case Kind::Relatives: return std::format("{}{}", name, others);
		case Kind::AskWhoLike:
			return std::format(
				"know anyone like this: {}?",
				impl_police_looks_text(police.looks)
			);
		case Kind::Named: return std::format("maybe {}{}", name, others);
		case Kind::AskSeenLike:
			return std::format(
				"see anyone like this around {}: {}?",
				when,
				impl_police_looks_text(police.looks)
			);
		case Kind::Live:
		case Kind::Past:
		case Kind::Accusation:
		case Kind::Radio:
			break;
	}
	return "police";
}

auto csim::police_notice_description(
	CrimeNotice const & notice
) -> api::Description
{
	u8 named = 0u;
	if (notice.name) {
		named = (
			notice.faceSeen
			? static_cast<u8>(
				std::min<u32>(
					skImplPoliceNameFace + notice.familiarity * 55u / 100u,
					skImplPoliceNameMost
				)
			)
			: skImplPoliceNameGuess
		);
	}
	return api::Description {
		.looks = notice.traits,
		.looksConfidence = (
			notice.inside
			? skImplPoliceLooksInside
			: (
				notice.suspicious
				? skImplPoliceLooksOutside
				: skImplPoliceLooksLoitering
			)
		),
		.suspected = notice.name,
		.suspectedConfidence = named,
		.faceSeen = notice.faceSeen,
	};
}

// -----------------------------------------------------------------------------
// -- police custody
// -----------------------------------------------------------------------------

auto csim::police_custody() -> srat::slice<PoliceCustody const>
{
	std::vector<PoliceCustody> const & custody = impl_police().custody;
	return { custody.data(), custody.size() };
}

auto csim::police_custody_mut() -> std::vector<PoliceCustody> &
{
	return impl_police().custody;
}

// -----------------------------------------------------------------------------
// -- police truth
// -----------------------------------------------------------------------------

auto csim::police_case_crime(u32 const caseId) -> u32
{
	std::vector<u32> const & crimes = impl_police().debugCaseCrimes;
	return caseId < crimes.size() ? crimes[caseId] : skPoliceNoCrime;
}

auto csim::police_truth_tally() -> PoliceTruthTally const &
{
	return impl_police().truth;
}

auto csim::police_message_text(
	CommunicationContent const & content
) -> std::string
{
	// -- an officer, over the radio
	CommunicationPolice const & police = content.police;
	if (content.kind == CommunicationKind::Radio) {
		std::vector<std::string> const & radio = impl_police().radio;
		if (police.note >= radio.size()) { return "radio"; }
		return std::format("case {}: {}", police.caseId, radio[police.note]);
	}

	// -- or someone calling the tip line
	MemoryReport const & report = content.report;
	char const * const kind = (
		police.kind == CommunicationPoliceKind::Live ? "happening now"
		: police.kind == CommunicationPoliceKind::Accusation ? "i know who did it"
		: "it already happened"
	);
	std::string text = std::format(
		"{} ({}){}",
		report.action == MemoryAction::BreakIn ? "break-in" : "theft",
		kind,
		report.site && world_site_valid(*report.site)
		? std::format(" at {}", world_site_name(*report.site))
		: std::string {}
	);
	MemoryReportActor const & actor = report.actors[0];
	if (actor.kind == MemoryReportActorKind::Named) {
		text += std::format(", it was {}", character_name_text(actor.name));
	}
	if (actor.kind == MemoryReportActorKind::Looks) {
		text += std::format(
			", saw someone, {} things about their looks",
			actor.looks.count()
		);
	}
	if (police.anonymous) { text += ", won't give a name"; }
	return text;
}

// -----------------------------------------------------------------------------
// -- world helpers
// -----------------------------------------------------------------------------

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

// returns the character as the town's records have them
static
auto impl_police_record(
	entt::registry const & registry,
	entt::entity const character
) -> api::Record
{
	return csim::city_hall_record(registry, character);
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

// returns the middle of the region
static
auto impl_police_region_middle(csim::ZoneRegion const region) -> i32v2
{
	i32bbox2 const bounds = csim::zone_region_bounds(region);
	return i32v2 {
		(bounds.min.x + bounds.max.x) / 2,
		(bounds.min.y + bounds.max.y) / 2,
	};
}

// returns true if the character is on its way somewhere
static
auto impl_police_moving(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const path = (
		registry.try_get<csim::CharacterComponentPath>(character)
	);
	return path && path->cursor < path->steps.size();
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

static
auto impl_police_jailed(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	return registry.all_of<csim::CharacterComponentJailed>(character);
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
	u64 const from = (
		time >= start
		? today + start
		: today - csim::skCalendarTicksPerDay + start
	);
	return csim::CalendarTimestamp { from + job.shift.length.ticks };
}

// stops whatever the officer was sent out for
static
auto impl_police_stop(
	entt::registry & registry,
	entt::entity const officer,
	csim::CalendarTimestamp const now
) -> void
{
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(officer);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	if (entry && entry->purpose == csim::CharacterAgendaPurpose::Investigate) {
		agenda.endEntryInProgress(now);
	}
}

// sends the officer on foot to the region, for as long as it may take
static
auto impl_police_go(
	entt::registry & registry,
	entt::entity const officer,
	csim::ZoneRegion const region,
	csim::CalendarTimestamp const now
) -> void
{
	csim::CalendarTimestamp const end = now + skImplPoliceTravelMost;
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(officer);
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

// keeps an officer back at the station at its desk until the shift ends
static
auto impl_police_desk_keep(
	entt::registry & registry,
	entt::entity const officer,
	csim::CalendarTimestamp const now
) -> void
{
	impl_police_stop(registry, officer, now);
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(officer);
	if (agenda.agendaAtTimestamp(now)) { return; }
	std::optional<csim::CalendarTimestamp> const end = (
		impl_police_shift_end(registry, officer, now)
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

// returns how the person comes across to anyone watching
static
auto impl_police_demeanour(
	entt::registry const & registry,
	entt::entity const character
) -> api::Demeanour
{
	switch (csim::character_demeanour(registry, character).kind) {
		case csim::CharacterDemeanourKind::Calm: return api::Demeanour::Calm;
		case csim::CharacterDemeanourKind::Following:
			return api::Demeanour::Following;
		case csim::CharacterDemeanourKind::Staring:
			return api::Demeanour::Staring;
		// somewhere it shouldn't be, which looks the same to the police
		case csim::CharacterDemeanourKind::Sneaking:
		case csim::CharacterDemeanourKind::Trespassing:
			return api::Demeanour::Sneaking;
		case csim::CharacterDemeanourKind::Fleeing:
			return api::Demeanour::Fleeing;
	}
	return api::Demeanour::Calm;
}

// returns how a call describes whoever did it, if it does: the looks made
//   out, and who it was taken for
static
auto impl_police_description(
	csim::CommunicationContent const & content
) -> std::optional<api::Description>
{
	csim::MemoryReport const & report = content.report;
	csim::CommunicationPolice const & police = content.police;
	bool const named = (
		report.actorCount > 0u
		&& report.actors[0].kind == csim::MemoryReportActorKind::Named
	);
	if (!named && police.looks.count() == 0u) { return std::nullopt; }
	return api::Description {
		.looks = police.looks,
		.looksConfidence = police.looksConfidence,
		.suspected = (
			named ? std::optional { report.actors[0].name } : std::nullopt
		),
		.suspectedConfidence = police.suspectedConfidence,
		.faceSeen = police.faceSeen,
	};
}

// -----------------------------------------------------------------------------
// -- the station, as police logic sees it
// -----------------------------------------------------------------------------

namespace
{
	class ImplPoliceStation final : public api::Station {
	public:
		explicit ImplPoliceStation(csim::PoliceBridgeInfo const & info)
			: implInfo(info)
		{
			// -- who is on the force, and where they are
			entt::registry & registry = info.registry;
			csim::PoliceStationCreateInfo const & station = (
				*csim::police_station()
			);
			srat::slice<csim::PolicePair const> const pairs = csim::police_pairs();
			for (u32 pair = 0u; pair < pairs.size(); ++pair) {
				for (bool const desk : { false, true }) {
					entt::entity const officer = (
						desk ? pairs[pair].desk : pairs[pair].field
					);
					if (!registry.valid(officer)) { continue; }
					implOfficers.emplace_back(
						api::OfficerStatus {
							.id = csim::police_id_of(officer),
							.name = impl_police_name(registry, officer),
							.pair = pair,
							.desk = desk,
							.onShift = (
								csim::character_officer_on_shift(
									registry,
									officer,
									info.timestamp
								)
								&& !impl_police_jailed(registry, officer)
							),
							.atStation = csim::zone_region_contains(
								station.desks,
								impl_police_position(registry, officer)
							),
						}
					);
				}
			}
		}

		auto now() const -> csim::CalendarTimestamp override
		{
			return implInfo.timestamp;
		}

		auto placeName(api::Place const place) const -> std::string_view override
		{
			csim::WorldSite const site = csim::police_site_of(place);
			if (!csim::world_site_valid(site)) { return "somewhere"; }
			return csim::world_site_name(site);
		}

		auto placeKind(api::Place const place) const -> api::PlaceKind override
		{
			csim::WorldSite const site = csim::police_site_of(place);
			if (!csim::world_site_valid(site)) { return api::PlaceKind::Other; }
			switch (csim::world_site_kind(site)) {
				case csim::WorldSiteKind::Home: return api::PlaceKind::Home;
				case csim::WorldSiteKind::Workplace:
					return api::PlaceKind::Workplace;
				case csim::WorldSiteKind::Store: return api::PlaceKind::Store;
				case csim::WorldSiteKind::Meeting: return api::PlaceKind::Meeting;
				case csim::WorldSiteKind::Vehicle: break;
			}
			return api::PlaceKind::Other;
		}

		auto tipLine() -> std::vector<api::TipReport> override;

		auto officers() const
			-> srat::slice<api::OfficerStatus const> override
		{
			return { implOfficers.data(), implOfficers.size() };
		}

		auto neighbours(api::Place const place) const
			-> std::vector<api::Place> override
		{
			std::vector<api::Place> near {};
			csim::WorldSite const site = csim::police_site_of(place);
			std::optional<csim::ZoneRegion> const from = (
				impl_police_site_region(site)
			);
			if (!from) { return near; }
			csim::Zone const zone = csim::zone_region_zone(*from);
			i32v2 const at = impl_police_region_middle(*from);
			std::vector<std::pair<i32, csim::WorldSite>> homes {};
			for (csim::WorldSite const other : csim::world_sites()) {
				if (other == site) { continue; }
				if (csim::world_site_kind(other) != csim::WorldSiteKind::Home) {
					continue;
				}
				csim::House const * const house = csim::house_of_site(other);
				if (!house) { continue; }
				bool const same = (
					csim::zone_region_zone(house->doorstep).id == zone.id
				);
				if (!same) { continue; }
				i32v2 const door = impl_police_region_middle(house->doorstep);
				i32 const far = (
					std::abs(door.x - at.x) + std::abs(door.y - at.y)
				);
				homes.emplace_back(far, other);
			}
			std::ranges::sort(
				homes,
				std::less {},
				&std::pair<i32, csim::WorldSite>::first
			);
			for (auto const & [far, home] : homes) {
				if (near.size() >= skImplPoliceNeighbours) { break; }
				near.emplace_back(csim::police_place_of(home));
			}
			return near;
		}

		auto population() const -> u32 override
		{
			return static_cast<u32>(
				implInfo.registry.view<csim::CharacterComponentName>().size()
			);
		}

		auto file(u32 const ticket, u32 const caseId) -> void override
		{
			ImplPoliceState & state = impl_police();
			u32 const index = ticket - state.debugTicketBase;
			u32 const crime = (
				index < state.debugTicketCrimes.size()
				? state.debugTicketCrimes[index]
				: csim::skPoliceNoCrime
			);
			if (caseId >= state.debugCaseCrimes.size()) {
				state.debugCaseCrimes.resize(caseId + 1u, csim::skPoliceNoCrime);
			}
			if (state.debugCaseCrimes[caseId] == csim::skPoliceNoCrime) {
				state.debugCaseCrimes[caseId] = crime;
			}
		}

		auto sentence(
			api::IdNumber const id,
			u32 const caseId,
			std::optional<csim::CalendarDuration> const length
		) -> void override
		{
			entt::entity const entity = csim::police_entity_of(id);
			if (!implInfo.registry.valid(entity)) { return; }
			std::optional<csim::CalendarTimestamp> const until = (
				length
				? std::optional { implInfo.timestamp + *length }
				: std::nullopt
			);
			for (csim::PoliceCustody & custody : impl_police().custody) {
				if (custody.entity != entity || custody.caseId != caseId) {
					continue;
				}
				custody.until = until;
				return;
			}
			impl_police().custody.emplace_back(
				csim::PoliceCustody {
					.entity = entity,
					.caseId = caseId,
					.until = until,
					.since = implInfo.timestamp,
				}
			);
		}

		auto release(u32 const caseId) -> void override
		{
			for (csim::PoliceCustody & custody : impl_police().custody) {
				if (custody.caseId == caseId && !custody.until) {
					custody.until = implInfo.timestamp;
				}
			}
		}

	private:
		csim::PoliceBridgeInfo const & implInfo;
		std::vector<api::OfficerStatus> implOfficers {};
	};
}

auto ImplPoliceStation::tipLine() -> std::vector<api::TipReport>
{
	std::vector<api::TipReport> reports {};
	csim::PoliceStationCreateInfo const & station = *csim::police_station();
	if (!csim::comms_channel_valid(station.tipLine)) { return reports; }
	entt::registry const & registry = implInfo.registry;
	ImplPoliceState & state = impl_police();
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(station.tipLine)
	);

	// -- tickets of earlier ticks are no use now
	state.debugTicketBase = state.tipRead;
	state.debugTicketCrimes.clear();
	for (; state.tipRead < messages.size(); ++state.tipRead) {
		csim::CommsMessage const & message = messages[state.tipRead];
		csim::CommunicationContent const & content = message.content;
		csim::MemoryReport const & report = content.report;
		state.debugTicketCrimes.emplace_back(content.police.debugCrime);
		bool const call = (
			content.kind == csim::CommunicationKind::PoliceReport
			&& report.site
		);
		if (!call) { continue; }
		using Kind = api::TipReport::Kind;
		bool const known = (
			!content.police.anonymous && registry.valid(message.sender)
		);
		reports.emplace_back(
			api::TipReport {
				.ticket = state.tipRead,
				.kind = (
					content.police.kind == csim::CommunicationPoliceKind::Live
					? Kind::Live
					: content.police.kind
						== csim::CommunicationPoliceKind::Accusation
						? Kind::Accusation
						: Kind::Past
				),
				.caller = (
					known
					? std::optional { impl_police_record(registry, message.sender) }
					: std::nullopt
				),
				.action = report.action,
				.place = csim::police_place_of(*report.site),
				.at = report.timestamp,
				.suspect = impl_police_description(content),
				.victim = (
					report.actorCount > 1u
					&& report.actors[1].kind
						== csim::MemoryReportActorKind::Teller
				),
				.confidence = report.confidence,
			}
		);
	}
	return reports;
}

// -----------------------------------------------------------------------------
// -- an officer, as police logic sees it
// -----------------------------------------------------------------------------

namespace
{
	class ImplPoliceOfficer final : public api::Officer {
	public:
		ImplPoliceOfficer(
			csim::PoliceBridgeInfo const & info,
			entt::entity const officer,
			u32 const pair
		)
			: implInfo(info)
			, implOfficer(officer)
			, implPair(pair)
		{
		}

		auto id() const -> api::IdNumber override
		{
			return csim::police_id_of(implOfficer);
		}

		auto now() const -> csim::CalendarTimestamp override
		{
			return implInfo.timestamp;
		}

		auto onShift() const -> bool override
		{
			return (
				csim::character_officer_on_shift(
					implInfo.registry,
					implOfficer,
					implInfo.timestamp
				)
				&& !impl_police_jailed(implInfo.registry, implOfficer)
			);
		}

		auto here() const -> std::optional<api::Place> override;

		auto atStation() const -> bool override
		{
			return csim::zone_region_contains(
				csim::police_station()->desks,
				impl_police_position(implInfo.registry, implOfficer)
			);
		}

		auto inArea(api::Area const area) const -> bool override
		{
			csim::ZoneRegion const region { area.id };
			if (!csim::zone_region_valid(region)) { return false; }
			return csim::zone_region_contains(
				region,
				impl_police_position(implInfo.registry, implOfficer)
			);
		}

		auto seen() const -> srat::slice<api::Seen const> override;

		auto acquaintances(
			csim::CharacterTraits const & looks
		) const -> std::vector<api::Acquaintance> override;

		auto knock() -> std::vector<api::Seen> override;

		auto implAskId(api::Seen const & who) -> api::IdAnswer;

		auto implAskWhatSeen(
			api::Seen const & who,
			api::Place const place,
			csim::CalendarTimestamp const at
		) -> api::SightingAnswer;

		auto implAskWhereabouts(
			api::Seen const & who,
			std::optional<csim::CharacterName> const about,
			csim::CalendarTimestamp const at
		) -> api::WhereaboutsAnswer;

		auto goTo(api::Place const place) -> void override
		{
			std::optional<csim::ZoneRegion> const region = (
				impl_police_site_region(csim::police_site_of(place))
			);
			if (!region) { return; }
			implHeaded()->headed = csim::police_site_of(place);
			impl_police_go(
				implInfo.registry,
				implOfficer,
				*region,
				implInfo.timestamp
			);
		}

		auto approach(api::Seen const & who) -> void override
		{
			if (who.slot >= implSlots.size()) { return; }
			entt::registry & registry = implInfo.registry;
			entt::entity const other = implSlots[who.slot];
			if (!registry.valid(other) || other == implOfficer) { return; }
			auto & follow = (
				registry.get<csim::CharacterComponentFollow>(implOfficer)
			);
			follow.target = other;
			follow.until = implInfo.timestamp + skImplPoliceApproach;
			follow.lastSeen = implInfo.timestamp;
			follow.lastPosition = impl_police_position(registry, other);
			follow.shirks = true;
			implDoing(csim::OfficerDoing::Approaching, other);
		}

		auto lookAround() -> void override
		{
			implHeaded()->lookingAround = (
				implInfo.timestamp + skImplPoliceLookAround
			);
			implDoing(csim::OfficerDoing::LookingAround, entt::null);
		}

		auto goToStation() -> void override
		{
			implHeaded()->headed.reset();
			if (atStation()) {
				impl_police_desk_keep(
					implInfo.registry,
					implOfficer,
					implInfo.timestamp
				);
				return;
			}
			impl_police_go(
				implInfo.registry,
				implOfficer,
				csim::police_station()->desks,
				implInfo.timestamp
			);
		}

		auto implAskDescribe(
			api::Seen const & who,
			csim::CharacterName const about
		) -> api::DescribeAnswer;

		auto implAskRelatives(
			api::Seen const & who,
			csim::CharacterName const about
		) -> api::RelativesAnswer;

		auto implAskWhoLooksLike(
			api::Seen const & who,
			csim::CharacterTraits const & looks
		) -> api::LooksLikeAnswer;

		auto implAskSawSomeoneLike(
			api::Seen const & who,
			csim::CharacterTraits const & looks,
			api::Place const place,
			csim::CalendarTimestamp const at
		) -> api::SeenLikeAnswer;

		auto recordsAsk(api::RecordsQuery const & query) -> u32 override
		{
			return csim::city_hall_ask(
				csim::CityHallAskInfo {
					.registry = implInfo.registry,
					.asker = implOfficer,
					.group = implPair,
					.query = query,
					.timestamp = implInfo.timestamp,
					.worker = implInfo.worker,
				}
			);
		}

		auto recordsAnswers() -> std::vector<api::RecordsAnswer> override
		{
			return csim::city_hall_answers_take(implPair);
		}

		auto goToArea(api::Area const area) -> void override
		{
			csim::ZoneRegion const region { area.id };
			if (!csim::zone_region_valid(region)) { return; }
			std::optional<csim::WorldSite> const site = (
				csim::world_site_of_region(region)
			);
			implHeaded()->headed = site;
			impl_police_go(
				implInfo.registry,
				implOfficer,
				region,
				implInfo.timestamp
			);
		}

		auto arrest(
			api::Seen const & who,
			u32 const caseId
		) -> std::optional<api::Record> override;

		auto radio(u32 const caseId, std::string text) -> void override;

		auto askId(api::Seen const & who) -> api::IdAnswer override;

		auto askWhatSeen(
			api::Seen const & who,
			api::Place const place,
			csim::CalendarTimestamp const at
		) -> api::SightingAnswer override;

		auto askWhereabouts(
			api::Seen const & who,
			std::optional<csim::CharacterName> const about,
			csim::CalendarTimestamp const at
		) -> api::WhereaboutsAnswer override;

		auto askDescribe(
			api::Seen const & who,
			csim::CharacterName const about
		) -> api::DescribeAnswer override;

		auto askRelatives(
			api::Seen const & who,
			csim::CharacterName const about
		) -> api::RelativesAnswer override;

		auto askWhoLooksLike(
			api::Seen const & who,
			csim::CharacterTraits const & looks
		) -> api::LooksLikeAnswer override;

		auto askSawSomeoneLike(
			api::Seen const & who,
			csim::CharacterTraits const & looks,
			api::Place const place,
			csim::CalendarTimestamp const at
		) -> api::SeenLikeAnswer override;

	private:
		// says a line of a talk out loud, in its turn
		auto implSay(
			entt::entity const speaker,
			entt::entity const addressee,
			csim::CommunicationContent const & content
		) -> void;

		// shows what it is doing, with whom or where
		auto implDoing(
			csim::OfficerDoing const doing,
			entt::entity const with,
			std::optional<csim::WorldSite> const at = std::nullopt
		) -> void;

		// returns who stands in the slot, if they can still be talked to
		auto implWho(api::Seen const & who) const -> entt::entity;

		auto implHeaded() -> csim::CharacterComponentOfficer *
		{
			return implInfo.registry.try_get<csim::CharacterComponentOfficer>(
				implOfficer
			);
		}

		// adds someone to the slots, returning what logic sees of them
		auto implSlot(
			entt::entity const other,
			csim::CharacterTraits const & looks,
			bool const inside,
			bool const knocked
		) const -> api::Seen;

		csim::PoliceBridgeInfo const & implInfo;
		entt::entity implOfficer;
		u32 implPair;
		// who stands behind each seen slot this tick, and whether they came to
		//   the door
		mutable std::vector<entt::entity> implSlots {};
		mutable std::vector<bool> implKnocked {};
		mutable std::vector<api::Seen> implSeen {};
		mutable bool implSeenBuilt { false };
	};
}

auto ImplPoliceOfficer::here() const -> std::optional<api::Place>
{
	entt::registry const & registry = implInfo.registry;
	csim::ZonePosition const at = impl_police_position(registry, implOfficer);

	// -- where it was sent, once it stands at it or in it
	auto const * const officer = (
		registry.try_get<csim::CharacterComponentOfficer>(implOfficer)
	);
	if (officer && officer->headed) {
		csim::WorldSite const site = *officer->headed;
		std::optional<csim::ZoneRegion> const region = (
			impl_police_site_region(site)
		);
		bool const there = (
			(region && csim::zone_region_contains(*region, at))
			|| csim::world_site_contains(site, at)
		);
		if (there) { return csim::police_place_of(site); }
	}

	// -- or wherever it happens to be
	std::optional<csim::WorldSite> const site = csim::world_site_at(at);
	if (!site) { return std::nullopt; }
	return csim::police_place_of(*site);
}

auto ImplPoliceOfficer::implSlot(
	entt::entity const other,
	csim::CharacterTraits const & looks,
	bool const inside,
	bool const knocked
) const -> api::Seen
{
	entt::registry const & registry = implInfo.registry;
	std::optional<i32> const distance = impl_police_distance(
		impl_police_position(registry, implOfficer),
		impl_police_position(registry, other)
	);
	api::Seen const seen {
		.slot = static_cast<u32>(implSlots.size()),
		.looks = looks,
		.demeanour = impl_police_demeanour(registry, other),
		.distance = static_cast<u32>(distance.value_or(INT32_MAX)),
		.inside = inside,
		.moving = impl_police_moving(registry, other),
	};
	implSlots.emplace_back(other);
	implKnocked.emplace_back(knocked);
	return seen;
}

auto ImplPoliceOfficer::seen() const -> srat::slice<api::Seen const>
{
	if (implSeenBuilt) { return { implSeen.data(), implSeen.size() }; }
	implSeenBuilt = true;
	entt::registry const & registry = implInfo.registry;
	std::optional<api::Place> const place = here();
	std::optional<csim::WorldSite> const site = (
		place ? std::optional { csim::police_site_of(*place) } : std::nullopt
	);
	auto const lookable = [&](entt::entity const other) {
		return (
			other != implOfficer
			&& registry.valid(other)
			&& !registry.all_of<csim::CharacterComponentOfficer>(other)
			&& !impl_police_jailed(registry, other)
			&& csim::crime_awake(registry, other)
		);
	};

	// -- anyone in view
	std::vector<entt::entity> listed {};
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(implOfficer)
	);
	for (csim::MemoryInView const & view : memory.inView()) {
		if (!lookable(view.entity)) { continue; }
		bool const inside = (
			site
			&& csim::world_site_contains(
				*site,
				impl_police_position(registry, view.entity)
			)
		);
		implSeen.emplace_back(implSlot(view.entity, view.traits, inside, false));
		listed.emplace_back(view.entity);
	}

	// -- and anyone in the place it looks into
	if (site) {
		auto const view = registry.view<csim::CharacterComponentPosition const>();
		for (auto const [other, position] : view.each()) {
			if (std::ranges::contains(listed, other) || !lookable(other)) {
				continue;
			}
			if (!csim::world_site_contains(*site, position.value)) { continue; }
			implSeen.emplace_back(implSlot(other, {}, true, false));
		}
	}
	return { implSeen.data(), implSeen.size() };
}

auto ImplPoliceOfficer::acquaintances(
	csim::CharacterTraits const & looks
) const -> std::vector<api::Acquaintance>
{
	entt::registry const & registry = implInfo.registry;
	std::vector<api::Acquaintance> known {};
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(implOfficer)
	);
	for (csim::MemoryPersona const persona : memory.personas().personas()) {
		csim::MemoryPersonaData const & data = memory.personas().data(persona);
		csim::CharacterTraits const & traits = data.appearance.traits;
		bool const fits = (
			data.name
			&& traits.shared(looks) >= 3u
			&& traits.agrees(looks)
		);
		if (!fits) { continue; }
		known.emplace_back(
			api::Acquaintance { .name = *data.name, .looks = traits }
		);
	}
	return known;
}

auto ImplPoliceOfficer::knock() -> std::vector<api::Seen>
{
	// -- only at a home, standing at it
	std::vector<api::Seen> answered {};
	std::optional<api::Place> const place = here();
	if (!place) { return answered; }
	csim::WorldSite const site = csim::police_site_of(*place);
	if (csim::world_site_kind(site) != csim::WorldSiteKind::Home) {
		return answered;
	}
	csim::House const * const house = csim::house_of_site(site);
	if (!house) { return answered; }
	(void)seen();
	entt::registry & registry = implInfo.registry;
	csim::CalendarTimestamp const now = implInfo.timestamp;
	csim::CharacterComponentOfficer & state = *implHeaded();
	csim::ZonePosition const at = impl_police_position(registry, implOfficer);

	// -- whoever is coming to the door, once they are there
	auto const there = [&](entt::entity const other) {
		std::optional<i32> const distance = impl_police_distance(
			at,
			impl_police_position(registry, other)
		);
		return distance && *distance <= skImplPoliceDoorRange;
	};
	auto const answer = [&](entt::entity const other) {
		csim::CharacterTraits const looks = (
			registry.get<csim::CharacterComponentAppearance>(other).value.traits
		);
		answered.emplace_back(implSlot(other, looks, true, true));
	};
	std::erase_if(
		state.answering,
		[&](entt::entity const other) {
			return (
				!registry.valid(other) || impl_police_jailed(registry, other)
			);
		}
	);
	if (!state.answering.empty() && now < state.answeringUntil) {
		// -- everyone coming, once they all are there, or whoever is by the
		//   time it gives up waiting on the rest
		bool const all = std::ranges::all_of(state.answering, there);
		bool const late = now + skImplPoliceAnsweringRest >= state.answeringUntil;
		if (!all && !late) { return answered; }

		// -- anyone still not down by then calls out from where it is
		for (entt::entity const other : state.answering) { answer(other); }
		state.answering.clear();
		return answered;
	}
	state.answering.clear();

	// -- a knock now and then, while nobody comes
	if (now < state.knockedAt + skImplPoliceKnockEvery) { return answered; }
	if (state.knockedSite != site) { state.knocks = 0u; }
	state.knockedAt = now;
	state.knockedSite = site;
	state.knocks += 1u;
	implDoing(csim::OfficerDoing::Knocking, entt::null, site);
	csim::CommunicationContent knocking {
		.kind = csim::CommunicationKind::Police,
		.plan = {},
	};
	knocking.police.kind = csim::CommunicationPoliceKind::Knock;
	implSay(implOfficer, entt::null, knocking);

	// -- whoever is in and awake comes to the door, or after a while, someone
	//   woken by the knocking, who answers from wherever it is
	auto const view = registry.view<csim::CharacterComponentPosition const>();
	std::vector<entt::entity> awake {};
	entt::entity sleeper = entt::null;
	for (auto const [other, position] : view.each()) {
		bool const in = (
			other != implOfficer
			&& !impl_police_jailed(registry, other)
			&& csim::world_site_contains(site, position.value)
		);
		if (!in) { continue; }
		if (csim::crime_awake(registry, other)) {
			awake.emplace_back(other);
		} else if (sleeper == entt::null) {
			sleeper = other;
		}
	}
	if (awake.empty()) {
		if (sleeper != entt::null && state.knocks >= skImplPoliceKnocksWake) {
			answer(sleeper);
		}
		return answered;
	}
	state.answering = awake;
	state.answeringUntil = now + skImplPoliceAnswering;
	for (entt::entity const other : awake) {
		if (there(other)) {
			answer(other);
			continue;
		}
		auto & agenda = registry.get<csim::CharacterComponentAgenda>(other);
		agenda.clear(now, state.answeringUntil);
		bool const coming = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = house->doorstep,
				.start = now,
				.end = state.answeringUntil,
			}
		);

		// -- or calls out from wherever it is, kept by something it can't
		//   leave
		if (!coming) { answer(other); }
	}
	return answered;
}

auto ImplPoliceOfficer::implWho(api::Seen const & who) const -> entt::entity
{
	entt::registry const & registry = implInfo.registry;
	if (who.slot >= implSlots.size()) { return entt::null; }
	entt::entity const other = implSlots[who.slot];
	if (!registry.valid(other) || impl_police_jailed(registry, other)) {
		return entt::null;
	}
	if (implKnocked[who.slot]) { return other; }

	// -- awake, and close enough or in the place it looks into
	if (!csim::crime_awake(registry, other)) { return entt::null; }
	std::optional<i32> const distance = impl_police_distance(
		impl_police_position(registry, implOfficer),
		impl_police_position(registry, other)
	);
	bool const near = distance && *distance <= skImplPoliceTalkRange;
	return near || who.inside ? other : entt::null;
}

auto ImplPoliceOfficer::implAskId(api::Seen const & who) -> api::IdAnswer
{
	entt::registry const & registry = implInfo.registry;
	entt::entity const other = implWho(who);
	if (other == entt::null) {
		return api::IdAnswer {
			.answered = api::Answered::Unable,
			.record = std::nullopt,
			.looks = who.looks,
		};
	}

	// -- shown by those at home, and anyone with nothing much to hide
	csim::CharacterTraits const looks = (
		registry.get<csim::CharacterComponentAppearance>(other).value.traits
	);
	std::optional<csim::WorldSite> const home = (
		impl_police_home(registry, other)
	);
	std::optional<api::Place> const place = here();
	bool const atHome = (
		home && place && csim::police_place_of(*home) == *place
	);
	bool const willing = (
		atHome
		|| csim::character_inclination(registry, other) < skImplPoliceCompliant
	);
	if (!willing) {
		return api::IdAnswer {
			.answered = api::Answered::Refused,
			.record = std::nullopt,
			.looks = looks,
		};
	}
	return api::IdAnswer {
		.answered = api::Answered::Told,
		.record = impl_police_record(registry, other),
		.looks = looks,
	};
}

// returns a question from the officer to someone, about a place and time
static
auto impl_police_question(
	entt::entity const officer,
	entt::entity const other,
	csim::MemoryTopic const topic,
	api::Place const place,
	csim::CalendarTimestamp const at
) -> csim::ConversationQuestion
{
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Question,
		.plan = {},
	};
	content.question.topic = topic;
	content.report.actorCount = 1u;
	content.report.site = csim::police_site_of(place);
	content.report.timestamp = at;
	return csim::ConversationQuestion {
		.asker = officer,
		.asked = other,
		.content = content,
	};
}

static
auto impl_police_answered(
	csim::CommunicationAnswer const answer
) -> api::Answered
{
	switch (answer) {
		case csim::CommunicationAnswer::Told: return api::Answered::Told;
		case csim::CommunicationAnswer::Ignorant: return api::Answered::Ignorant;
		case csim::CommunicationAnswer::Refused: return api::Answered::Refused;
	}
	return api::Answered::Ignorant;
}

auto ImplPoliceOfficer::implAskWhatSeen(
	api::Seen const & who,
	api::Place const place,
	csim::CalendarTimestamp const at
) -> api::SightingAnswer
{
	api::SightingAnswer result {
		.answered = api::Answered::Unable,
		.who = { .looks = {}, .looksConfidence = 0u },
		.inside = false,
		.at = at,
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }

	// -- whether it will say, covering for a friend or not
	csim::CommunicationContent const answer = csim::character_crime_answer(
		implInfo.registry,
		impl_police_question(
			implOfficer,
			other,
			csim::MemoryTopic::Prowler,
			place,
			at
		)
	);
	result.answered = impl_police_answered(answer.question.answer);
	if (result.answered != api::Answered::Told) { return result; }

	// -- the sighting itself, as it remembers it
	auto const * const witness = (
		implInfo.registry.try_get<csim::CharacterComponentWitness>(other)
	);
	csim::CrimeNotice const * best = nullptr;
	// somewhere open to all, being about is nothing, only being up to
	//   something is worth telling
	csim::WorldSite const site = csim::police_site_of(place);
	bool const home = (
		csim::world_site_valid(site)
		&& csim::world_site_kind(site) == csim::WorldSiteKind::Home
	);
	if (witness) {
		for (csim::CrimeNotice const & notice : witness->notices) {
			bool const there = (
				notice.crime < csim::crimes().size()
				&& csim::crimes()[notice.crime].home.id == place.id
			);
			bool const worth = (
				home ? csim::crime_notice_telling(notice) : notice.suspicious
			);
			if (!there || !worth) { continue; }
			bool const better = (
				!best
				|| csim::crime_notice_worth(notice)
					> csim::crime_notice_worth(*best)
			);
			if (better) { best = &notice; }
		}
	}
	if (!best && !home) {
		result.answered = api::Answered::Ignorant;
		return result;
	}
	if (best) {
		result.who = csim::police_notice_description(*best);
		result.inside = best->inside;
		result.at = best->timestamp;
		return result;
	}

	// -- or only someone who asked about the house, a hunch
	csim::MemoryReportActor const & actor = answer.report.actors[0];
	result.at = answer.report.timestamp;
	if (actor.kind == csim::MemoryReportActorKind::Named) {
		result.who.suspected = actor.name;
		result.who.suspectedConfidence = 20u;
	}
	if (actor.kind == csim::MemoryReportActorKind::Looks) {
		result.who.looks = actor.looks;
		result.who.looksConfidence = 40u;
	}
	return result;
}

auto ImplPoliceOfficer::implAskWhereabouts(
	api::Seen const & who,
	std::optional<csim::CharacterName> const about,
	csim::CalendarTimestamp const at
) -> api::WhereaboutsAnswer
{
	api::WhereaboutsAnswer result {
		.answered = api::Answered::Unable,
		.place = std::nullopt,
		.at = at,
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }
	csim::ConversationQuestion question = impl_police_question(
		implOfficer,
		other,
		csim::MemoryTopic::Whereabouts,
		api::Place { 0u },
		at
	);
	question.content.report.site = std::nullopt;
	if (about) {
		question.content.report.actors[0] = csim::MemoryReportActor {
			.kind = csim::MemoryReportActorKind::Named,
			.name = *about,
			.looks = {},
		};
	}
	csim::CommunicationContent const answer = (
		csim::character_question_answer(implInfo.registry, question)
	);
	result.answered = impl_police_answered(answer.question.answer);
	if (result.answered == api::Answered::Told && answer.report.site) {
		result.place = csim::police_place_of(*answer.report.site);
		result.at = answer.report.timestamp;
	}
	return result;
}

// returns the persona the character knows by the name, if any
static
auto impl_police_known(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterName const name
) -> std::optional<csim::MemoryPersona>
{
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (!memory) { return std::nullopt; }
	return memory->personas().named(name);
}

// how well someone has to be known to say who they are close to, in percent
static constexpr u32 skImplPoliceKnowsWell = 10u;

// how strongly someone has to like another to count as a friend, and be drawn
//   to them to count as a partner
static constexpr i32 skImplPoliceFriend = 30;
static constexpr i32 skImplPolicePartner = 50;

auto ImplPoliceOfficer::implAskDescribe(
	api::Seen const & who,
	csim::CharacterName const about
) -> api::DescribeAnswer
{
	api::DescribeAnswer result {
		.answered = api::Answered::Unable,
		.looks = {},
		.confidence = 0u,
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }
	entt::registry const & registry = implInfo.registry;
	std::optional<csim::MemoryPersona> const known = (
		impl_police_known(registry, other, about)
	);
	result.answered = api::Answered::Ignorant;
	if (!known) { return result; }
	auto const & memory = registry.get<csim::CharacterComponentMemory>(other);
	csim::MemoryPersonaData const & data = memory.personas().data(*known);
	if (data.appearance.traits.count() == 0u) { return result; }
	result.answered = api::Answered::Told;
	result.looks = data.appearance.traits;
	result.confidence = static_cast<u8>(
		std::min<u32>(
			csim::memory_persona_familiarity_percent(data.familiarity) + 30u,
			100u
		)
	);
	return result;
}

auto ImplPoliceOfficer::implAskRelatives(
	api::Seen const & who,
	csim::CharacterName const about
) -> api::RelativesAnswer
{
	api::RelativesAnswer result {
		.answered = api::Answered::Unable,
		.relatives = {},
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }
	entt::registry const & registry = implInfo.registry;
	std::optional<csim::MemoryPersona> const known = (
		impl_police_known(registry, other, about)
	);
	result.answered = api::Answered::Ignorant;
	if (!known) { return result; }
	auto const & memory = registry.get<csim::CharacterComponentMemory>(other);
	u32 const familiar = csim::memory_persona_familiarity_percent(
		memory.personas().data(*known).familiarity
	);
	if (familiar < skImplPoliceKnowsWell) { return result; }

	// -- whoever it knows them to be close to, itself included
	for (csim::MemoryTie const & tie : memory.ties().ties()) {
		if (tie.from != *known) { continue; }
		if (tie.to.kind != csim::MemorySubjectKind::Person) { continue; }
		csim::MemoryPersona const to = tie.to.persona;
		std::optional<csim::CharacterName> const name = (
			to == csim::skMemoryPersonaSelf
			? std::optional { impl_police_name(registry, other) }
			: memory.personas().valid(to)
				? memory.personas().data(to).name
				: std::nullopt
		);
		if (!name) { continue; }
		std::optional<api::Relation> relation {};
		if (tie.kind == csim::MemoryTieKind::Household && tie.strength > 0) {
			relation = api::Relation::Family;
		}
		if (tie.kind == csim::MemoryTieKind::Attraction) {
			if (tie.strength >= skImplPolicePartner) {
				relation = api::Relation::Partner;
			}
		}
		if (tie.kind == csim::MemoryTieKind::Liking) {
			if (tie.strength >= skImplPoliceFriend) {
				relation = api::Relation::Friend;
			}
		}
		if (!relation) { continue; }
		bool const listed = std::ranges::any_of(
			result.relatives,
			[&](api::Relative const & relative) {
				return relative.name == *name;
			}
		);
		if (listed) { continue; }
		result.relatives.emplace_back(
			api::Relative { .name = *name, .relation = *relation }
		);
	}
	result.answered = api::Answered::Told;
	return result;
}

auto ImplPoliceOfficer::implAskWhoLooksLike(
	api::Seen const & who,
	csim::CharacterTraits const & looks
) -> api::LooksLikeAnswer
{
	api::LooksLikeAnswer result {
		.answered = api::Answered::Unable,
		.people = {},
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }
	std::optional<std::vector<csim::CharacterLooksLike>> const people = (
		csim::character_question_looks_like(
			implInfo.registry,
			other,
			implOfficer,
			looks
		)
	);
	if (!people) {
		result.answered = api::Answered::Refused;
		return result;
	}
	result.answered = (
		people->empty() ? api::Answered::Ignorant : api::Answered::Told
	);
	for (csim::CharacterLooksLike const & person : *people) {
		result.people.emplace_back(
			api::Acquaintance { .name = person.name, .looks = person.looks }
		);
	}
	return result;
}

auto ImplPoliceOfficer::implAskSawSomeoneLike(
	api::Seen const & who,
	csim::CharacterTraits const & looks,
	api::Place const place,
	csim::CalendarTimestamp const at
) -> api::SeenLikeAnswer
{
	api::SeenLikeAnswer result {
		.answered = api::Answered::Unable,
		.looks = {},
		.confidence = 0u,
		.name = std::nullopt,
		.at = at,
	};
	entt::entity const other = implWho(who);
	if (other == entt::null) { return result; }
	csim::WorldSite const site = csim::police_site_of(place);
	if (!csim::world_site_valid(site)) { return result; }
	std::optional<csim::CharacterSeenLike> const seen = (
		csim::character_question_seen_like(
			implInfo.registry,
			other,
			implOfficer,
			looks,
			site,
			at
		)
	);
	if (!seen) {
		result.answered = api::Answered::Refused;
		return result;
	}
	result.answered = (
		seen->looks.count() == 0u ? api::Answered::Ignorant : api::Answered::Told
	);
	result.looks = seen->looks;
	result.confidence = seen->confidence;
	result.name = seen->name;
	result.at = seen->at;
	return result;
}

// -----------------------------------------------------------------------------
// -- talking out loud
// -----------------------------------------------------------------------------

// returns a line of the police's kind
static
auto impl_police_line(
	csim::CommunicationPoliceKind const kind
) -> csim::CommunicationContent
{
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Police,
		.plan = {},
	};
	content.police.kind = kind;
	return content;
}

// returns the line about the one named
static
auto impl_police_line_about(
	csim::CommunicationContent content,
	std::optional<csim::CharacterName> const name,
	u32 const others = 0u
) -> csim::CommunicationContent
{
	if (!name) { return content; }
	content.report.actorCount = 1u;
	content.report.actors[0] = csim::MemoryReportActor {
		.kind = csim::MemoryReportActorKind::Named,
		.name = *name,
		.looks = {},
	};
	content.police.others = static_cast<u8>(std::min(others, 255u));
	return content;
}

auto ImplPoliceOfficer::implSay(
	entt::entity const speaker,
	entt::entity const addressee,
	csim::CommunicationContent const & content
) -> void
{
	ImplPoliceState & state = impl_police();
	u64 & free = state.talkFree[implOfficer];
	u64 const due = std::max(implInfo.timestamp.tick, free);
	free = due + skImplPoliceLineGap;
	state.lines.emplace_back(
		ImplPoliceLine {
			.officer = implOfficer,
			.speaker = speaker,
			.addressee = addressee,
			.content = content,
			.due = due,
		}
	);
}

auto ImplPoliceOfficer::implDoing(
	csim::OfficerDoing const doing,
	entt::entity const with,
	std::optional<csim::WorldSite> const at
) -> void
{
	csim::CharacterComponentOfficer & state = *implHeaded();
	state.doing = doing;
	state.with = with;
	state.doingAt = at;
	state.doingUntil = implInfo.timestamp + skImplPoliceDoing;
}

auto ImplPoliceOfficer::askId(api::Seen const & who) -> api::IdAnswer
{
	api::IdAnswer const answer = implAskId(who);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	implSay(implOfficer, other, impl_police_line(Kind::AskId));
	implSay(
		other,
		implOfficer,
		impl_police_line(answer.record ? Kind::ShowId : Kind::RefuseId)
	);
	return answer;
}

// returns the line an answer that wouldn't or couldn't be given comes to
static
auto impl_police_line_unknown(
	api::Answered const answered,
	csim::CommunicationPoliceKind const ignorant
) -> csim::CommunicationContent
{
	return impl_police_line(
		answered == api::Answered::Refused
		? csim::CommunicationPoliceKind::WontSay
		: ignorant
	);
}

auto ImplPoliceOfficer::askWhatSeen(
	api::Seen const & who,
	api::Place const place,
	csim::CalendarTimestamp const at
) -> api::SightingAnswer
{
	api::SightingAnswer const answer = implAskWhatSeen(who, place, at);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	csim::CommunicationContent asked = impl_police_line(Kind::AskSeen);
	asked.report.timestamp = at;
	implSay(implOfficer, other, asked);
	bool const saw = (
		answer.answered == api::Answered::Told
		&& (answer.who.looks.count() > 0u || answer.who.suspected)
	);
	if (!saw) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::SawNothing)
		);
		return answer;
	}
	csim::CommunicationContent said = impl_police_line_about(
		impl_police_line(Kind::Saw),
		answer.who.suspected
	);
	said.police.looks = answer.who.looks;
	implSay(other, implOfficer, said);
	return answer;
}

auto ImplPoliceOfficer::askWhereabouts(
	api::Seen const & who,
	std::optional<csim::CharacterName> const about,
	csim::CalendarTimestamp const at
) -> api::WhereaboutsAnswer
{
	api::WhereaboutsAnswer const answer = implAskWhereabouts(who, about, at);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	csim::CommunicationContent asked = (
		impl_police_line_about(impl_police_line(Kind::AskWhere), about)
	);
	asked.report.timestamp = at;
	implSay(implOfficer, other, asked);
	if (answer.answered != api::Answered::Told || !answer.place) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::DontKnow)
		);
		return answer;
	}
	csim::CommunicationContent said = impl_police_line(Kind::Where);
	said.report.site = csim::police_site_of(*answer.place);
	implSay(other, implOfficer, said);
	return answer;
}

auto ImplPoliceOfficer::askDescribe(
	api::Seen const & who,
	csim::CharacterName const about
) -> api::DescribeAnswer
{
	api::DescribeAnswer const answer = implAskDescribe(who, about);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	implSay(
		implOfficer,
		other,
		impl_police_line_about(impl_police_line(Kind::AskDescribe), about)
	);
	if (answer.answered != api::Answered::Told) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::DontKnow)
		);
		return answer;
	}
	csim::CommunicationContent said = impl_police_line(Kind::Describe);
	said.police.looks = answer.looks;
	implSay(other, implOfficer, said);
	return answer;
}

auto ImplPoliceOfficer::askRelatives(
	api::Seen const & who,
	csim::CharacterName const about
) -> api::RelativesAnswer
{
	api::RelativesAnswer const answer = implAskRelatives(who, about);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	implSay(
		implOfficer,
		other,
		impl_police_line_about(impl_police_line(Kind::AskRelatives), about)
	);
	if (answer.relatives.empty()) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::DontKnow)
		);
		return answer;
	}
	implSay(
		other,
		implOfficer,
		impl_police_line_about(
			impl_police_line(Kind::Relatives),
			answer.relatives[0].name,
			static_cast<u32>(answer.relatives.size() - 1u)
		)
	);
	return answer;
}

auto ImplPoliceOfficer::askWhoLooksLike(
	api::Seen const & who,
	csim::CharacterTraits const & looks
) -> api::LooksLikeAnswer
{
	api::LooksLikeAnswer const answer = implAskWhoLooksLike(who, looks);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	csim::CommunicationContent asked = impl_police_line(Kind::AskWhoLike);
	asked.police.looks = looks;
	implSay(implOfficer, other, asked);
	if (answer.people.empty()) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::DontKnow)
		);
		return answer;
	}
	implSay(
		other,
		implOfficer,
		impl_police_line_about(
			impl_police_line(Kind::Named),
			answer.people[0].name,
			static_cast<u32>(answer.people.size() - 1u)
		)
	);
	return answer;
}

auto ImplPoliceOfficer::askSawSomeoneLike(
	api::Seen const & who,
	csim::CharacterTraits const & looks,
	api::Place const place,
	csim::CalendarTimestamp const at
) -> api::SeenLikeAnswer
{
	api::SeenLikeAnswer const answer = (
		implAskSawSomeoneLike(who, looks, place, at)
	);
	entt::entity const other = implWho(who);
	if (answer.answered == api::Answered::Unable || other == entt::null) {
		return answer;
	}
	using Kind = csim::CommunicationPoliceKind;
	implDoing(csim::OfficerDoing::Talking, other);
	csim::CommunicationContent asked = impl_police_line(Kind::AskSeenLike);
	asked.police.looks = looks;
	asked.report.timestamp = at;
	implSay(implOfficer, other, asked);
	if (answer.answered != api::Answered::Told) {
		implSay(
			other,
			implOfficer,
			impl_police_line_unknown(answer.answered, Kind::SawNothing)
		);
		return answer;
	}
	csim::CommunicationContent said = (
		impl_police_line_about(impl_police_line(Kind::Saw), answer.name)
	);
	said.police.looks = answer.looks;
	implSay(other, implOfficer, said);
	return answer;
}

auto ImplPoliceOfficer::arrest(
	api::Seen const & who,
	u32 const caseId
) -> std::optional<api::Record>
{
	entt::registry const & registry = implInfo.registry;
	entt::entity const other = implWho(who);
	if (other == entt::null) { return std::nullopt; }
	bool const held = std::ranges::any_of(
		impl_police().custody,
		[&](csim::PoliceCustody const & custody) {
			return custody.entity == other;
		}
	);
	if (held) { return std::nullopt; }
	impl_police().custody.emplace_back(
		csim::PoliceCustody {
			.entity = other,
			.caseId = caseId,
			.until = std::nullopt,
			.since = implInfo.timestamp,
		}
	);
	return impl_police_record(registry, other);
}

auto ImplPoliceOfficer::radio(u32 const caseId, std::string text) -> void
{
	ImplPoliceState & state = impl_police();
	if (implPair >= state.pairs.size()) { return; }
	csim::CommsChannel const radio = state.pairs[implPair].radio;
	if (!csim::comms_channel_valid(radio)) { return; }
	state.radio.emplace_back(std::move(text));
	csim::CommunicationContent content {
		.kind = csim::CommunicationKind::Radio,
		.plan = {},
	};
	content.police = csim::CommunicationPolice {
		.kind = csim::CommunicationPoliceKind::Radio,
		.caseId = caseId,
		.note = static_cast<u32>(state.radio.size() - 1u),
	};
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = radio,
			.message = {
				.content = content,
				.sender = implOfficer,
				.timestamp = implInfo.timestamp,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = implInfo.worker,
		}
	);
}

// -----------------------------------------------------------------------------
// -- police bridge
// -----------------------------------------------------------------------------

auto csim::police_bridge_update(PoliceBridgeInfo const & info) -> void
{
	if (!police_station()) { return; }
	entt::registry & registry = info.registry;

	// -- every officer about, and those gone home out of whatever they were
	//   sent on
	std::vector<ImplPoliceOfficer> officers {};
	srat::slice<PolicePair const> const pairs = police_pairs();
	officers.reserve(pairs.size() * 2u);
	for (u32 pair = 0u; pair < pairs.size(); ++pair) {
		srat::array<entt::entity, 2> const both {{
			pairs[pair].field,
			pairs[pair].desk,
		}};
		for (entt::entity const officer : both) {
			if (!registry.valid(officer)) { continue; }
			if (!character_officer_on_shift(registry, officer, info.timestamp)) {
				impl_police_stop(registry, officer, info.timestamp);
				continue;
			}
			officers.emplace_back(info, officer, pair);
		}
	}
	std::vector<api::Officer *> handles {};
	for (ImplPoliceOfficer & officer : officers) {
		handles.emplace_back(&officer);
	}

	// -- and the police at work
	ImplPoliceStation station { info };
	logic::police_update(station, { handles.data(), handles.size() });

	// -- what officers and whoever they talk to say out loud, in turn
	std::erase_if(
		impl_police().lines,
		[&](ImplPoliceLine const & line) {
			if (line.due > info.timestamp.tick) { return false; }
			if (!registry.valid(line.speaker)) { return true; }
			speech_post(
				SpeechPostInfo {
					.action = SpeechAction {
						.content = line.content,
						.speaker = line.speaker,
						.addressee = line.addressee,
						.conversation = {},
						.position = (
							registry.get<CharacterComponentPosition>(line.speaker)
							.value
						),
						.range = skImplPoliceLineRange,
						.timestamp = info.timestamp,
						.duration = skImplPoliceLineLength,
					},
					.worker = info.worker,
				}
			);
			return true;
		}
	);
}

auto csim::police_judge(
	PoliceBridgeInfo const & info,
	u32 const caseId,
	logic::PoliceVerdict const verdict,
	std::optional<u32> const chosen
) -> void
{
	if (!police_station()) { return; }
	ImplPoliceStation station { info };
	std::optional<api::IdNumber> const accused = (
		logic::police_case_judge(station, caseId, verdict, chosen)
	);
	if (!accused) { return; }

	// -- against what really happened
	u32 const crime = police_case_crime(caseId);
	bool const right = (
		crime < crimes().size()
		&& crimes()[crime].thief == police_entity_of(*accused)
	);
	PoliceTruthTally & truth = impl_police().truth;
	if (verdict == logic::PoliceVerdict::Guilty) {
		truth.convictedRightly += right ? 1u : 0u;
	} else {
		truth.acquittedWrongly += right ? 1u : 0u;
	}
}
