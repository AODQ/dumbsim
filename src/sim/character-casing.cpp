#include <sim/character-casing.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>
#include <sim/house.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <cstdlib>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// longest someone is tailed
static constexpr csim::CalendarDuration skImplCasingTailLength = (
	csim::calendar_hours(3u)
);

// hours of the day people are tailed between
static constexpr u32 skImplCasingTailHourFirst = 9u;
static constexpr u32 skImplCasingTailHourLast = 22u;

// liking from which someone is left alone
static constexpr i32 skImplCasingFriend = 25;

// ticks out of sight after which someone must have gone in, how close to the
//   door they were, and how close whoever tails them has to be
static constexpr u64 skImplCasingGoneTicks = 12u;
static constexpr i32 skImplCasingDoorNear = 2;
static constexpr i32 skImplCasingTailNear = 10;

// a visit, the end of which is spent looking in
static constexpr csim::CalendarDuration skImplCasingVisit = (
	csim::calendar_minutes(60u)
);
static constexpr csim::CalendarDuration skImplCasingPeek = (
	csim::calendar_minutes(10u)
);

// time between visits, and how far ahead they are planned
static constexpr csim::CalendarDuration skImplCasingVisitsApart = (
	csim::calendar_hours(3u)
);
static constexpr u64 skImplCasingAheadHours = 24u;

// one last look
static constexpr csim::CalendarDuration skImplCasingFinalLook = (
	csim::calendar_minutes(40u)
);

// tiles from the door anyone coming or going is at
static constexpr i32 skImplCasingComing = 3;

// ticks it takes to get a good look
static constexpr u32 skImplCasingSettled = 3u;

// ticks between looking around elsewhere, and in through a window
static constexpr u64 skImplCasingLookInterval = 20u;
static constexpr u64 skImplCasingPeekInterval = 5u;

// hours people are asleep when there is nobody to be seen
static constexpr u32 skImplCasingNightFirst = 23u;
static constexpr u32 skImplCasingNightLast = 5u;

// how far ahead a time to break in is looked for, and how finely
static constexpr u64 skImplCasingSlotAhead = 60u;
static constexpr csim::CalendarDuration skImplCasingSlotStep = (
	csim::calendar_minutes(30u)
);
static constexpr csim::CalendarDuration skImplCasingSlotLength = (
	csim::calendar_hours(2u)
);

static
auto impl_casing_distance(i32v2 const a, i32v2 const b) -> i32
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

static
auto impl_casing_position(
	entt::registry const & registry,
	entt::entity const character
) -> csim::ZonePosition
{
	return registry.get<csim::CharacterComponentPosition>(character).value;
}

static
auto impl_casing_unconscious(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	return (
		activity && csim::character_activity_unconscious(activity->kind)
	);
}

static
auto impl_casing_stream(
	csim::CharacterCasingInfo const & info,
	u64 const tag
) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = info.worldSeed,
			.time = info.timestamp.tick,
			.entity = entt::to_integral(info.thief),
			.tag = tag,
		}
	);
}

static
auto impl_casing_burglar(
	csim::CharacterCasingInfo const & info
) -> csim::CharacterComponentBurglar &
{
	return info.registry.get<csim::CharacterComponentBurglar>(info.thief);
}

static
auto impl_casing_agenda(
	csim::CharacterCasingInfo const & info
) -> csim::CharacterComponentAgenda &
{
	return info.registry.get<csim::CharacterComponentAgenda>(info.thief);
}

// returns true if both live together
static
auto impl_casing_household(
	entt::registry const & registry,
	entt::entity const a,
	entt::entity const b
) -> bool
{
	auto const * const homeA = (
		registry.try_get<csim::CharacterComponentHousehold>(a)
	);
	auto const * const homeB = (
		registry.try_get<csim::CharacterComponentHousehold>(b)
	);
	return homeA && homeB && homeA->household.id == homeB->household.id;
}

