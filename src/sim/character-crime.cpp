#include <sim/character-crime.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-casing.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>
#include <sim/house.hpp>
#include <sim/sampler.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// inclination it takes to follow someone home, and to break in
static constexpr i32 skImplCrimeInclinedTail = 40;
static constexpr i32 skImplCrimeInclinedRob = 50;

// ticks between thinking about following someone, the chance of it for someone
//   with no scruples at all, and people it takes for each at it at a time
static constexpr u64 skImplCrimeTailInterval = 40u;
static constexpr f32 skImplCrimeTailChance = 0.05f;
static constexpr usize skImplCrimePeoplePer = 100u;

// how long it lies low after losing someone, and after a break-in
static constexpr csim::CalendarDuration skImplCrimeRestLost = (
	csim::calendar_hours(6u)
);
static constexpr csim::CalendarDuration skImplCrimeRestDone = (
	csim::calendar_days(3u)
);

// longest a house is kept an eye on
static constexpr csim::CalendarDuration skImplCrimeCasing = (
	csim::calendar_days(10u)
);

// visits before it breaks in without knowing who is home, and the chance of it
//   with no scruples at all and only one person unaccounted for
static constexpr u32 skImplCrimeVisits = 2u;
static constexpr f32 skImplCrimeUnsureChance = 0.7f;

// time until it dares take another last look
static constexpr csim::CalendarDuration skImplCrimeLooksApart = (
	csim::calendar_hours(8u)
);

// ticks between thinking about when to break in
static constexpr u64 skImplCrimeThinkInterval = 20u;

// inclination gained from getting away with it, and lost by being caught
static constexpr i32 skImplCrimeEmboldened = 8;
static constexpr i32 skImplCrimeScared = -20;

// hours inclination takes to change
static constexpr i32 skImplCrimeInclinationHours = 48;

// how long it takes, and how long it waits around for a chance
static constexpr csim::CalendarDuration skImplCrimeLength = (
	csim::calendar_hours(1u)
);
static constexpr csim::CalendarDuration skImplCrimeWindow = (
	csim::calendar_hours(2u)
);
static constexpr csim::CalendarDuration skImplCrimeHold = (
	csim::calendar_minutes(30u)
);

// times it tries before giving up
static constexpr u32 skImplCrimeTries = 4u;

// how long getting away takes, and how fast, in percent of walking
static constexpr csim::CalendarDuration skImplCrimeLeave = (
	csim::calendar_minutes(40u)
);
static constexpr u32 skImplCrimeFleeSpeed = 170u;

// time around it that is a secret
static constexpr csim::CalendarDuration skImplCrimeSecretTime = (
	csim::calendar_minutes(40u)
);

// tiles around a house people are noticed in
static constexpr i32 skImplCrimeNear = 7;

// how far a shout carries, and how long people look who it is about
static constexpr u32 skImplCrimeShoutRange = 14u;
static constexpr csim::CalendarDuration skImplCrimeShoutWatch = (
	csim::calendar_minutes(10u)
);

// bluntness from which people give chase, and for how long
static constexpr u8 skImplCrimeBold = 52u;
static constexpr csim::CalendarDuration skImplCrimeChase = (
	csim::calendar_minutes(10u)
);

// days a case is open for, and after which any hunch will do
static constexpr u64 skImplCrimeOpenDays = 6u;
static constexpr u64 skImplCrimeHunchDays = 3u;

// how much someone seen inside, or only close, or firsthand counts for
static constexpr u32 skImplCrimeInside = 60u;
static constexpr u32 skImplCrimeClose = 20u;
static constexpr u32 skImplCrimeFirsthand = 100u;

// traits that have to match for someone to fit, and most people who may do for
//   it to mean anything
static constexpr u32 skImplCrimeTraitsLeast = 3u;
static constexpr usize skImplCrimeFitMost = 8u;

// score it takes to accuse someone, or on a hunch
static constexpr i32 skImplCrimeSure = 50;
static constexpr i32 skImplCrimeHunch = 15;

// score from which someone is asked where they were
static constexpr i32 skImplCrimeAsk = 10;

// familiarity in percent from which whoever walks in knows who it is
static constexpr u32 skImplCrimeRecognised = 5u;

// dislike from which someone is suspected without any clue, and how much so at
//   the most
static constexpr i32 skImplCrimeGrudge = 15;
static constexpr i32 skImplCrimeGrudgeMost = 30;

// liking from which people cover for someone
static constexpr i32 skImplCrimeCover = 40;

// chance of a line asking someone new about it
static constexpr f32 skImplCrimeQuestionChance = 0.5f;

static
auto impl_crimes() -> std::vector<csim::Crime> &
{
	static std::vector<csim::Crime> sCrimes {};
	return sCrimes;
}

static
auto impl_crime_position(
	entt::registry const & registry,
	entt::entity const character
) -> csim::ZonePosition
{
	return registry.get<csim::CharacterComponentPosition>(character).value;
}

static
auto impl_crime_awake(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	return (
		activity && !csim::character_activity_unconscious(activity->kind)
	);
}

static
auto impl_crime_sees(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	return (
		impl_crime_awake(registry, character)
		&& registry.get<csim::CharacterComponentPerception>(character)
			.sees(other)
	);
}

static
auto impl_crime_lives(
	entt::registry const & registry,
	entt::entity const character,
	csim::Household const household
) -> bool
{
	auto const * const member = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	return member && member->household.id == household.id;
}

// returns true if the position is in the house or right outside of it
static
auto impl_crime_near(
	csim::Crime const & crime,
	csim::ZonePosition const & position
) -> bool
{
	if (csim::world_site_contains(crime.home, position)) { return true; }
	csim::ZoneRegion const home = csim::household_home_area(crime.household);
	if (csim::zone_region_zone(home).id != position.zone.id) { return false; }
	i32bbox2 const bounds = csim::zone_region_bounds(home);
	i32v2 const at = position.position;
	i32 const near = skImplCrimeNear;
	return (
		at.x >= bounds.min.x - near && at.x <= bounds.max.x + near
		&& at.y >= bounds.min.y - near && at.y <= bounds.max.y + near
	);
}

// -----------------------------------------------------------------------------
// -- crime
// -----------------------------------------------------------------------------

auto csim::crimes() -> srat::slice<Crime const>
{
	std::vector<Crime> const & all = impl_crimes();
	if (all.empty()) { return {}; }
	return { all.data(), all.size() };
}

auto csim::crimes_clear() -> void
{
	impl_crimes().clear();
	crime_log_clear();
}

// -----------------------------------------------------------------------------
// -- planning
// -----------------------------------------------------------------------------

