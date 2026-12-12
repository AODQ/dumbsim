#include <sim/character-cult.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appointment.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-stalk.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between members thinking about their cult
static constexpr u64 skImplCultInterval = 20u;

// rank and devotion of new members
static constexpr u8 skImplCultRankStart = 20u;
static constexpr u8 skImplCultDevotionStart = 33u;

// devotion and rank from which members recruit
static constexpr u8 skImplCultRecruitDevotion = 30u;
static constexpr u8 skImplCultRecruitRank = 15u;

// what meetings and recruits do to rank and devotion
static constexpr i32 skImplCultRankAttended = 8;
static constexpr i32 skImplCultRankMissed = -10;
static constexpr i32 skImplCultRankRecruited = 15;
static constexpr i32 skImplCultDevotionAttended = 6;
static constexpr i32 skImplCultDevotionMissed = -2;
static constexpr i32 skImplCultDevotionPromoted = 10;

// rank of the inner circle
static constexpr u8 skImplCultRankInner = 60u;

// devotion from which members drop plans, sleep or work for a meeting
static constexpr u8 skImplCultDropsPlans = 30u;
static constexpr u8 skImplCultDropsSleep = 50u;
static constexpr u8 skImplCultDropsWork = 70u;

// first and last hour meetings start, and how long they are
static constexpr u32 skImplCultHourFirst = 18u;
static constexpr u32 skImplCultHourLast = 21u;
static constexpr csim::CalendarDuration skImplCultMeetingLength = (
	csim::calendar_hours(1u)
);

// time into a meeting from which it counts who is there
static constexpr csim::CalendarDuration skImplCultMeetingCounts = (
	csim::calendar_minutes(40u)
);

// time before a meeting at which members make up their mind
static constexpr csim::CalendarDuration skImplCultDecides = (
	csim::calendar_hours(12u)
);

// time set aside to get to a meeting
static constexpr csim::CalendarDuration skImplCultTravelMin = (
	csim::calendar_minutes(40u)
);
static constexpr csim::CalendarDuration skImplCultTravelMax = (
	csim::calendar_minutes(100u)
);

// time around a meeting that is best kept quiet
static constexpr csim::CalendarDuration skImplCultSecretTime = (
	csim::calendar_minutes(30u)
);

// time between targets, and after being turned down
static constexpr csim::CalendarDuration skImplCultTargetTime = (
	csim::calendar_days(1u)
);
static constexpr csim::CalendarDuration skImplCultRefusedTime = (
	csim::calendar_days(2u)
);

// time after which someone isn't worth any more trouble
static constexpr csim::CalendarDuration skImplCultGiveUpTime = (
	csim::calendar_days(12u)
);

// time until following someone again
static constexpr csim::CalendarDuration skImplCultFollowApart = (
	csim::calendar_hours(2u)
);

// liking of the recruiter, and familiarity, it takes to join or be hostile
static constexpr i32 skImplCultJoinLiking = 8;
static constexpr u32 skImplCultJoinFamiliar = 10u;
static constexpr i32 skImplCultHostileLiking = -8;

// allegiance and shyness it takes to ever join
static constexpr i32 skImplCultJoinNature = 85;

static
auto impl_cults() -> std::vector<csim::CultData> &
{
	static std::vector<csim::CultData> sCults {};
	return sCults;
}

// cults are numbered from one
static
auto impl_cult_data(csim::Cult const cult) -> csim::CultData &
{
	SRAT_ASSERT(cult.id > 0u && cult.id <= impl_cults().size());
	return impl_cults()[cult.id - 1u];
}

static
auto impl_cult_of(
	entt::registry const & registry,
	entt::entity const character
) -> csim::CharacterComponentCult const *
{
	if (!registry.valid(character)) { return nullptr; }
	auto const * const member = (
		registry.try_get<csim::CharacterComponentCult>(character)
	);
	return member && member->cult.id != 0u ? member : nullptr;
}