static
auto impl_casing_visit_purpose(
	csim::CharacterAgendaPurpose const purpose
) -> bool
{
	return (
		purpose == csim::CharacterAgendaPurpose::Case
		|| purpose == csim::CharacterAgendaPurpose::Peek
	);
}

// returns true if there is nothing the thief wouldn't drop, sleep included
static
auto impl_casing_free(
	csim::CharacterComponentAgenda const & agenda,
	csim::CalendarTimestamp const start,
	csim::CalendarTimestamp const end
) -> bool
{
	return std::ranges::none_of(
		agenda.entries(),
		[&](csim::CharacterAgendaEntry const & entry) {
			bool const inWay = entry.start < end && start < entry.end;
			return (
				inWay
				&& entry.purpose != csim::CharacterAgendaPurpose::Sleep
				&& !impl_casing_visit_purpose(entry.purpose)
				&& !csim::character_agenda_purpose_casual(entry.purpose)
			);
		}
	);
}

static
auto impl_casing_log(
	csim::CharacterCasingInfo const & info,
	csim::CrimeStep const step,
	entt::entity const about
) -> void
{
	csim::crime_log_add(
		csim::CrimeLogEntry {
			.step = step,
			.who = info.thief,
			.about = about,
			.timestamp = info.timestamp,
		}
	);
}

// -----------------------------------------------------------------------------
// -- tailing
// -----------------------------------------------------------------------------

auto csim::casing_target_pick(
	CharacterCasingInfo const & info
) -> entt::entity
{
	// -- out and about, during the day
	entt::registry const & registry = info.registry;
	u32 const hour = calendar_date(info.timestamp).hour;
	bool const late = (
		hour < skImplCasingTailHourFirst || hour > skImplCasingTailHourLast
	);
	auto const * const activity = (
		registry.try_get<CharacterComponentActivity>(info.thief)
	);
	bool const busy = (
		(activity && activity->kind != CharacterActivityKind::Idle)
		|| registry.get<CharacterComponentFollow>(info.thief).target
			!= entt::null
	);
	if (late || busy) { return entt::null; }

	// -- whoever it likes the least, or anyone at all
	auto const & memory = registry.get<CharacterComponentMemory>(info.thief);
	SampleStream stream = impl_casing_stream(info, hash_tag("casing-target"));
	entt::entity best = entt::null;
	i32 most = INT32_MIN;
	for (
		entt::entity const other
		: registry.get<CharacterComponentPerception>(info.thief)
			.visibleCharacters()
	) {
		std::optional<WorldSite> const site = (
			world_site_at(impl_casing_position(registry, other))
		);
		bool const about = (
			!site || world_site_kind(*site) == WorldSiteKind::Meeting
		);
		bool const fits = (
			about
			&& registry.all_of<CharacterComponentHousehold>(other)
			&& !impl_casing_household(registry, info.thief, other)
			&& !impl_casing_unconscious(registry, other)
		);
		if (!fits) { continue; }
		std::optional<MemoryPersona> const persona = (
			memory.personas().believedPersona(other)
		);
		i32 const liking = persona ? memory.liking(*persona) : 0;
		if (liking >= skImplCasingFriend) { continue; }
		i32 const score = (
			static_cast<i32>(stream.nextU32Range(0u, 40u)) - liking
		);
		if (score <= most) { continue; }
		best = other;
		most = score;
	}
	return best;
}