auto csim::crime_victim_pick(
	entt::registry const & registry,
	entt::entity const character
) -> entt::entity
{
	// -- whoever it can't stand the most
	auto const & memory = registry.get<CharacterComponentMemory>(character);
	auto const & household = (
		registry.get<CharacterComponentHousehold>(character).household
	);
	entt::entity worst = entt::null;
	i32 most = 0;
	for (MemoryTie const & tie : memory.ties().ties()) {
		bool const dislikes = (
			tie.from == skMemoryPersonaSelf
			&& tie.kind == MemoryTieKind::Liking
			&& tie.to.kind == MemorySubjectKind::Person
			&& tie.strength < -most
			&& memory.personas().valid(tie.to.persona)
		);
		if (!dislikes) { continue; }
		entt::entity const other = (
			memory.personas().data(tie.to.persona).believed
		);
		bool const fits = (
			other != entt::null
			&& registry.valid(other)
			&& registry.all_of<CharacterComponentHousehold>(other)
			&& !impl_crime_lives(registry, other, household)
		);
		if (!fits) { continue; }
		worst = other;
		most = -tie.strength;
	}
	return worst;
}


static
auto impl_crime_log(
	csim::CrimeStep const step,
	entt::entity const who,
	entt::entity const about,
	csim::CalendarTimestamp const now
) -> void
{
	csim::crime_log_add(
		csim::CrimeLogEntry {
			.step = step,
			.who = who,
			.about = about,
			.timestamp = now,
		}
	);
}

// -----------------------------------------------------------------------------
// -- inclination
// -----------------------------------------------------------------------------

auto csim::character_inclination_sample(
	CharacterPersonality const & personality,
	SampleStream & stream
) -> CharacterComponentInclination
{
	f32 const roll = stream.nextF32();
	i32 const most = static_cast<i32>(roll * roll * 70.0f);
	i32 const rest = (
		most
		+ (50 - personality.loyalty) / 4
		+ (50 - personality.forgiveness) / 4
	);
	i32 const level = std::clamp(rest, 0, 80) * 1000;
	return CharacterComponentInclination { .rest = level, .level = level };
}

auto csim::character_inclination(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	auto const * const inclination = (
		registry.try_get<CharacterComponentInclination>(character)
	);
	return inclination ? inclination->level / 1000 : 0;
}

auto csim::character_inclination_shift(
	entt::registry & registry,
	entt::entity const character,
	i32 const change
) -> void
{
	auto * const inclination = (
		registry.try_get<CharacterComponentInclination>(character)
	);
	if (!inclination) { return; }
	i32 const level = inclination->level + change * 1000;
	i32 const rest = inclination->rest + change * 250;
	inclination->level = std::clamp(level, 0, 100'000);
	inclination->rest = std::clamp(rest, 0, 100'000);
}

// lets misery and hatred make people less honest, and time more so
static
auto impl_crime_inclinations_drift(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	auto const view = registry.view<
		csim::CharacterComponentInclination,
		csim::CharacterComponentMemory
	>();
	for (entt::entity const character : view) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % csim::skCalendarTicksPerHour != 0u) { continue; }

		// -- whoever it hates the most, and how miserable it is
		auto const & memory = view.get<csim::CharacterComponentMemory>(character);
		i32 hatred = 0;
		for (csim::MemoryTie const & tie : memory.ties().ties()) {
			bool const own = (
				tie.from == csim::skMemoryPersonaSelf
				&& tie.kind == csim::MemoryTieKind::Liking
			);
			if (own) { hatred = std::max(hatred, -i32 { tie.strength }); }
		}
		i32 const misery = std::max(
			60 - static_cast<i32>(csim::character_happiness(registry, character)),
			0
		);

		// -- a little at a time
		auto & inclination = (
			view.get<csim::CharacterComponentInclination>(character)
		);
		i32 const pulled = (
			inclination.rest
			+ std::min(hatred / 4, 20) * 1000
			+ misery * 500
		);
		i32 const towards = std::clamp(pulled, 0, 100'000);
		inclination.level += (
			(towards - inclination.level) / skImplCrimeInclinationHours
		);
	}
}

// -----------------------------------------------------------------------------
// -- tailing
// -----------------------------------------------------------------------------

// returns true if the character is up to anything
static
auto impl_crime_busy(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	return (
		registry.get<csim::CharacterComponentBurglar>(character).stage
		!= csim::BurglarStage::None
	);
}

// lets those with few scruples go after someone
static
auto impl_crime_tails_start(
	entt::registry & registry,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	// -- not too many at it already
	auto const view = registry.view<
		csim::CharacterComponentBurglar,
		csim::CharacterComponentFollow,
		csim::CharacterComponentMemory,
		csim::CharacterComponentHousehold
	>();
	usize people = 0u;
	usize busy = 0u;
	for (entt::entity const character : view) {
		people += 1u;
		busy += impl_crime_busy(registry, character) ? 1u : 0u;
	}
	usize const most = 1u + people / skImplCrimePeoplePer;

	for (entt::entity const character : view) {
		// -- when it feels like it
		if (busy >= most) { return; }
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skImplCrimeTailInterval != 0u) { continue; }
		auto const & burglar = (
			view.get<csim::CharacterComponentBurglar>(character)
		);
		i32 const inclined = csim::character_inclination(registry, character);
		bool const able = (
			burglar.stage == csim::BurglarStage::None
			&& now >= burglar.restUntil
			&& inclined >= skImplCrimeInclinedTail
		);
		if (!able) { continue; }
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = now.tick,
				.entity = entt::to_integral(character),
				.tag = csim::hash_tag("crime-tail"),
			}
		);
		f32 const share = static_cast<f32>(inclined) / 100.0f;
		if (!stream.nextChance(skImplCrimeTailChance * share)) { continue; }

		// -- someone in sight
		csim::CharacterCasingInfo const info {
			.registry = registry,
			.thief = character,
			.timestamp = now,
			.worldSeed = worldSeed,
		};
		entt::entity const target = csim::casing_target_pick(info);
		if (target == entt::null) { continue; }
		csim::casing_tail_start(info, target);
		busy += 1u;
	}
}

// ends whatever the thief was up to
static
auto impl_crime_stop(
	entt::registry & registry,
	entt::entity const thief,
	csim::CalendarTimestamp const restUntil
) -> void
{
	auto & follow = registry.get<csim::CharacterComponentFollow>(thief);
	if (follow.shirks) { follow = {}; }
	auto & watch = registry.get<csim::CharacterComponentWatch>(thief);
	watch.pinned = entt::null;
	watch.stare.reset();
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(thief);
	burglar = {};
	burglar.restUntil = restUntil;
}