static
auto impl_cult_add(
	std::vector<entt::entity> & list,
	entt::entity const character
) -> void
{
	if (std::ranges::contains(list, character)) { return; }
	list.emplace_back(character);
}

static
auto impl_cult_shift(u8 & value, i32 const by) -> void
{
	value = static_cast<u8>(std::clamp(value + by, 0, 100));
}

static
auto impl_cult_news(
	csim::Cult const cult,
	csim::CalendarTimestamp const now,
	std::string const & text,
	entt::entity const member,
	entt::entity const other
) -> void
{
	impl_cult_data(cult).news.emplace_back(
		csim::CultNews {
			.timestamp = now,
			.text = text,
			.member = member,
			.other = other,
		}
	);
}

// returns the cult's meeting in the week
static
auto impl_cult_meeting_in(
	csim::Cult const cult,
	u64 const week,
	u64 const worldSeed
) -> csim::CultMeeting
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = week,
			.entity = cult.id,
			.tag = csim::hash_tag("cult-meeting"),
		}
	);
	u64 const weekday = (
		stream.nextU32Range(
			0u,
			static_cast<u32>(csim::skCalendarDaysPerWeek) - 1u
		)
	);
	u32 const hour = (
		stream.nextU32Range(skImplCultHourFirst, skImplCultHourLast)
	);
	SRAT_ASSERT(week > 0u);
	u64 const day = (
		week * csim::skCalendarDaysPerWeek
		+ weekday
		- csim::skCalendarFirstWeekday
	);
	csim::CalendarTimestamp const start = (
		csim::calendar_day_start(day)
		+ csim::calendar_hours(hour)
	);
	return { .start = start, .end = start + skImplCultMeetingLength };
}