auto csim::casing_tail_start(
	CharacterCasingInfo const & info,
	entt::entity const target
) -> void
{
	// -- drops everything
	entt::registry & registry = info.registry;
	auto const & talk = (
		registry.get<CharacterComponentConversation>(info.thief)
	);
	if (talk.conversation.id != 0u) {
		character_conversation_exit(registry, info.thief);
	}
	character_path_set(registry, info.thief, {});

	// -- and goes after them
	auto & burglar = impl_casing_burglar(info);
	burglar = {};
	burglar.stage = BurglarStage::Tailing;
	burglar.target = target;
	burglar.since = info.timestamp;
	registry.get<CharacterComponentFollow>(info.thief) = (
		CharacterComponentFollow {
			.target = target,
			.until = info.timestamp + skImplCasingTailLength,
			.lastSeen = info.timestamp,
			.lastPosition = impl_casing_position(registry, target),
			.shirks = true,
		}
	);
	registry.get<CharacterComponentWatch>(info.thief).pinned = target;
	impl_casing_log(info, CrimeStep::Tailing, target);
}

auto csim::casing_tail_update(
	CharacterCasingInfo const & info
) -> CasingTail
{
	entt::registry const & registry = info.registry;
	auto & burglar = impl_casing_burglar(info);
	auto const & follow = registry.get<CharacterComponentFollow>(info.thief);
	bool const following = follow.target == burglar.target;
	CasingTail const otherwise = (
		following ? CasingTail::Following : CasingTail::Lost
	);

	// -- out of sight
	bool const gone = (
		info.timestamp.tick > follow.lastSeen.tick + skImplCasingGoneTicks
	);
	if (!gone || !follow.lastPosition) { return otherwise; }

	// -- through a door close by, as far as it could see
	ZonePosition const at = impl_casing_position(registry, info.thief);
	ZonePosition const last = *follow.lastPosition;
	House const * const house = house_door_near(last, skImplCasingDoorNear);
	bool const near = (
		at.zone.id == last.zone.id
		&& impl_casing_distance(at.position, last.position)
			<= skImplCasingTailNear
	);
	if (!house || !near) { return otherwise; }

	// -- which isn't its own
	auto const * const home = (
		registry.try_get<CharacterComponentHousehold>(info.thief)
	);
	bool const own = home && household_home(home->household) == house->site;
	if (own) { return otherwise; }
	burglar.belief.site = house->site;
	return CasingTail::FoundHome;
}

// -----------------------------------------------------------------------------
// -- visits
// -----------------------------------------------------------------------------

// plans to stand about the house, and look inside at the end
static
auto impl_casing_visit_add(
	csim::CharacterCasingInfo const & info,
	csim::House const & house,
	csim::CalendarTimestamp const start,
	csim::CalendarDuration const length
) -> void
{
	auto & agenda = impl_casing_agenda(info);
	csim::CalendarTimestamp const end = start + length;
	csim::CalendarTimestamp const middle = end - skImplCasingPeek;
	agenda.clear(start, end);
	bool const watches = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Case,
			.region = house.lookout,
			.start = start,
			.end = middle,
		}
	);
	bool const peeks = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Peek,
			.region = house.peek,
			.start = middle,
			.end = end,
		}
	);
	SRAT_ASSERT(watches && peeks);
}

// plans the next visit, for when it knows the least
static
auto impl_casing_visit_plan(
	csim::CharacterCasingInfo const & info,
	csim::House const & house
) -> void
{
	auto & burglar = impl_casing_burglar(info);
	auto const & agenda = impl_casing_agenda(info);
	csim::CalendarTimestamp const now = info.timestamp;
	bool const planned = std::ranges::any_of(
		agenda.entries(),
		[](csim::CharacterAgendaEntry const & entry) {
			return impl_casing_visit_purpose(entry.purpose);
		}
	);
	if (planned || now < burglar.nextVisit) { return; }
	csim::SampleStream stream = (
		impl_casing_stream(info, csim::hash_tag("casing-visit"))
	);
	std::optional<csim::CalendarTimestamp> best {};
	f32 most = -1.0f;
	for (u64 ahead = 1u; ahead <= skImplCasingAheadHours; ++ahead) {
		csim::CalendarTimestamp const start = now + csim::calendar_hours(ahead);
		if (!impl_casing_free(agenda, start, start + skImplCasingVisit)) {
			continue;
		}
		u32 const unknown = burglar.belief.outlookAt(start).unknown;
		f32 const score = static_cast<f32>(unknown) + stream.nextF32() * 2.0f;
		if (score <= most) { continue; }
		best = start;
		most = score;
	}
	if (!best) { return; }
	impl_casing_visit_add(info, house, *best, skImplCasingVisit);
	burglar.nextVisit = *best + skImplCasingVisit + skImplCasingVisitsApart;
}