static
auto impl_crime_tailing_update(csim::CharacterCasingInfo const & info) -> void
{
	entt::registry & registry = info.registry;
	entt::entity const target = (
		registry.get<csim::CharacterComponentBurglar>(info.thief).target
	);
	switch (csim::casing_tail_update(info)) {
		case csim::CasingTail::Following: return;
		case csim::CasingTail::Lost: break;
		case csim::CasingTail::FoundHome: {
			csim::WorldSite const home = (
				registry.get<csim::CharacterComponentBurglar>(info.thief)
				.belief.site
			);
			bool const plans = csim::crime_plan(
				registry,
				info.thief,
				target,
				home,
				info.timestamp
			);
			if (plans) { return; }
			break;
		}
	}
	impl_crime_log(
		csim::CrimeStep::LostThem,
		info.thief,
		target,
		info.timestamp
	);
	impl_crime_stop(
		registry,
		info.thief,
		info.timestamp + skImplCrimeRestLost
	);
}

// -----------------------------------------------------------------------------
// -- casing
// -----------------------------------------------------------------------------

auto csim::crime_plan(
	entt::registry & registry,
	entt::entity const thief,
	entt::entity const victim,
	WorldSite const home,
	CalendarTimestamp const now
) -> bool
{
	// -- a home that can be watched, and isn't its own
	bool const able = (
		registry.valid(thief)
		&& registry.valid(victim)
		&& registry.all_of<CharacterComponentBurglar>(thief)
		&& house_of_site(home)
	);
	if (!able) { return false; }
	std::optional<Household> const household = house_household(home);
	auto & burglar = registry.get<CharacterComponentBurglar>(thief);
	bool const free = (
		burglar.stage == BurglarStage::None
		|| burglar.stage == BurglarStage::Tailing
	);
	bool const fits = (
		household && !impl_crime_lives(registry, thief, *household)
	);
	if (!free || !fits) { return false; }

	// -- which it knows about from now on
	impl_crime_stop(registry, thief, {});
	burglar.stage = BurglarStage::Casing;
	burglar.target = victim;
	burglar.crime = static_cast<u32>(impl_crimes().size());
	burglar.since = now;
	burglar.belief.site = home;
	burglar.belief.recordEntered(victim, now);
	impl_crimes().emplace_back(
		Crime {
			.thief = thief,
			.victim = victim,
			.household = *household,
			.home = home,
			.status = CrimeStatus::Planned,
			.planned = now,
			.started = {},
			.ended = {},
			.caughtBy = entt::null,
			.event = {},
		}
	);
	impl_crime_log(CrimeStep::LearnedAddress, thief, victim, now);
	return true;
}

// puts the break-in on the thief's agenda
static
auto impl_crime_set(
	csim::CharacterCasingInfo const & info,
	csim::CalendarTimestamp const at
) -> void
{
	csim::casing_visits_drop(info);
	auto & burglar = (
		info.registry.get<csim::CharacterComponentBurglar>(info.thief)
	);
	csim::Crime const & crime = impl_crimes()[burglar.crime];
	auto & agenda = (
		info.registry.get<csim::CharacterComponentAgenda>(info.thief)
	);
	csim::CalendarTimestamp const end = at + skImplCrimeWindow;
	agenda.clear(at, end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Rob,
			.region = csim::household_home_area(crime.household),
			.start = at,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
	burglar.stage = csim::BurglarStage::Set;
	burglar.slot = at;
	burglar.finalLook = false;
	impl_crime_log(
		csim::CrimeStep::PickedTime,
		info.thief,
		burglar.target,
		info.timestamp
	);
}

static
auto impl_crime_give_up(
	entt::registry & registry,
	entt::entity const thief,
	csim::CalendarTimestamp const now
) -> void
{
	auto const & burglar = registry.get<csim::CharacterComponentBurglar>(thief);
	csim::Crime & crime = impl_crimes()[burglar.crime];
	crime.status = csim::CrimeStatus::GivenUp;
	crime.ended = now;
	impl_crime_log(csim::CrimeStep::GaveUp, thief, crime.victim, now);
	impl_crime_stop(registry, thief, now + skImplCrimeRestDone);
}

// makes up its mind after one last look
static
auto impl_crime_final_look(csim::CharacterCasingInfo const & info) -> void
{
	// -- how things look
	entt::registry & registry = info.registry;
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(info.thief);
	csim::HouseOutlook const outlook = (
		burglar.belief.outlookAt(info.timestamp)
	);
	burglar.finalLook = false;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = info.worldSeed,
			.time = info.timestamp.tick,
			.entity = entt::to_integral(info.thief),
			.tag = csim::hash_tag("crime-final-look"),
		}
	);
	f32 const inclined = static_cast<f32>(
		csim::character_inclination(registry, info.thief)
	);
	f32 const nerve = skImplCrimeUnsureChance * inclined / 100.0f;
	f32 const people = static_cast<f32>(std::max(outlook.unknown, 1u));
	bool const sure = outlook.unknown + outlook.home == 0u;
	bool const dares = outlook.home == 0u && stream.nextChance(nerve / people);
	if (sure || dares) {
		impl_crime_set(info, info.timestamp);
		return;
	}

	// -- or thinks better of it
	impl_crime_log(
		csim::CrimeStep::BackedOff,
		info.thief,
		burglar.target,
		info.timestamp
	);
	burglar.tries += 1u;
	burglar.nextLook = info.timestamp + skImplCrimeLooksApart;
	if (burglar.tries >= skImplCrimeTries) {
		impl_crime_give_up(registry, info.thief, info.timestamp);
	}
}

// keeps an eye on the house until there is a good time
static
auto impl_crime_casing_update(csim::CharacterCasingInfo const & info) -> void
{
	entt::registry & registry = info.registry;
	csim::CalendarTimestamp const now = info.timestamp;
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(info.thief);
	auto & memory = registry.get<csim::CharacterComponentMemory>(info.thief);
	registry.get<csim::CharacterComponentWatch>(info.thief).pinned = (
		burglar.target
	);
	memory.whereaboutsMut().pin(
		memory.personas().believedPersona(burglar.target)
	);
	if (now >= burglar.since + skImplCrimeCasing) {
		csim::casing_visits_drop(info);
		impl_crime_give_up(registry, info.thief, now);
		return;
	}
	u32 const visits = burglar.visits;
	csim::casing_watch_update(info);

	// -- done with the last look, or never got around to it
	if (burglar.finalLook) {
		bool const looked = burglar.visits > visits;
		bool const missed = now >= burglar.slot + csim::calendar_hours(1u);
		if (looked) { impl_crime_final_look(info); }
		if (!looked && missed) { burglar.finalLook = false; }
		return;
	}

	// -- right now, if everyone was seen leaving
	u64 const stagger = now.tick + entt::to_integral(info.thief);
	if (stagger % skImplCrimeThinkInterval != 0u) { return; }
	i32 const inclined = csim::character_inclination(registry, info.thief);
	if (inclined < skImplCrimeInclinedRob) { return; }
	if (burglar.lurking && csim::casing_empty_now(info)) {
		impl_crime_set(info, now);
		return;
	}

	// -- or at a better time
	bool const watched = burglar.visits > 0u && !burglar.lurking;
	if (!watched) { return; }
	std::optional<csim::CasingSlot> const slot = csim::casing_slot_find(info);
	if (!slot) { return; }
	if (slot->sure) {
		impl_crime_set(info, slot->at);
		return;
	}
	if (burglar.visits < skImplCrimeVisits || now < burglar.nextLook) {
		return;
	}
	(void)csim::casing_final_look(info, slot->at);
}