static
auto impl_cult_persona(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> std::optional<csim::MemoryPersona>
{
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	return memory ? memory->personas().believedPersona(other) : std::nullopt;
}

// changes how much the character likes the other, if it knows them
static
auto impl_cult_feel(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const other,
	i32 const change,
	csim::CalendarTimestamp const now
) -> void
{
	std::optional<csim::MemoryPersona> const persona = (
		impl_cult_persona(registry, character, other)
	);
	if (!persona) { return; }
	registry.get<csim::CharacterComponentMemory>(character).tiesMut().change(
		csim::skMemoryPersonaSelf,
		*persona,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Cult,
			.change = static_cast<i8>(change),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

// lets the character know that someone is in a cult, to tell others about
static
auto impl_cult_expose(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryPersona const cultist,
	csim::CalendarTimestamp const now
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	if (!memory.personas().valid(cultist)) { return; }
	entt::entity const believed = memory.personas().data(cultist).believed;
	if (!registry.valid(believed)) { return; }
	csim::ZonePosition const place = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::MemoryEvent const event = csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = csim::MemoryAction::Cult,
			.actorCount = 1u,
			.actors = { believed, entt::null, entt::null },
			.place = place,
			.timestamp = now,
		}
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = csim::MemoryAction::Cult,
				.actorCount = 1u,
				.actors = {
					cultist,
					csim::skMemoryPersonaSentinel,
					csim::skMemoryPersonaSentinel,
				},
				.site = csim::world_site_at(place),
				.timestamp = now,
			},
			.perceived = UINT8_MAX,
			.salience = csim::memory_action_notability(csim::MemoryAction::Cult),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

// -----------------------------------------------------------------------------
// -- cult
// -----------------------------------------------------------------------------

auto csim::cult_create(CultCreateInfo const & createInfo) -> Cult
{
	entt::registry & registry = createInfo.registry;
	auto const & faith = (
		registry.get<CharacterComponentFaith>(createInfo.leader)
	);
	Cult const cult { impl_cults().size() + 1u };

	// -- which meets for the first time next week
	CultMeeting const meeting = (
		impl_cult_meeting_in(cult, 1u, createInfo.worldSeed)
	);
	impl_cults().emplace_back(
		CultData {
			.name = createInfo.name,
			.faith = faith.faith,
			.church = faith.church,
			.leader = createInfo.leader,
			.members = { createInfo.leader },
			.meeting = meeting,
			.news = {},
		}
	);
	CharacterComponentCult leader {};
	leader.cult = cult;
	leader.rank = 100u;
	leader.devotion = 100u;
	leader.meeting = meeting;
	registry.emplace_or_replace<CharacterComponentCult>(
		createInfo.leader,
		leader
	);
	return cult;
}

auto csim::cults() -> std::vector<Cult>
{
	std::vector<Cult> all {};
	for (u64 id = 1u; id <= impl_cults().size(); ++id) {
		all.emplace_back(Cult { id });
	}
	return all;
}

auto csim::cult_data(Cult const cult) -> CultData const &
{
	return impl_cult_data(cult);
}

auto csim::cults_clear() -> void
{
	impl_cults().clear();
}

// -----------------------------------------------------------------------------
// -- winning people over
// -----------------------------------------------------------------------------

auto csim::character_cult_after(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	CharacterComponentCult const * const member = (
		impl_cult_of(registry, character)
	);
	return member && member->target == other;
}

auto csim::character_cult_ready(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	std::optional<MemoryPersona> const persona = (
		impl_cult_persona(registry, character, other)
	);
	if (!persona) { return false; }
	auto const & memory = registry.get<CharacterComponentMemory>(character);
	i32 const familiar = static_cast<i32>(
		memory_persona_familiarity_percent(
			memory.personas().data(*persona).familiarity
		)
	);

	// -- and what it believes in
	std::optional<MemorySubject> const believes = (
		memory.favoriteOf(*persona, MemorySubjectKind::Faith)
	);
	CharacterComponentCult const * const member = (
		impl_cult_of(registry, character)
	);
	bool const fits = (
		member
		&& believes == MemorySubject { impl_cult_data(member->cult).faith }
	);
	if (!fits) { return false; }

	// -- the less patient the sooner
	i32 const patience = (
		character_personality_base(registry, character).patience
	);
	return (
		familiar >= 6 + patience / 8
		&& memory.liking(*persona) >= 5 + patience / 12
	);
}

// lets the target join, along with the recruiter
static
auto impl_cult_join(
	csim::CharacterCultInviteInfo const & inviteInfo,
	csim::CharacterComponentCult & recruiter
) -> void
{
	entt::registry & registry = inviteInfo.registry;
	entt::entity const target = inviteInfo.target;
	csim::CalendarTimestamp const now = inviteInfo.timestamp;
	auto & joined = registry.get<csim::CharacterComponentCult>(target);
	joined.cult = recruiter.cult;
	joined.rank = skImplCultRankStart;
	joined.devotion = skImplCultDevotionStart;
	joined.recruiter = inviteInfo.recruiter;
	joined.joined = now;
	joined.meeting = recruiter.meeting;
	joined.nextTarget = now + skImplCultRefusedTime;
	impl_cult_add(joined.fellows, inviteInfo.recruiter);
	impl_cult_add(recruiter.fellows, target);
	impl_cult_data(recruiter.cult).members.emplace_back(target);
	impl_cult_news(
		recruiter.cult,
		now,
		"won over",
		inviteInfo.recruiter,
		target
	);

	// -- which brings them close
	impl_cult_feel(registry, target, inviteInfo.recruiter, 50, now);
	impl_cult_feel(registry, inviteInfo.recruiter, target, 50, now);
	impl_cult_feel(
		registry,
		target,
		impl_cult_data(recruiter.cult).leader,
		15,
		now
	);

	// -- and is rewarded
	bool const leads = (
		impl_cult_data(recruiter.cult).leader == inviteInfo.recruiter
	);
	if (leads) { return; }
	impl_cult_shift(recruiter.rank, skImplCultRankRecruited);
}

auto csim::character_cult_invite(
	CharacterCultInviteInfo const & inviteInfo
) -> void
{
	entt::registry & registry = inviteInfo.registry;
	entt::entity const asks = inviteInfo.recruiter;
	entt::entity const target = inviteInfo.target;
	CalendarTimestamp const now = inviteInfo.timestamp;
	auto & recruiter = registry.get<CharacterComponentCult>(asks);
	if (recruiter.cult.id == 0u) { return; }
	impl_cult_add(recruiter.tried, target);
	recruiter.target = entt::null;
	recruiter.nextTarget = now + skImplCultRefusedTime;

	// -- already in a cult, which is nobody's business
	auto * const own = registry.try_get<CharacterComponentCult>(target);
	if (!own) { return; }
	if (own->cult == recruiter.cult) {
		impl_cult_add(own->fellows, asks);
		impl_cult_add(recruiter.fellows, target);
		return;
	}
	std::optional<MemoryPersona> const persona = (
		impl_cult_persona(registry, target, asks)
	);
	if (!persona) { return; }
	if (own->cult.id != 0u) {
		impl_cult_add(own->rivals, asks);
		impl_cult_feel(registry, target, asks, -60, now);
		impl_cult_news(recruiter.cult, now, "asked a rival", asks, target);
		return;
	}

	// -- can't stand them
	auto & memory = registry.get<CharacterComponentMemory>(target);
	i32 const liking = memory.liking(*persona);
	if (liking <= skImplCultHostileLiking) {
		impl_cult_feel(registry, target, asks, -40, now);
		impl_cult_feel(registry, asks, target, -40, now);
		memory.irritate(*persona, 40, MemoryAction::Cult, now);
		impl_cult_expose(registry, target, *persona, now);
		impl_cult_news(recruiter.cult, now, "made an enemy of", asks, target);
		return;
	}

	// -- or the type to join, if it trusts them
	CharacterPersonality const personality = (
		character_personality_base(registry, target)
	);
	i32 const nature = personality.allegiance + 100 - personality.bluntness;
	u32 const familiar = memory_persona_familiarity_percent(
		memory.personas().data(*persona).familiarity
	);
	auto const * const faith = (
		registry.try_get<CharacterComponentFaith>(target)
	);
	bool const joins = (
		liking >= skImplCultJoinLiking
		&& familiar >= skImplCultJoinFamiliar
		&& nature >= skImplCultJoinNature
		&& faith
		&& faith->faith == impl_cult_data(recruiter.cult).faith
	);
	if (joins) {
		impl_cult_join(inviteInfo, recruiter);
		return;
	}

	// -- or just isn't interested
	impl_cult_feel(registry, target, asks, -8, now);
	impl_cult_expose(registry, target, *persona, now);
	impl_cult_news(recruiter.cult, now, "was turned down by", asks, target);
}

auto csim::character_cult_line_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<CultLine>
{
	entt::registry const & registry = pickInfo.registry;
	CharacterComponentCult const * const member = (
		impl_cult_of(registry, pickInfo.speaker)
	);
	if (!member) { return std::nullopt; }

	// -- only among themselves
	for (entt::entity const other : pickInfo.participants) {
		bool const trusted = (
			other == pickInfo.speaker
			|| other == member->target
			|| std::ranges::contains(member->fellows, other)
		);
		if (!trusted) { return std::nullopt; }
	}
	bool const there = (
		std::ranges::contains(pickInfo.participants, member->target)
	);

	// -- ask someone to join
	bool const asks = (
		there
		&& character_cult_ready(registry, pickInfo.speaker, member->target)
	);
	if (asks) {
		return CultLine {
			.content = { .kind = CommunicationKind::Recruit, .plan = {} },
			.addressee = member->target,
		};
	}

	// -- or tell about the next meeting
	bool const coming = (
		member->meeting && pickInfo.timestamp < member->meeting->start
	);
	if (there || !coming) { return std::nullopt; }
	for (entt::entity const other : pickInfo.participants) {
		if (other == pickInfo.speaker) { continue; }
		if (std::ranges::contains(member->told, other)) { continue; }
		return CultLine {
			.content = {
				.kind = CommunicationKind::Gathering,
				.plan = {
					.region = impl_cult_data(member->cult).church,
					.start = member->meeting->start,
					.end = member->meeting->end,
				},
			},
			.addressee = other,
		};
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- cult systems
// -----------------------------------------------------------------------------

// lets the member know of the meeting, unless it knows of a later one
static
auto impl_cult_meeting_learn(
	csim::CharacterComponentCult & member,
	csim::CultMeeting const & meeting
) -> void
{
	if (member.meeting && member.meeting->start >= meeting.start) { return; }
	member.meeting = meeting;
	member.attends.reset();
	member.skipsWork = false;
	member.told.clear();
}

// follows up on what members said to each other
static
auto impl_cult_lines_settle(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	if (now.tick == 0u) { return; }
	csim::CalendarTimestamp const previous = (
		now - csim::CalendarDuration { 1u }
	);
	for (csim::SpeechAction const & action : csim::speech_log_at(previous)) {
		bool const known = (
			registry.valid(action.speaker) && registry.valid(action.addressee)
		);
		if (!known) { continue; }
		if (action.content.kind == csim::CommunicationKind::Recruit) {
			csim::character_cult_invite(
				csim::CharacterCultInviteInfo {
					.registry = registry,
					.recruiter = action.speaker,
					.target = action.addressee,
					.timestamp = now,
				}
			);
		}
		if (action.content.kind != csim::CommunicationKind::Gathering) {
			continue;
		}
		auto & teller = (
			registry.get<csim::CharacterComponentCult>(action.speaker)
		);
		auto & told = (
			registry.get<csim::CharacterComponentCult>(action.addressee)
		);
		impl_cult_add(teller.told, action.addressee);
		if (told.cult != teller.cult) { continue; }
		impl_cult_meeting_learn(
			told,
			csim::CultMeeting {
				.start = action.content.plan.start,
				.end = action.content.plan.end,
			}
		);
	}
}

// lets the leader take note of who came, and announce the next meeting
static
auto impl_cult_meeting_settle(
	entt::registry & registry,
	csim::Cult const cult,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	csim::CultData & data = impl_cult_data(cult);
	csim::CultMeeting const met = data.meeting;
	u64 const week = std::max(
		csim::calendar_week_index(met.start),
		csim::calendar_week_index(now)
	);
	data.meeting = impl_cult_meeting_in(cult, week + 1u, worldSeed);

	// -- who is there
	auto const inside = [&](entt::entity const character) {
		return csim::zone_region_contains(
			data.church,
			registry.get<csim::CharacterComponentPosition>(character).value
		);
	};
	std::vector<entt::entity> there {};
	std::vector<entt::entity> rivals {};
	for (entt::entity const character : data.members) {
		if (inside(character)) { there.emplace_back(character); }
	}
	for (csim::Cult const other : csim::cults()) {
		if (other == cult) { continue; }
		for (entt::entity const character : impl_cult_data(other).members) {
			if (inside(character)) { rivals.emplace_back(character); }
		}
	}
	impl_cult_news(
		cult,
		now,
		(
			"met, "
			+ std::to_string(there.size())
			+ " of "
			+ std::to_string(data.members.size())
			+ " came"
		),
		data.leader,
		entt::null
	);

	// -- everything they know between them
	std::vector<entt::entity> knownRivals = rivals;
	for (entt::entity const character : there) {
		auto const & member = (
			registry.get<csim::CharacterComponentCult>(character)
		);
		for (entt::entity const rival : member.rivals) {
			impl_cult_add(knownRivals, rival);
		}
	}

	for (entt::entity const character : data.members) {
		auto & member = registry.get<csim::CharacterComponentCult>(character);
		bool const leads = character == data.leader;
		bool const came = std::ranges::contains(there, character);
		bool const knew = (
			member.meeting && member.meeting->start == met.start
		);
		if (leads) { impl_cult_meeting_learn(member, data.meeting); }
		if (!came) {
			// -- the leader doesn't know who was never told
			if (!leads) {
				impl_cult_shift(member.rank, skImplCultRankMissed);
			}
			if (!leads && knew) {
				impl_cult_shift(member.devotion, skImplCultDevotionMissed);
			}
			continue;
		}

		// -- those who came rise
		bool const inner = member.rank >= skImplCultRankInner;
		if (!leads) {
			impl_cult_shift(member.rank, skImplCultRankAttended);
			impl_cult_shift(member.devotion, skImplCultDevotionAttended);
		}
		bool const promoted = !inner && member.rank >= skImplCultRankInner;
		if (promoted) {
			impl_cult_shift(member.devotion, skImplCultDevotionPromoted);
		}
		for (entt::entity const fellow : there) {
			if (fellow != character) { impl_cult_add(member.fellows, fellow); }
		}
		impl_cult_meeting_learn(member, data.meeting);

		// -- and learn who to look out for
		for (entt::entity const rival : knownRivals) {
			if (std::ranges::contains(member.rivals, rival)) { continue; }
			member.rivals.emplace_back(rival);
			impl_cult_feel(registry, character, rival, -20, now);
		}
	}
}

// makes up the member's mind about the next meeting, and puts it on its agenda
static
auto impl_cult_meeting_decide(
	entt::registry & registry,
	entt::entity const character,
	csim::CharacterComponentCult & member,
	csim::CalendarTimestamp const now
) -> void
{
	// -- soon enough
	if (!member.meeting || member.attends) { return; }
	csim::CultMeeting const meeting = *member.meeting;
	if (now + skImplCultDecides < meeting.start) { return; }
	if (now >= meeting.start) { return; }

	// -- what it would have to drop
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	u8 needed = 0u;
	bool work = false;
	for (csim::CharacterAgendaEntry const & entry : agenda.entries()) {
		bool const inWay = (
			entry.start < meeting.end && meeting.start < entry.end
		);
		if (!inWay) { continue; }
		switch (entry.purpose) {
			case csim::CharacterAgendaPurpose::Work:
			case csim::CharacterAgendaPurpose::Investigate:
			case csim::CharacterAgendaPurpose::Jail:
				needed = std::max(needed, skImplCultDropsWork);
				work = true;
				break;
			case csim::CharacterAgendaPurpose::Sleep:
				needed = std::max(needed, skImplCultDropsSleep);
				break;
			case csim::CharacterAgendaPurpose::Meet:
			case csim::CharacterAgendaPurpose::Dinner:
			case csim::CharacterAgendaPurpose::Worship:
			case csim::CharacterAgendaPurpose::Play:
			case csim::CharacterAgendaPurpose::Shop:
			case csim::CharacterAgendaPurpose::Stock:
			case csim::CharacterAgendaPurpose::Lunch:
				needed = std::max(needed, skImplCultDropsPlans);
				break;
			// -- nothing that matters
			case csim::CharacterAgendaPurpose::Eat:
			case csim::CharacterAgendaPurpose::Visit:
			case csim::CharacterAgendaPurpose::Stroll:
			case csim::CharacterAgendaPurpose::Watch:
			case csim::CharacterAgendaPurpose::Errand:
			case csim::CharacterAgendaPurpose::Follow:
			case csim::CharacterAgendaPurpose::Gather:
			case csim::CharacterAgendaPurpose::Wander:
			case csim::CharacterAgendaPurpose::Rob:
			case csim::CharacterAgendaPurpose::Flee:
			case csim::CharacterAgendaPurpose::Case:
			case csim::CharacterAgendaPurpose::Peek:
			case csim::CharacterAgendaPurpose::Deliver:
			case csim::CharacterAgendaPurpose::Fetch:
				break;
		}
	}
	u8 const devotion = std::max(
		member.devotion,
		member.rank >= skImplCultRankInner ? member.rank : u8 { 0u }
	);
	member.attends = devotion >= needed;
	if (!*member.attends) { return; }

	// -- goes, and keeps quiet about it
	member.skipsWork = work;
	// with time to get there
	csim::CalendarDuration const travel = std::clamp(
		csim::character_agenda_travel_estimate(
			registry.get<csim::CharacterComponentPosition>(character).value,
			impl_cult_data(member.cult).church,
			registry.get<csim::CharacterComponentMovement>(character).speed
		),
		skImplCultTravelMin,
		skImplCultTravelMax
	);
	csim::CalendarTimestamp const leaves {
		std::max(
			now.tick + 1u,
			meeting.start.tick - std::min(meeting.start.tick, travel.ticks)
		)
	};
	agenda.clear(leaves, meeting.end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Gather,
			.region = impl_cult_data(member.cult).church,
			.start = std::min(leaves, meeting.start),
			.end = meeting.end,
		}
	);
	SRAT_ASSERT(added);
	registry.get<csim::CharacterComponentMemory>(character).whereaboutsMut()
		.recordSecret(
			csim::MemorySecret {
				.kind = csim::MemorySecretKind::Cult,
				.from = {
					meeting.start.tick
					- std::min(meeting.start.tick, skImplCultSecretTime.ticks)
				},
				.to = meeting.end + skImplCultSecretTime,
				.hiddenFrom = csim::skMemoryPersonaSentinel,
			}
		);
}

// picks someone to win over, the best friend of the same faith, or anyone who
//   might turn out to be
static
auto impl_cult_target_pick(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterComponentCult const & member,
	csim::CalendarTimestamp const now
) -> entt::entity
{
	std::vector<entt::entity> unknown {};
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(character)
	);
	csim::MemorySubject const faith { impl_cult_data(member.cult).faith };
	entt::entity best = entt::null;
	i32 most = INT32_MIN;
	for (csim::MemoryPersona const persona : memory.personas().personas()) {
		// -- someone it doesn't know where they stand
		csim::MemoryPersonaData const & data = memory.personas().data(persona);
		entt::entity const other = data.believed;
		bool const open = (
			other != entt::null
			&& registry.valid(other)
			&& !std::ranges::contains(member.tried, other)
			&& !std::ranges::contains(member.fellows, other)
			&& !std::ranges::contains(member.rivals, other)
		);
		if (!open) { continue; }
		i32 const liking = memory.liking(persona);
		if (liking <= skImplCultHostileLiking) { continue; }
		std::optional<csim::MemorySubject> const believes = (
			memory.favoriteOf(persona, csim::MemorySubjectKind::Faith)
		);
		if (believes != faith) {
			if (!believes) { unknown.emplace_back(other); }
			continue;
		}
		i32 const score = liking + static_cast<i32>(
			csim::memory_persona_familiarity_percent(data.familiarity)
		);
		if (score <= most) { continue; }
		best = other;
		most = score;
	}
	if (best != entt::null || unknown.empty()) { return best; }
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = now.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("cult-target"),
		}
	);
	return unknown[
		stream.nextU32Range(0u, static_cast<u32>(unknown.size()))
	];
}