auto csim::casing_visits_drop(CharacterCasingInfo const & info) -> void
{
	auto & agenda = impl_casing_agenda(info);
	std::vector<CharacterAgendaEntry> dropped {};
	for (CharacterAgendaEntry const & entry : agenda.entries()) {
		if (!impl_casing_visit_purpose(entry.purpose)) { continue; }
		dropped.emplace_back(entry);
	}
	for (CharacterAgendaEntry const & entry : dropped) {
		agenda.clear(entry.start, entry.end);
	}
	impl_casing_burglar(info).lurking = false;
	info.registry.get<CharacterComponentWatch>(info.thief).stare.reset();
}

auto csim::casing_final_look(
	CharacterCasingInfo const & info,
	CalendarTimestamp const at
) -> bool
{
	auto & burglar = impl_casing_burglar(info);
	House const * const house = house_of_site(burglar.belief.site);
	CalendarTimestamp const end = at + skImplCasingFinalLook;
	if (!house) { return false; }
	if (!impl_casing_free(impl_casing_agenda(info), at, end)) { return false; }
	casing_visits_drop(info);
	impl_casing_visit_add(info, *house, at, skImplCasingFinalLook);
	burglar.finalLook = true;
	burglar.slot = at;
	burglar.watched = 0u;
	return true;
}

// -----------------------------------------------------------------------------
// -- watching
// -----------------------------------------------------------------------------

// takes in everyone who comes out of the house, or goes in
static
auto impl_casing_comings(
	csim::CharacterCasingInfo const & info,
	csim::House const & house
) -> void
{
	entt::registry const & registry = info.registry;
	auto & burglar = impl_casing_burglar(info);
	csim::HouseOpening const & door = csim::house_door(house);
	auto const close = [&](csim::ZonePosition const & position) {
		bool const near = (
			position.zone.id == door.tile.zone.id
			&& impl_casing_distance(
				position.position,
				door.tile.position
			) <= skImplCasingComing
		);
		return (
			near && csim::house_door_near(position, skImplCasingComing) == &house
		);
	};

	// -- everyone in view
	std::vector<csim::CasingInView> view {};
	for (
		entt::entity const other
		: registry.get<csim::CharacterComponentPerception>(info.thief)
			.visibleCharacters()
	) {
		view.emplace_back(
			csim::CasingInView {
				.entity = other,
				.position = impl_casing_position(registry, other),
			}
		);
	}
	auto const among = [](
		std::vector<csim::CasingInView> const & some,
		entt::entity const other
	) {
		return std::ranges::contains(some, other, &csim::CasingInView::entity);
	};

	// -- those who appeared, or are gone
	if (burglar.staring > skImplCasingSettled) {
		for (csim::CasingInView const & seen : view) {
			if (among(burglar.view, seen.entity)) { continue; }
			if (!close(seen.position)) { continue; }
			burglar.belief.recordLeft(seen.entity, info.timestamp);
			impl_casing_log(
				info,
				csim::CrimeStep::LearnedSomething,
				seen.entity
			);
		}
		for (csim::CasingInView const & seen : burglar.view) {
			if (among(view, seen.entity)) { continue; }
			if (!close(seen.position)) { continue; }
			burglar.belief.recordEntered(seen.entity, info.timestamp);
			impl_casing_log(
				info,
				csim::CrimeStep::LearnedSomething,
				seen.entity
			);
		}
	}
	burglar.view = std::move(view);
	burglar.staring += 1u;
}