// -----------------------------------------------------------------------------
// -- doing it
// -----------------------------------------------------------------------------

// lets the thief try again another time, or give up
static
auto impl_crime_put_off(
	entt::registry & registry,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar,
	csim::CalendarTimestamp const now
) -> void
{
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(thief);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	if (entry && entry->purpose == csim::CharacterAgendaPurpose::Rob) {
		agenda.endEntryInProgress(now);
	}
	impl_crime_log(csim::CrimeStep::BackedOff, thief, burglar.target, now);
	burglar.atDoor = false;
	burglar.tries += 1u;
	burglar.stage = csim::BurglarStage::Casing;
	if (burglar.tries < skImplCrimeTries) { return; }
	impl_crime_give_up(registry, thief, now);
}

// makes something to remember out of the crime
static
auto impl_crime_event_create(
	entt::registry const & registry,
	csim::Crime & crime,
	csim::CalendarTimestamp const now
) -> void
{
	crime.event = csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = csim::MemoryAction::BreakIn,
			.actorCount = 2u,
			.actors = { crime.thief, crime.victim, entt::null },
			.place = impl_crime_position(registry, crime.thief),
			.timestamp = now,
		}
	);
}

// sends the thief home, with something to hide
static
auto impl_crime_leave(
	entt::registry & registry,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar,
	csim::CalendarTimestamp const now,
	bool const runs
) -> void
{
	csim::Crime & crime = impl_crimes()[burglar.crime];
	crime.ended = now;
	impl_crime_event_create(registry, crime, now);
	registry.get<csim::CharacterComponentActivity>(thief) = {
		.kind = csim::CharacterActivityKind::Idle,
		.until = {},
	};
	burglar.stage = csim::BurglarStage::Leaving;
	burglar.atDoor = false;
	burglar.leavesUntil = now + skImplCrimeLeave;

	// -- home, in a hurry
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(thief);
	agenda.clear(now, burglar.leavesUntil);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Flee,
			.region = csim::household_home_area(
				registry.get<csim::CharacterComponentHousehold>(thief).household
			),
			.start = now,
			.end = burglar.leavesUntil,
		}
	);
	SRAT_ASSERT(added);
	auto & movement = registry.get<csim::CharacterComponentMovement>(thief);
	burglar.speed = movement.speed;
	if (runs) {
		movement.speed = movement.speed * skImplCrimeFleeSpeed / 100u;
	}

	// -- and was never there
	u64 const before = std::min(
		crime.started.tick,
		skImplCrimeSecretTime.ticks
	);
	registry.get<csim::CharacterComponentMemory>(thief).whereaboutsMut()
		.recordSecret(
			csim::MemorySecret {
				.kind = csim::MemorySecretKind::Crime,
				.from = { crime.started.tick - before },
				.to = now + skImplCrimeSecretTime,
				.hiddenFrom = csim::skMemoryPersonaSentinel,
			}
		);
}

// lets someone living there know that it was broken into
static
auto impl_crime_discover(
	entt::registry & registry,
	entt::entity const character,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	csim::Crime const & crime = impl_crimes()[index];
	auto & investigation = (
		registry.get<csim::CharacterComponentInvestigation>(character)
	);
	investigation.cases.emplace_back(
		csim::CrimeInvestigation {
			.crime = index,
			.home = crime.home,
			.noticed = now,
			.clues = {},
			.asked = {},
			.accused = entt::null,
		}
	);
	csim::character_mood_shift(registry, character, -15);
	impl_crime_log(csim::CrimeStep::Discovered, character, crime.thief, now);

	// -- something to talk about, without knowing who it was
	if (!csim::memory_event_valid(crime.event)) { return; }
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	csim::MemoryPersona const victim = (
		character == crime.victim
		? csim::skMemoryPersonaSelf
		: memory.personas().believedPersona(crime.victim)
			.value_or(csim::skMemoryPersonaSentinel)
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = crime.event,
			.claim = {
				.action = csim::MemoryAction::BreakIn,
				.actorCount = 2u,
				.actors = {
					csim::skMemoryPersonaSentinel,
					victim,
					csim::skMemoryPersonaSentinel,
				},
				.site = crime.home,
				.timestamp = now,
			},
			.perceived = (
				static_cast<u8>(csim::MemoryPerceived::Actor1)
				| static_cast<u8>(csim::MemoryPerceived::Action)
			),
			.salience = (
				csim::memory_action_notability(csim::MemoryAction::BreakIn)
			),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

// has someone walk in on the thief
static
auto impl_crime_caught(
	csim::ScheduleSystemContext const & context,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar,
	entt::entity const by
) -> void
{
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	csim::Crime & crime = impl_crimes()[burglar.crime];
	if (crime.status == csim::CrimeStatus::Planned) { crime.started = now; }
	crime.status = csim::CrimeStatus::Interrupted;
	crime.caughtBy = by;
	csim::character_inclination_shift(registry, thief, skImplCrimeScared);
	impl_crime_log(csim::CrimeStep::Caught, thief, by, now);
	impl_crime_leave(registry, thief, burglar, now, true);

	// -- shouts, for everyone to look
	csim::ZonePosition const at = impl_crime_position(registry, by);
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = {
					.kind = csim::CommunicationKind::Shout,
					.plan = {},
				},
				.speaker = by,
				.addressee = thief,
				.conversation = {},
				.position = at,
				.range = skImplCrimeShoutRange,
				.timestamp = now,
				.duration = { 4u },
			},
			.worker = csim::executor_worker_index(context.executor),
		}
	);
	i32 const range = static_cast<i32>(skImplCrimeShoutRange);
	for (entt::entity const other : registry.view<csim::CharacterComponentWatch>()) {
		csim::ZonePosition const position = impl_crime_position(registry, other);
		i32v2 const offset = position.position - at.position;
		bool const hears = (
			other != thief
			&& position.zone.id == at.zone.id
			&& std::max(std::abs(offset.x), std::abs(offset.y)) <= range
			&& impl_crime_awake(registry, other)
		);
		if (!hears) { continue; }
		auto & watch = registry.get<csim::CharacterComponentWatch>(other);
		watch.subject = thief;
		watch.until = now + skImplCrimeShoutWatch;
	}

	// -- got a good look at them, and knows them if they ever met
	auto const & memory = registry.get<csim::CharacterComponentMemory>(by);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(thief)
	);
	std::optional<csim::CharacterName> name {};
	if (persona) {
		csim::MemoryPersonaData const & data = memory.personas().data(*persona);
		u32 const familiar = csim::memory_persona_familiarity_percent(
			data.familiarity
		);
		if (familiar >= skImplCrimeRecognised) { name = data.name; }
	}
	using Group = csim::CharacterTraitGroup;
	registry.get<csim::CharacterComponentWitness>(by).notices.emplace_back(
		csim::CrimeNotice {
			.crime = burglar.crime,
			.entity = thief,
			.name = name,
			.traits = (
				registry.get<csim::CharacterComponentAppearance>(thief).value
				.traits.within(
					csim::character_trait_group_bits(Group::Body)
					| csim::character_trait_group_bits(Group::Clothes)
				)
			),
			.inside = true,
			.timestamp = now,
		}
	);

	// -- and goes after them, if bold enough
	auto const & talk = (
		registry.get<csim::CharacterComponentConversation>(by)
	);
	if (talk.conversation.id != 0u) {
		csim::character_conversation_exit(registry, by);
	}
	bool const bold = (
		csim::character_personality(registry, by).bluntness >= skImplCrimeBold
	);
	if (bold) {
		auto & follow = registry.get<csim::CharacterComponentFollow>(by);
		follow.target = thief;
		follow.until = now + skImplCrimeChase;
		follow.lastSeen = now;
	}
	if (impl_crime_lives(registry, by, crime.household)) {
		impl_crime_discover(registry, by, burglar.crime, now);
	}
}