// lets the member go about winning someone over
static
auto impl_cult_recruit(
	entt::registry & registry,
	entt::entity const character,
	csim::CharacterComponentCult & member,
	csim::CalendarTimestamp const now
) -> void
{
	bool const leads = impl_cult_data(member.cult).leader == character;
	bool const recruits = (
		leads
		|| (
			member.devotion >= skImplCultRecruitDevotion
			&& member.rank >= skImplCultRecruitRank
		)
	);
	if (!recruits) { return; }
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);

	// -- someone not worth it after all
	if (member.target != entt::null) {
		std::optional<csim::MemoryPersona> const persona = (
			registry.valid(member.target)
			? memory.personas().believedPersona(member.target)
			: std::nullopt
		);
		std::optional<csim::MemorySubject> const believes = (
			persona
			? memory.favoriteOf(*persona, csim::MemorySubjectKind::Faith)
			: std::nullopt
		);
		csim::MemorySubject const faith { impl_cult_data(member.cult).faith };
		bool const unfit = believes && *believes != faith;
		bool const over = (
			!persona
			|| unfit
			|| memory.liking(*persona) <= skImplCultHostileLiking
			|| now > member.targetSince + skImplCultGiveUpTime
		);
		if (over) {
			impl_cult_add(member.tried, member.target);
			member.target = entt::null;
			member.nextTarget = now + (
				unfit ? csim::calendar_hours(1u) : skImplCultTargetTime
			);
		}
	}

	// -- someone new
	if (member.target == entt::null && now >= member.nextTarget) {
		member.target = impl_cult_target_pick(
			registry,
			character,
			member,
			now
		);
		member.targetSince = now;
		member.nextTarget = now + csim::calendar_hours(2u);
	}

	// -- keeps an eye on them
	auto * const watch = (
		registry.try_get<csim::CharacterComponentWatch>(character)
	);
	if (watch) { watch->pinned = member.target; }
	if (member.target == entt::null) {
		memory.whereaboutsMut().pin(std::nullopt);
		return;
	}
	memory.whereaboutsMut().pin(
		memory.personas().believedPersona(member.target)
	);
	if (now < member.nextFollow) { return; }
	bool const seeks = csim::character_stalk_seek(
		csim::CharacterStalkSeekInfo {
			.registry = registry,
			.character = character,
			.target = member.target,
			.timestamp = now,
		}
	);
	if (seeks) { member.nextFollow = now + skImplCultFollowApart; }
}