// looks in through a window, or the gap of a door
static
auto impl_casing_look_in(
	csim::CharacterCasingInfo const & info,
	csim::House const & house
) -> void
{
	if (info.timestamp.tick % skImplCasingPeekInterval != 0u) { return; }
	entt::registry const & registry = info.registry;
	auto & burglar = impl_casing_burglar(info);
	if (!burglar.peeked) {
		burglar.peeked = true;
		impl_casing_log(info, csim::CrimeStep::PeekedIn, burglar.target);
	}

	// -- anyone in sight of it
	csim::ZonePosition const from = house.peekThrough.tile;
	bool anyone = false;
	auto const view = registry.view<
		csim::CharacterComponentPosition const,
		csim::CharacterComponentActivity const
	>();
	for (auto const [other, position, activity] : view.each()) {
		if (other == info.thief || position.value.zone.id != from.zone.id) {
			continue;
		}
		i32 const away = impl_casing_distance(
			position.value.position,
			from.position
		);
		bool const seen = (
			away <= csim::skCharacterSightRadius
			&& csim::world_site_contains(house.site, position.value)
			&& csim::zone_line_of_sight(
				from.zone,
				from.position,
				position.value.position
			)
		);
		if (!seen) { continue; }
		anyone = true;
		bool const asleep = (
			csim::character_activity_unconscious(activity.kind)
		);
		csim::HousePresence const presence = (
			asleep ? csim::HousePresence::Asleep : csim::HousePresence::Home
		);
		bool const news = (
			burglar.belief.expectedAt(other, info.timestamp).presence
			!= presence
		);
		burglar.belief.recordPresence(
			other,
			presence,
			csim::HouseSource::Peeked,
			info.timestamp
		);
		if (news) {
			impl_casing_log(info, csim::CrimeStep::LearnedSomething, other);
		}
	}
	if (anyone) { return; }

	// -- or all of them upstairs in bed, by the looks of it
	u32 const hour = csim::calendar_date(info.timestamp).hour;
	bool const night = (
		hour >= skImplCasingNightFirst || hour < skImplCasingNightLast
	);
	if (!night) { return; }
	for (entt::entity const resident : burglar.belief.residents()) {
		csim::HouseExpectation const expected = (
			burglar.belief.expectedAt(resident, info.timestamp)
		);
		if (expected.presence != csim::HousePresence::Unknown) { continue; }
		burglar.belief.recordPresence(
			resident,
			csim::HousePresence::Asleep,
			csim::HouseSource::Guessed,
			info.timestamp
		);
	}
}

// notices the residents somewhere else
static
auto impl_casing_elsewhere(csim::CharacterCasingInfo const & info) -> void
{
	u64 const stagger = info.timestamp.tick + entt::to_integral(info.thief);
	if (stagger % skImplCasingLookInterval != 0u) { return; }
	if (impl_casing_unconscious(info.registry, info.thief)) { return; }
	entt::registry const & registry = info.registry;
	auto & burglar = impl_casing_burglar(info);
	auto const & perception = (
		registry.get<csim::CharacterComponentPerception>(info.thief)
	);
	std::vector<entt::entity> const residents = burglar.belief.residents();
	for (entt::entity const resident : residents) {
		if (!perception.sees(resident)) { continue; }
		csim::ZonePosition const at = impl_casing_position(registry, resident);
		csim::House const * const house = (
			csim::house_door_near(at, skImplCasingComing)
		);
		bool const there = (
			csim::world_site_contains(burglar.belief.site, at)
			|| (house && house->site == burglar.belief.site)
		);
		if (there) { continue; }
		burglar.belief.recordPresence(
			resident,
			csim::HousePresence::Out,
			csim::HouseSource::Seen,
			info.timestamp
		);
	}
}