// lets the thief go in, once nobody is looking, and get out again
static
auto impl_crime_set_update(
	csim::ScheduleSystemContext const & context,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar
) -> void
{
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	csim::Crime & crime = impl_crimes()[burglar.crime];
	if (now >= burglar.slot + skImplCrimeWindow) {
		impl_crime_put_off(registry, thief, burglar, now);
		return;
	}
	std::optional<csim::CharacterAgendaEntry> const entry = (
		registry.get<csim::CharacterComponentAgenda>(thief)
		.agendaAtTimestamp(now)
	);
	if (!entry || entry->purpose != csim::CharacterAgendaPurpose::Rob) {
		return;
	}
	csim::ZonePosition const position = impl_crime_position(registry, thief);
	auto const & path = registry.get<csim::CharacterComponentPath>(thief);

	// -- at the door, waits until nobody is looking
	if (!csim::world_site_contains(crime.home, position)) {
		bool const atDoor = (
			path.cursor < path.steps.size()
			&& csim::world_site_contains(crime.home, path.steps[path.cursor])
		);
		bool const waits = now < burglar.slot + skImplCrimeHold;
		burglar.atDoor = burglar.atDoor || atDoor;
		if (!atDoor || !waits) { return; }
		bool observed = false;
		for (
			entt::entity const other
			: registry.view<csim::CharacterComponentPerception>()
		) {
			// who it is aware of, rather than anyone behind its back
			bool const aware = impl_crime_sees(registry, thief, other);
			observed = observed || (
				aware && impl_crime_sees(registry, other, thief)
			);
		}
		if (observed) { csim::character_path_set(registry, thief, {}); }
		return;
	}

	// -- inside, which had better be empty
	for (
		entt::entity const other
		: registry.view<csim::CharacterComponentPerception>()
	) {
		if (other == thief) { continue; }
		csim::ZonePosition const at = impl_crime_position(registry, other);
		if (!csim::world_site_contains(crime.home, at)) { continue; }
		if (impl_crime_sees(registry, other, thief)) {
			impl_crime_caught(context, thief, burglar, other);
			return;
		}
		bool const sleeps = !impl_crime_awake(registry, other);
		if (at.zone.id == position.zone.id && !sleeps) {
			burglar.belief.recordPresence(
				other,
				csim::HousePresence::Home,
				csim::HouseSource::Peeked,
				now
			);
			impl_crime_put_off(registry, thief, burglar, now);
			return;
		}
	}

	// -- gets to it
	bool const there = csim::zone_region_contains(entry->region, position);
	if (!there) { return; }
	auto const & talk = (
		registry.get<csim::CharacterComponentConversation>(thief)
	);
	if (talk.conversation.id != 0u) {
		csim::character_conversation_exit(registry, thief);
	}
	registry.get<csim::CharacterComponentActivity>(thief) = {
		.kind = csim::CharacterActivityKind::Robbing,
		.until = now + skImplCrimeLength,
	};
	burglar.stage = csim::BurglarStage::Robbing;
	crime.status = csim::CrimeStatus::Underway;
	crime.started = now;
	impl_crime_log(csim::CrimeStep::BrokeIn, thief, crime.victim, now);
}

// chance each tick of waking up someone on the same floor, or another
static constexpr f32 skImplCrimeWakeNear = 1.0f / 400.0f;
static constexpr f32 skImplCrimeWakeFar = 1.0f / 1600.0f;

// lets the thief wake up those asleep
static
auto impl_crime_wake(
	entt::registry & registry,
	entt::entity const thief,
	csim::Crime const & crime,
	csim::CalendarTimestamp const now
) -> void
{
	u64 const floor = impl_crime_position(registry, thief).zone.id;
	for (
		entt::entity const other
		: registry.view<
			csim::CharacterComponentActivity,
			csim::CharacterComponentAgenda
		>()
	) {
		// -- asleep in there
		auto & activity = (
			registry.get<csim::CharacterComponentActivity>(other)
		);
		if (activity.kind != csim::CharacterActivityKind::Sleeping) { continue; }
		csim::ZonePosition const at = impl_crime_position(registry, other);
		if (!csim::world_site_contains(crime.home, at)) { continue; }
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = 0u,
				.time = now.tick,
				.entity = entt::to_integral(other),
				.tag = csim::hash_tag("crime-wake"),
			}
		);
		bool const wakes = stream.nextChance(
			at.zone.id == floor ? skImplCrimeWakeNear : skImplCrimeWakeFar
		);
		if (!wakes) { continue; }

		// -- and up for a while
		activity = { .kind = csim::CharacterActivityKind::Idle, .until = {} };
		registry.get<csim::CharacterComponentAgenda>(other)
			.interruptEntryInProgress(now, now + csim::calendar_minutes(30u));
	}
}

static
auto impl_crime_robbing_update(
	csim::ScheduleSystemContext const & context,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar
) -> void
{
	// -- somebody wakes up
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	csim::Crime & crime = impl_crimes()[burglar.crime];
	impl_crime_wake(registry, thief, crime, now);

	// -- or walks in
	for (
		entt::entity const other
		: registry.view<csim::CharacterComponentPerception>()
	) {
		if (other == thief) { continue; }
		bool const inside = csim::world_site_contains(
			crime.home,
			impl_crime_position(registry, other)
		);
		if (!inside || !impl_crime_sees(registry, other, thief)) { continue; }
		impl_crime_caught(context, thief, burglar, other);
		return;
	}

	// -- or it is done
	u64 const left = (
		registry.get<csim::CharacterComponentActivity>(thief).until.tick
	);
	if (now.tick < left) { return; }
	crime.status = csim::CrimeStatus::Done;
	csim::character_inclination_shift(registry, thief, skImplCrimeEmboldened);
	impl_crime_log(csim::CrimeStep::GotAway, thief, crime.victim, now);
	impl_crime_leave(registry, thief, burglar, now, false);
}