static
auto impl_cults_update(
	csim::ScheduleSystemContext const & context,
	u64 const worldSeed
) -> void
{
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	if (impl_cults().empty()) { return; }
	impl_cult_lines_settle(registry, now);

	// -- people who overheard something
	auto const memories = registry.view<csim::CharacterComponentMemory>();
	for (entt::entity const character : memories) {
		auto & memory = (
			memories.get<csim::CharacterComponentMemory>(character)
		);
		for (
			csim::MemoryPersona const cultist
			: memory.whereaboutsMut().cultistsTake()
		) {
			if (impl_cult_of(registry, character)) { continue; }
			impl_cult_expose(registry, character, cultist, now);
		}
	}

	for (csim::Cult const cult : csim::cults()) {
		// -- coworkers miss whoever is at a meeting instead
		csim::CultMeeting const meeting = impl_cult_data(cult).meeting;
		bool const starts = (
			now == meeting.start + csim::character_appointment_grace(
				skImplCultMeetingLength
			)
		);
		for (entt::entity const character : impl_cult_data(cult).members) {
			auto const & member = (
				registry.get<csim::CharacterComponentCult>(character)
			);
			bool const skips = (
				starts
				&& member.skipsWork
				&& member.meeting
				&& member.meeting->start == meeting.start
			);
			if (skips) {
				csim::character_work_absence_notice(registry, character, now);
			}
		}

		// -- meet
		if (now >= meeting.start + skImplCultMeetingCounts) {
			impl_cult_meeting_settle(registry, cult, now, worldSeed);
		}

		// -- every member, awake
		for (entt::entity const character : impl_cult_data(cult).members) {
			u64 const stagger = now.tick + entt::to_integral(character);
			if (stagger % skImplCultInterval != 0u) { continue; }
			auto & member = (
				registry.get<csim::CharacterComponentCult>(character)
			);
			impl_cult_meeting_decide(registry, character, member, now);
			impl_cult_recruit(registry, character, member, now);
		}
	}
}

auto csim::characters_cult_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 19> const sections {{
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentFaith>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentCult>(),
		schedule_section_write<Cult>(),
		schedule_section_write<MemoryEvent>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-cult",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				impl_cults_update(context, worldSeed);
			},
		}
	);
}