auto csim::casing_watch_update(CharacterCasingInfo const & info) -> void
{
	entt::registry & registry = info.registry;
	auto & burglar = impl_casing_burglar(info);
	if (!world_site_valid(burglar.belief.site)) { return; }
	House const * const house = house_of_site(burglar.belief.site);
	if (!house) { return; }
	impl_casing_elsewhere(info);

	// -- plan the next visit, now and then
	u64 const stagger = info.timestamp.tick + entt::to_integral(info.thief);
	if (!burglar.finalLook && stagger % skImplCasingLookInterval == 0u) {
		impl_casing_visit_plan(info, *house);
	}

	// -- check if there
	std::optional<CharacterAgendaEntry> const entry = (
		impl_casing_agenda(info).agendaAtTimestamp(info.timestamp)
	);
	bool const visiting = entry && impl_casing_visit_purpose(entry->purpose);
	bool const there = (
		visiting
		&& zone_region_contains(
			entry->region,
			impl_casing_position(registry, info.thief)
		)
	);
	auto & watch = registry.get<CharacterComponentWatch>(info.thief);
	if (!there) {
		// -- just done
		bool const over = burglar.lurking && !visiting;
		if (over) {
			burglar.visits += 1u;
			burglar.watched = 0u;
			burglar.peeked = false;
		}
		burglar.lurking = burglar.lurking && visiting;
		if (!burglar.lurking) { watch.stare.reset(); }
		burglar.view.clear();
		burglar.staring = 0u;
		return;
	}

	// -- just got there
	if (!burglar.lurking) {
		burglar.lurking = true;
		auto const & talk = (
			registry.get<CharacterComponentConversation>(info.thief)
		);
		if (talk.conversation.id != 0u) {
			character_conversation_exit(registry, info.thief);
		}
		impl_casing_log(
			info,
			burglar.finalLook ? CrimeStep::FinalLook : CrimeStep::WatchingHouse,
			burglar.target
		);
	}

	// -- and watches
	burglar.watched += 1u;
	if (entry->purpose == CharacterAgendaPurpose::Peek) {
		watch.stare = house->peekThrough.tile;
		burglar.view.clear();
		burglar.staring = 0u;
		impl_casing_look_in(info, *house);
		return;
	}
	watch.stare = house_door(*house).tile;
	impl_casing_comings(info, *house);
}

// -----------------------------------------------------------------------------
// -- slot
// -----------------------------------------------------------------------------

auto csim::casing_slot_find(
	CharacterCasingInfo const & info
) -> std::optional<CasingSlot>
{
	// -- the first of the best there are
	auto const & burglar = impl_casing_burglar(info);
	auto const & agenda = impl_casing_agenda(info);
	usize const count = burglar.belief.residents().size();
	std::optional<CasingSlot> asleep {};
	std::optional<CasingSlot> unknown {};
	u64 const step = skImplCasingSlotStep.ticks;
	CalendarTimestamp const first { (info.timestamp.tick / step + 1u) * step };
	for (u64 ahead = 0u; ahead < skImplCasingSlotAhead; ++ahead) {
		CalendarTimestamp const at { first.tick + ahead * step };
		bool const free = (
			impl_casing_free(agenda, at, at + skImplCasingSlotLength)
		);
		if (!free) { continue; }
		HouseOutlook const outlook = burglar.belief.outlookAt(at);
		if (outlook.home > 0u) { continue; }
		if (outlook.out == count) { return CasingSlot { at, true }; }
		if (!asleep && outlook.unknown == 0u) {
			asleep = CasingSlot { at, true };
		}
		if (!unknown) { unknown = CasingSlot { at, false }; }
	}
	return asleep ? asleep : unknown;
}

auto csim::casing_empty_now(CharacterCasingInfo const & info) -> bool
{
	auto const & burglar = impl_casing_burglar(info);
	HouseOutlook const outlook = burglar.belief.outlookAt(info.timestamp);
	return outlook.out == burglar.belief.residents().size();
}