static
auto impl_crime_leaving_update(
	entt::registry & registry,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar,
	csim::CalendarTimestamp const now
) -> void
{
	bool const home = csim::world_site_contains(
		csim::household_home(
			registry.get<csim::CharacterComponentHousehold>(thief).household
		),
		impl_crime_position(registry, thief)
	);
	if (!home && now < burglar.leavesUntil) { return; }
	registry.get<csim::CharacterComponentMovement>(thief).speed = burglar.speed;
	impl_crime_stop(registry, thief, now + skImplCrimeRestDone);
}

// lets everyone around remember who they see about the house
static
auto impl_crime_notices(
	entt::registry & registry,
	entt::entity const thief,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	csim::Crime const & crime = impl_crimes()[index];
	auto const view = registry.view<
		csim::CharacterComponentWitness,
		csim::CharacterComponentMemory,
		csim::CharacterComponentPerception
	>();
	for (entt::entity const witness : view) {
		if (witness == thief || !impl_crime_awake(registry, witness)) {
			continue;
		}
		auto const & memory = view.get<csim::CharacterComponentMemory>(witness);
		for (csim::MemoryInView const & seen : memory.inView()) {
			// -- anyone who doesn't live there
			if (!registry.valid(seen.entity)) { continue; }
			if (impl_crime_lives(registry, seen.entity, crime.household)) {
				continue;
			}
			csim::ZonePosition const at = (
				impl_crime_position(registry, seen.entity)
			);
			bool const running = (
				seen.entity == thief
				&& crime.status == csim::CrimeStatus::Interrupted
				&& crime.caughtBy == witness
			);
			if (!running && !impl_crime_near(crime, at)) { continue; }
			bool const known = memory.personas().valid(seen.persona);
			std::optional<csim::CharacterName> const name = (
				known ? memory.personas().data(seen.persona).name : std::nullopt
			);
			if (!name && seen.traits.count() == 0u) { continue; }
			bool const inside = (
				running || csim::world_site_contains(crime.home, at)
			);

			// -- and looks closer, when it is clearly up to something
			bool const suspicious = inside && seen.entity == thief;
			auto * const watch = (
				registry.try_get<csim::CharacterComponentWatch>(witness)
			);
			if (suspicious && watch) {
				watch->subject = thief;
				watch->until = now + skImplCrimeShoutWatch;
			}

			// -- as much as it could tell so far
			auto & notices = (
				view.get<csim::CharacterComponentWitness>(witness).notices
			);
			auto const it = std::ranges::find_if(
				notices,
				[&](csim::CrimeNotice const & notice) {
					return (
						notice.crime == index && notice.entity == seen.entity
					);
				}
			);
			if (it != notices.end()) {
				it->traits.learn(seen.traits);
				it->inside = it->inside || inside;
				if (name && (!seen.guess || !it->name)) { it->name = name; }
				continue;
			}
			notices.emplace_back(
				csim::CrimeNotice {
					.crime = index,
					.entity = seen.entity,
					.name = name,
					.traits = seen.traits,
					.inside = inside,
					.timestamp = now,
				}
			);
		}
	}
}

// -----------------------------------------------------------------------------
// -- investigating
// -----------------------------------------------------------------------------

auto csim::crime_suspects(
	entt::registry const & registry,
	entt::entity const character,
	CrimeInvestigation const & investigation
) -> std::vector<CrimeSuspect>
{
	// -- everything it was told, and saw itself
	auto const & memory = registry.get<CharacterComponentMemory>(character);
	std::vector<CrimeClue> clues = investigation.clues;
	auto const * const witness = (
		registry.try_get<CharacterComponentWitness>(character)
	);
	if (witness) {
		for (CrimeNotice const & notice : witness->notices) {
			if (notice.crime != investigation.crime) { continue; }
			clues.emplace_back(
				CrimeClue {
					.name = notice.name,
					.traits = notice.traits,
					.weight = (
						notice.inside ? skImplCrimeFirsthand : skImplCrimeClose
					),
					.teller = entt::null,
					.timestamp = notice.timestamp,
				}
			);
		}
	}

	// -- everyone each could be about
	std::vector<CrimeSuspect> suspects {};
	auto const add = [&](MemoryPersona const persona, i32 const score) {
		auto const it = std::ranges::find(
			suspects,
			persona,
			&CrimeSuspect::persona
		);
		if (it != suspects.end()) {
			it->score += score;
			return;
		}
		suspects.emplace_back(
			CrimeSuspect { .persona = persona, .score = score }
		);
	};
	auto const lives = [&](MemoryPersona const persona) {
		return memory.ties().strength(
			skMemoryPersonaSelf,
			persona,
			MemoryTieKind::Household
		) > 0;
	};
	for (CrimeClue const & clue : clues) {
		i32 const weight = static_cast<i32>(clue.weight);
		if (clue.name) {
			std::optional<MemoryPersona> const persona = (
				memory.personas().named(*clue.name)
			);
			if (persona && !lives(*persona)) { add(*persona, weight); }
			continue;
		}
		std::vector<MemoryPersona> fitting {};
		for (MemoryPersona const persona : memory.personas().personas()) {
			MemoryPersonaData const & data = memory.personas().data(persona);
			CharacterTraits const & traits = data.appearance.traits;
			bool const fits = (
				data.name
				&& traits.shared(clue.traits) >= skImplCrimeTraitsLeast
				&& traits.agrees(clue.traits)
				&& !lives(persona)
			);
			if (fits) { fitting.emplace_back(persona); }
		}
		if (fitting.empty() || fitting.size() > skImplCrimeFitMost) {
			continue;
		}
		for (MemoryPersona const persona : fitting) {
			add(persona, weight / static_cast<i32>(fitting.size()));
		}
	}

	// -- anyone who has it in for them
	for (MemoryTie const & tie : memory.ties().ties()) {
		bool const grudge = (
			tie.kind == MemoryTieKind::Liking
			&& tie.to == MemorySubject { skMemoryPersonaSelf }
			&& tie.strength <= -skImplCrimeGrudge
			&& memory.personas().valid(tie.from)
			&& memory.personas().data(tie.from).name
			&& !lives(tie.from)
		);
		if (!grudge) { continue; }
		add(
			tie.from,
			std::min<i32>(-tie.strength / 2, skImplCrimeGrudgeMost)
		);
	}

	// -- and what it thinks of them anyway
	for (CrimeSuspect & suspect : suspects) {
		i32 const own = memory.liking(suspect.persona);
		i32 const theirs = memory.ties().strength(
			suspect.persona,
			skMemoryPersonaSelf,
			MemoryTieKind::Liking
		);
		suspect.score += (
			-own / 4
			+ std::max(-theirs, 0) / 4
			+ memory.distrust(suspect.persona) / 2
		);
	}
	std::ranges::stable_sort(
		suspects,
		std::greater {},
		&CrimeSuspect::score
	);
	return suspects;
}

// makes up its mind about who did it
static
auto impl_crime_accuse(
	entt::registry & registry,
	entt::entity const character,
	csim::CrimeInvestigation & investigation,
	csim::MemoryPersona const persona,
	csim::CalendarTimestamp const now
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	entt::entity const believed = memory.personas().data(persona).believed;
	investigation.accused = believed;
	impl_crime_log(csim::CrimeStep::Accused, character, believed, now);
	memory.irritate(persona, 80, csim::MemoryAction::BreakIn, now);
	csim::Crime const & crime = impl_crimes()[investigation.crime];
	if (!csim::memory_event_valid(crime.event)) { return; }
	csim::MemoryPersona const victim = (
		character == crime.victim
		? csim::skMemoryPersonaSelf
		: memory.personas().believedPersona(crime.victim)
			.value_or(csim::skMemoryPersonaSelf)
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = crime.event,
			.claim = {
				.action = csim::MemoryAction::BreakIn,
				.actorCount = 2u,
				.actors = { persona, victim, csim::skMemoryPersonaSentinel },
				.site = crime.home,
				.timestamp = now,
			},
			.perceived = UINT8_MAX,
			.salience = (
				csim::memory_action_notability(csim::MemoryAction::BreakIn)
			),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

static
auto impl_crime_investigate(
	entt::registry & registry,
	entt::entity const character,
	csim::CalendarTimestamp const now
) -> void
{
	auto & component = (
		registry.get<csim::CharacterComponentInvestigation>(character)
	);
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	for (csim::CrimeInvestigation & investigation : component.cases) {
		// -- still open
		u64 const days = (
			csim::calendar_day_index(now)
			- csim::calendar_day_index(investigation.noticed)
		);
		bool const open = (
			investigation.accused == entt::null && days <= skImplCrimeOpenDays
		);
		if (!open) { continue; }
		std::vector<csim::CrimeSuspect> const suspects = (
			csim::crime_suspects(registry, character, investigation)
		);
		if (suspects.empty()) { continue; }

		// -- asks the worst of them where they were
		csim::CrimeSuspect const top = suspects[0];
		if (!memory.personas().valid(top.persona)) { continue; }
		csim::Crime const & crime = impl_crimes()[investigation.crime];
		if (top.score >= skImplCrimeAsk) {
			memory.whereaboutsMut().inquire(top.persona, crime.ended);
		}

		// -- certain enough, or just about
		i32 const second = suspects.size() > 1u ? suspects[1].score : 0;
		bool const leads = top.score * 10 >= second * 13;
		bool const sure = top.score >= skImplCrimeSure && leads;
		bool const hunch = (
			days >= skImplCrimeHunchDays
			&& top.score >= skImplCrimeHunch
			&& top.score > second
		);
		bool const able = (
			memory.personas().data(top.persona).believed != entt::null
		);
		if (able && (sure || hunch)) {
			impl_crime_accuse(
				registry,
				character,
				investigation,
				top.persona,
				now
			);
		}
	}
}

auto csim::character_crime_question_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<ConversationQuestion>
{
	// -- an open case
	entt::registry const & registry = pickInfo.registry;
	auto const * const component = (
		registry.try_get<CharacterComponentInvestigation>(pickInfo.speaker)
	);
	if (!component) { return std::nullopt; }
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("crime-question"),
		}
	);
	for (CrimeInvestigation const & investigation : component->cases) {
		u64 const days = (
			calendar_day_index(pickInfo.timestamp)
			- calendar_day_index(investigation.noticed)
		);
		bool const open = (
			investigation.accused == entt::null && days <= skImplCrimeOpenDays
		);
		if (!open) { continue; }

		// -- someone new
		for (entt::entity const other : pickInfo.participants) {
			if (other == pickInfo.speaker) { continue; }
			if (std::ranges::contains(investigation.asked, other)) { continue; }
			if (!stream.nextChance(skImplCrimeQuestionChance)) { continue; }
			return ConversationQuestion {
				.asker = pickInfo.speaker,
				.asked = other,
				.content = {
					.kind = CommunicationKind::Question,
					.plan = {},
					.report = {
						.action = MemoryAction::Presence,
						.actorCount = 1u,
						.actors = {},
						.site = investigation.home,
						.timestamp = investigation.noticed,
						.confidence = 0u,
						.event = {},
					},
					.question = { .topic = MemoryTopic::Prowler },
				},
			};
		}
	}
	return std::nullopt;
}

auto csim::character_crime_answer(
	entt::registry const & registry,
	ConversationQuestion const & question
) -> CommunicationContent
{
	// -- nobody
	CommunicationContent content = question.content;
	content.kind = CommunicationKind::Answer;
	content.question.answer = CommunicationAnswer::Ignorant;
	auto const * const witness = (
		registry.try_get<CharacterComponentWitness>(question.asked)
	);
	if (!witness || !content.report.site) { return content; }

	// -- whoever was inside, or of whom it saw the most
	CrimeNotice const * best = nullptr;
	for (CrimeNotice const & notice : witness->notices) {
		bool const about = (
			notice.crime < impl_crimes().size()
			&& impl_crimes()[notice.crime].home == *content.report.site
		);
		if (!about) { continue; }
		auto const worth = [](CrimeNotice const & some) {
			return (
				(some.inside ? 1000u : 0u)
				+ (some.name ? 100u : 0u)
				+ some.traits.count()
			);
		};
		if (!best || worth(notice) > worth(*best)) { best = &notice; }
	}
	if (!best) { return content; }

	// -- unless that is a friend
	auto const & memory = (
		registry.get<CharacterComponentMemory>(question.asked)
	);
	std::optional<MemoryPersona> const persona = (
		best->name ? memory.personas().named(*best->name) : std::nullopt
	);
	if (persona && memory.liking(*persona) >= skImplCrimeCover) {
		content.question.lie = true;
		return content;
	}
	content.question.answer = CommunicationAnswer::Told;
	content.report.actors[0] = MemoryReportActor {
		.kind = (
			best->name
			? MemoryReportActorKind::Named
			: MemoryReportActorKind::Looks
		),
		.name = best->name.value_or(CharacterName {}),
		.looks = best->traits,
	};
	content.report.timestamp = best->timestamp;
	content.report.confidence = best->inside ? 100u : 50u;
	return content;
}

auto csim::character_crime_hear(
	CharacterCrimeHearInfo const & hearInfo
) -> void
{
	// -- an answer about the listener's own home
	CommunicationContent const & content = hearInfo.action.content;
	bool const answers = (
		content.kind == CommunicationKind::Answer
		&& content.question.topic == MemoryTopic::Prowler
		&& content.question.answer == CommunicationAnswer::Told
		&& content.report.site
		&& hearInfo.clear
	);
	if (!answers) { return; }
	auto * const component = (
		hearInfo.registry.try_get<CharacterComponentInvestigation>(
			hearInfo.listener
		)
	);
	if (!component) { return; }
	for (CrimeInvestigation & investigation : component->cases) {
		if (investigation.home != *content.report.site) { continue; }

		// -- that it didn't get from them before
		bool const before = std::ranges::contains(
			investigation.clues,
			hearInfo.action.speaker,
			&CrimeClue::teller
		);
		if (before) { continue; }
		MemoryReportActor const & actor = content.report.actors[0];
		bool const named = actor.kind == MemoryReportActorKind::Named;
		investigation.clues.emplace_back(
			CrimeClue {
				.name = named ? std::optional { actor.name } : std::nullopt,
				.traits = actor.looks,
				.weight = (
					content.report.confidence > 50u
					? skImplCrimeInside
					: skImplCrimeClose
				),
				.teller = hearInfo.action.speaker,
				.timestamp = content.report.timestamp,
			}
		);
	}
}

auto csim::character_crime_said(
	entt::registry & registry,
	entt::entity const speaker,
	SpeechAction const & action
) -> void
{
	CommunicationContent const & content = action.content;
	bool const asks = (
		content.kind == CommunicationKind::Question
		&& content.question.topic == MemoryTopic::Prowler
		&& content.report.site
	);
	if (!asks) { return; }
	auto * const component = (
		registry.try_get<CharacterComponentInvestigation>(speaker)
	);
	if (!component) { return; }
	for (CrimeInvestigation & investigation : component->cases) {
		if (investigation.home != *content.report.site) { continue; }
		investigation.asked.emplace_back(action.addressee);
	}
}

// -----------------------------------------------------------------------------
// -- crime system
// -----------------------------------------------------------------------------

// lets people find out about what happened while they were away
static
auto impl_crime_homecomings(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	if (now.tick % 10u != 0u) { return; }
	for (u32 index = 0u; index < impl_crimes().size(); ++index) {
		csim::Crime const & crime = impl_crimes()[index];
		bool const over = (
			crime.status == csim::CrimeStatus::Done
			|| crime.status == csim::CrimeStatus::Interrupted
		);
		bool const old = (
			csim::calendar_day_index(crime.ended) + skImplCrimeOpenDays
			< csim::calendar_day_index(now)
		);
		if (!over || old) { continue; }
		if (!csim::household_valid(crime.household)) { continue; }
		for (
			entt::entity const member
			: csim::household_members(crime.household)
		) {
			auto const & component = (
				registry.get<csim::CharacterComponentInvestigation>(member)
			);
			bool const knows = std::ranges::contains(
				component.cases,
				index,
				&csim::CrimeInvestigation::crime
			);
			bool const home = csim::world_site_contains(
				crime.home,
				impl_crime_position(registry, member)
			);
			if (knows || !home || !impl_crime_awake(registry, member)) {
				continue;
			}
			impl_crime_discover(registry, member, index, now);
		}
	}
}

static
auto impl_crimes_update(
	csim::ScheduleSystemContext const & context,
	u64 const worldSeed
) -> void
{
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	impl_crime_inclinations_drift(registry, now);
	impl_crime_tails_start(registry, now, worldSeed);

	// -- those looking for a home to rob
	for (
		entt::entity const character
		: registry.view<csim::CharacterComponentBurglar>()
	) {
		csim::BurglarStage const stage = (
			registry.get<csim::CharacterComponentBurglar>(character).stage
		);
		if (stage != csim::BurglarStage::Tailing) { continue; }
		impl_crime_tailing_update(
			csim::CharacterCasingInfo {
				.registry = registry,
				.thief = character,
				.timestamp = now,
				.worldSeed = worldSeed,
			}
		);
	}
	if (impl_crimes().empty()) { return; }

	// -- those at it
	for (u32 index = 0u; index < impl_crimes().size(); ++index) {
		csim::Crime const crime = impl_crimes()[index];
		if (!registry.valid(crime.thief)) { continue; }
		auto & burglar = (
			registry.get<csim::CharacterComponentBurglar>(crime.thief)
		);
		bool const active = (
			burglar.stage != csim::BurglarStage::None && burglar.crime == index
		);
		if (!active) { continue; }

		// -- seen about the house
		csim::ZonePosition const at = (
			impl_crime_position(registry, crime.thief)
		);
		bool const notable = (
			burglar.stage == csim::BurglarStage::Robbing
			|| burglar.stage == csim::BurglarStage::Leaving
			|| (
				burglar.stage == csim::BurglarStage::Set
				&& now >= burglar.slot
				&& impl_crime_near(crime, at)
			)
		);
		if (notable) {
			impl_crime_notices(registry, crime.thief, index, now);
		}
		switch (burglar.stage) {
			case csim::BurglarStage::None: break;
			case csim::BurglarStage::Tailing: break;
			case csim::BurglarStage::Casing:
				impl_crime_casing_update(
					csim::CharacterCasingInfo {
						.registry = registry,
						.thief = crime.thief,
						.timestamp = now,
						.worldSeed = worldSeed,
					}
				);
				break;
			case csim::BurglarStage::Set:
				impl_crime_set_update(context, crime.thief, burglar);
				break;
			case csim::BurglarStage::Robbing:
				impl_crime_robbing_update(context, crime.thief, burglar);
				break;
			case csim::BurglarStage::Leaving:
				impl_crime_leaving_update(registry, crime.thief, burglar, now);
				break;
		}
	}

	// -- and those it was done to
	impl_crime_homecomings(registry, now);
	for (
		entt::entity const character
		: registry.view<csim::CharacterComponentInvestigation>()
	) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % csim::skCalendarTicksPerHour != 0u) { continue; }
		impl_crime_investigate(registry, character, now);
	}
}

auto csim::characters_crime_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 26> const sections {{
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_write<CharacterComponentInclination>(),
		schedule_section_read<Tile>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<Venue>(),
		schedule_section_read<Household>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_append<SpeechAction>(),
		schedule_section_write<MemoryEvent>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<Crime>(),
		schedule_section_write<CharacterComponentBurglar>(),
		schedule_section_write<CharacterComponentWitness>(),
		schedule_section_write<CharacterComponentInvestigation>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_write<CharacterComponentFollow>(),
		schedule_section_write<CharacterComponentWatch>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-crime",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				impl_crimes_update(context, worldSeed);
			},
		}
	);
}
