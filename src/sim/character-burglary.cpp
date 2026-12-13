#include <sim/character-burglary.hpp>

#include <sim/character-casing.hpp>
#include <sim/character-inventory.hpp>
#include <sim/crime-investigation.hpp>
#include <sim/door.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>
#include <sim/house.hpp>
#include <sim/parcel.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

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

// how long it still wonders where someone it lost lives
static constexpr csim::CalendarDuration skImplCrimeWanted = (
	csim::calendar_days(1u)
);

// longest a house is kept an eye on
static constexpr csim::CalendarDuration skImplCrimeCasing = (
	csim::calendar_days(10u)
);

// ticks between thinking about when to break in
static constexpr u64 skImplCrimeThinkInterval = 20u;

// inclination gained from getting away with it, and lost by being caught
static constexpr i32 skImplCrimeEmboldened = 8;
static constexpr i32 skImplCrimeScared = -20;

// how long it takes, and how long it waits around for a chance
static constexpr csim::CalendarDuration skImplCrimeLength = (
	csim::calendar_hours(1u)
);
static constexpr csim::CalendarDuration skImplCrimeWindow = (
	csim::calendar_hours(2u)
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

// familiarity in percent from which whoever walks in knows who it is
static constexpr u32 skImplCrimeRecognised = 5u;

// chance each tick of waking up someone on the same floor, or another
static constexpr f32 skImplCrimeWakeNear = 1.0f / 400.0f;
static constexpr f32 skImplCrimeWakeFar = 1.0f / 1600.0f;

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
			&& !csim::crime_lives(registry, other, household)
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

// returns the plan the thief would make for the kind of place
static
auto impl_crime_plan_make(
	entt::registry const & registry,
	entt::entity const thief,
	csim::CrimePlanTarget const target
) -> csim::CrimePlan
{
	u32 const cautious = std::min<u32>(
		csim::character_personality_base(registry, thief).cautiousness,
		100u
	);
	u32 const inclined = static_cast<u32>(
		std::clamp(csim::character_inclination(registry, thief), 0, 100)
	);
	return csim::crime_plan_make(
		csim::CrimePlanMakeInfo {
			.target = target,
			.cautiousness = cautious,
			.inclination = inclined,
		}
	);
}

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
		registry.get<csim::CharacterComponentBurglar>(character).plan = (
			impl_crime_plan_make(registry, character, csim::CrimePlanTarget::Home)
		);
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
	u32 const asked = burglar.asked;
	u32 const askedLogged = burglar.askedLogged;
	burglar = {};
	burglar.restUntil = restUntil;
	burglar.asked = asked;
	burglar.askedLogged = askedLogged;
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

	// -- though it may find out by asking around
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(info.thief);
	burglar.wanted = target;
	burglar.wantedUntil = info.timestamp + skImplCrimeWanted;
}

// lets the thief act on what it was told, and owns up to what it asked
static
auto impl_crime_asking_update(csim::CharacterCasingInfo const & info) -> void
{
	// -- asked
	entt::registry & registry = info.registry;
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(info.thief);
	entt::entity const about = (
		burglar.stage == csim::BurglarStage::None
		? burglar.wanted
		: burglar.target
	);
	for (; burglar.askedLogged < burglar.asked; ++burglar.askedLogged) {
		impl_crime_log(
			csim::CrimeStep::AskedAround,
			info.thief,
			about,
			info.timestamp
		);
	}

	// -- and told where they live
	if (!burglar.toldHome) { return; }
	csim::WorldSite const home = *burglar.toldHome;
	burglar.toldHome.reset();
	bool const wants = (
		burglar.stage == csim::BurglarStage::None
		&& registry.valid(burglar.wanted)
	);
	if (!wants) { return; }
	(void)csim::crime_plan(
		registry,
		info.thief,
		burglar.wanted,
		home,
		info.timestamp
	);
}

// returns how sure the thief is of getting away with it right now
static
auto impl_crime_confidence(
	csim::CharacterComponentBurglar const & burglar,
	csim::CalendarTimestamp const now
) -> u32
{
	return csim::crime_plan_confidence(burglar.belief, now);
}

// puts the break-in on the thief's agenda, going to the door or into the store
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
	csim::Crime const & crime = csim::crime_mut(burglar.crime);
	csim::House const * const house = csim::house_of_site(crime.home);
	csim::ZoneRegion const region = (
		house
		? house->doorstep
		: csim::world_site_areas(crime.home)[0].region
	);
	auto & agenda = (
		info.registry.get<csim::CharacterComponentAgenda>(info.thief)
	);
	csim::CalendarTimestamp const end = at + skImplCrimeWindow;
	agenda.clear(at, end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Rob,
			.region = region,
			.start = at,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
	burglar.stage = csim::BurglarStage::Set;
	burglar.slot = at;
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
	csim::Crime & crime = csim::crime_mut(burglar.crime);
	crime.status = csim::CrimeStatus::GivenUp;
	crime.ended = now;
	impl_crime_log(csim::CrimeStep::GaveUp, thief, crime.victim, now);
	impl_crime_stop(registry, thief, now + skImplCrimeRestDone);
}

// goes ahead once it is sure enough of a time, or gives up
static
auto impl_crime_approach(csim::CharacterCasingInfo const & info) -> bool
{
	auto & burglar = (
		info.registry.get<csim::CharacterComponentBurglar>(info.thief)
	);
	std::optional<csim::CasingSlot> const slot = (
		csim::casing_slot_find(info, burglar.plan.needed)
	);
	if (!slot || slot->confidence < burglar.plan.needed) { return false; }
	impl_crime_set(info, slot->at);
	return true;
}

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
		household && !csim::crime_lives(registry, thief, *household)
	);
	if (!free || !fits) { return false; }

	// -- which it knows about from now on
	CrimePlan const plan = (
		crime_plan_step(burglar.plan)
		? burglar.plan
		: impl_crime_plan_make(registry, thief, CrimePlanTarget::Home)
	);
	impl_crime_stop(registry, thief, {});
	burglar.plan = plan;
	burglar.stage = BurglarStage::Casing;
	burglar.target = victim;
	burglar.crime = static_cast<u32>(csim::crimes().size());
	burglar.since = now;
	burglar.belief.site = home;
	burglar.belief.recordEntered(victim, now);
	(void)crime_add(
		Crime {
			.kind = CrimeKind::Burglary,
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

	// -- and keeps an eye on, or goes for as soon as it dares
	CrimePlanStep const * const found = crime_plan_step(burglar.plan);
	if (found && found->kind == CrimePlanStepKind::FindHome) {
		crime_plan_advance(burglar.plan, true, 100u, now);
	}
	CrimePlanStep const * const next = crime_plan_step(burglar.plan);
	if (next && next->kind == CrimePlanStepKind::Case) { return true; }
	CharacterCasingInfo const info {
		.registry = registry,
		.thief = thief,
		.timestamp = now,
		.worldSeed = 0u,
	};
	if (!impl_crime_approach(info)) { impl_crime_give_up(registry, thief, now); }
	return true;
}

// keeps an eye on the house until it is sure enough of a time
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
	csim::casing_watch_update(info);

	// -- now and then, once it can bring itself to
	u64 const stagger = now.tick + entt::to_integral(info.thief);
	if (stagger % skImplCrimeThinkInterval != 0u) { return; }
	i32 const inclined = csim::character_inclination(registry, info.thief);
	if (inclined < skImplCrimeInclinedRob) { return; }

	// -- right now, if everyone was seen leaving
	auto const done = [&]() {
		csim::crime_plan_advance(burglar.plan, true, 100u, now);
	};
	if (burglar.lurking && csim::casing_empty_now(info)) {
		done();
		impl_crime_set(info, now);
		return;
	}

	// -- or at a time it is sure enough of
	bool const watched = burglar.visits > 0u && !burglar.lurking;
	if (!watched) { return; }
	std::optional<csim::CasingSlot> const slot = (
		csim::casing_slot_find(info, burglar.plan.needed)
	);
	if (!slot || slot->confidence < burglar.plan.needed) { return; }
	done();
	impl_crime_set(info, slot->at);
}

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

	// -- back to keeping an eye on it, for those who planned to
	auto const cases = std::ranges::find(
		burglar.plan.steps,
		csim::CrimePlanStepKind::Case,
		&csim::CrimePlanStep::kind
	);
	bool const again = (
		cases != burglar.plan.steps.end() && burglar.tries < skImplCrimeTries
	);
	if (!again) {
		impl_crime_give_up(registry, thief, now);
		return;
	}
	burglar.stage = csim::BurglarStage::Casing;
	burglar.plan.current = static_cast<u8>(cases - burglar.plan.steps.begin());
	burglar.plan.since = now;
	burglar.plan.ticks = 0u;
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
			.place = registry.get<csim::CharacterComponentPosition>(crime.thief).value,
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
	csim::Crime & crime = csim::crime_mut(burglar.crime);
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
	csim::Crime & crime = csim::crime_mut(burglar.crime);
	if (crime.status == csim::CrimeStatus::Planned) { crime.started = now; }
	crime.status = csim::CrimeStatus::Interrupted;
	crime.caughtBy = by;
	csim::character_inclination_shift(registry, thief, skImplCrimeScared);
	impl_crime_log(csim::CrimeStep::Caught, thief, by, now);
	impl_crime_leave(registry, thief, burglar, now, true);

	// -- shouts, for everyone to look
	csim::ZonePosition const at = registry.get<csim::CharacterComponentPosition>(by).value;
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
		csim::ZonePosition const position = registry.get<csim::CharacterComponentPosition>(other).value;
		i32v2 const offset = position.position - at.position;
		bool const hears = (
			other != thief
			&& position.zone.id == at.zone.id
			&& std::max(std::abs(offset.x), std::abs(offset.y)) <= range
			&& csim::crime_awake(registry, other)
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
			// a good look, close up, at someone caught at it
			.faceSeen = true,
			.familiarity = static_cast<u8>(
				persona
				? csim::memory_persona_familiarity_percent(
					memory.personas().data(*persona).familiarity
				)
				: 0u
			),
			.suspicious = true,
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
	if (csim::crime_lives(registry, by, crime.household)) {
		csim::crime_discover(registry, by, burglar.crime, now);
	}
}

// returns true if anyone awake has the thief in sight, as far as it can tell
static
auto impl_crime_observed(
	entt::registry const & registry,
	entt::entity const thief
) -> bool
{
	for (
		entt::entity const other
		: registry.view<csim::CharacterComponentPerception>()
	) {
		// who it is aware of, rather than anyone behind its back
		bool const aware = csim::crime_sees(registry, thief, other);
		if (aware && csim::crime_sees(registry, other, thief)) { return true; }
	}
	return false;
}

// ticks it looks around for at the least, and picking a lock takes
static constexpr u32 skImplCrimeLookAroundTicks = 2u;
static constexpr u32 skImplCrimePickTicks = 10u;

// takes what there is to take
static
auto impl_crime_loot(
	entt::registry & registry,
	entt::entity const thief,
	csim::Crime const & crime,
	csim::CalendarTimestamp const now
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = now.tick,
			.entity = entt::to_integral(thief),
			.tag = csim::hash_tag("crime-loot"),
		}
	);
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(thief)
	);
	inventory.add(csim::ItemKind::Valuable, stream.nextU32Range(1u, 4u));
	if (!csim::household_valid(crime.household)) { return; }
	u32 food = 0u;
	while (food < 2u && csim::household_food_take(crime.household)) {
		food += 1u;
	}
	inventory.add(csim::ItemKind::Food, food);
}

// picks up every parcel left for the home, returns false when none is left
static
auto impl_crime_parcels_take(
	entt::registry & registry,
	entt::entity const thief,
	csim::Crime const & crime
) -> bool
{
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(thief)
	);
	std::vector<csim::Parcel> const lying {
		csim::parcels().begin(),
		csim::parcels().end(),
	};
	u32 taken = 0u;
	for (csim::Parcel const parcel : lying) {
		if (!(csim::parcel_data(parcel).to == crime.home)) { continue; }
		csim::parcel_take(parcel);
		inventory.add(csim::ItemKind::Package, 1u, crime.home.id);
		taken += 1u;
	}
	return taken > 0u;
}

// lets the thief go through the steps of its plan at the door, or in the store
static
auto impl_crime_set_update(
	csim::ScheduleSystemContext const & context,
	entt::entity const thief,
	csim::CharacterComponentBurglar & burglar
) -> void
{
	// -- in time, and on the way
	entt::registry & registry = context.registry;
	csim::CalendarTimestamp const now = context.timestamp;
	csim::Crime & crime = csim::crime_mut(burglar.crime);
	if (now >= burglar.slot + skImplCrimeWindow) {
		impl_crime_put_off(registry, thief, burglar, now);
		return;
	}
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(thief);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	if (!entry || entry->purpose != csim::CharacterAgendaPurpose::Rob) {
		return;
	}
	csim::CrimePlanStep const * const step = (
		csim::crime_plan_step(burglar.plan)
	);
	if (!step) { return; }
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(thief).value
	);
	u32 const confidence = impl_crime_confidence(burglar, now);
	csim::House const * const house = csim::house_of_site(crime.home);
	burglar.plan.ticks += 1u;
	auto const advance = [&](bool const worked) {
		csim::crime_plan_advance(burglar.plan, worked, confidence, now);
		if (burglar.plan.current != csim::skCrimePlanAbandon) { return; }

		// -- nothing left to fall back on
		impl_crime_log(csim::CrimeStep::Panicked, thief, crime.victim, now);
		auto & watch = registry.get<csim::CharacterComponentWatch>(thief);
		watch.stare.reset();
		impl_crime_put_off(registry, thief, burglar, now);
	};
	csim::CharacterCasingInfo const info {
		.registry = registry,
		.thief = thief,
		.timestamp = now,
		.worldSeed = 0u,
	};

	switch (step->kind) {
		// -- there
		case csim::CrimePlanStepKind::FindHome:
		case csim::CrimePlanStepKind::Case:
		case csim::CrimePlanStepKind::Approach:
			if (csim::zone_region_contains(entry->region, position)) {
				advance(true);
			}
			return;

		// -- with nobody about, turning to look every way
		case csim::CrimePlanStepKind::LookAround: {
			u32 const cautious = std::min<u32>(
				csim::character_personality(registry, thief).cautiousness,
				100u
			);
			u32 const longest = skImplCrimeLookAroundTicks + cautious / 25u;
			srat::array<i32v2, 4> const ways {{
				{ 0, -4 }, { 4, 0 }, { 0, 4 }, { -4, 0 },
			}};
			registry.get<csim::CharacterComponentWatch>(thief).stare = (
				csim::ZonePosition {
					.zone = position.zone,
					.position = position.position + ways[burglar.plan.ticks % 4u],
				}
			);
			if (impl_crime_observed(registry, thief)) {
				// waits for them to go, until it runs out of patience
				if (burglar.plan.ticks > longest * 4u) { advance(false); }
				return;
			}
			if (burglar.plan.ticks < longest) { return; }
			registry.get<csim::CharacterComponentWatch>(thief).stare.reset();
			advance(true);
			return;
		}

		// -- nobody up inside, as far as it can see through the door
		case csim::CrimePlanStepKind::Peek: {
			if (!house) {
				advance(true);
				return;
			}
			csim::CasingSeen const seen = (
				csim::casing_look_in(info, csim::house_door(*house).tile)
			);
			advance(seen.up == 0u);
			return;
		}

		// -- the door, which may be open
		case csim::CrimePlanStepKind::TryDoor: {
			if (!house) {
				advance(true);
				return;
			}
			burglar.atDoor = true;
			bool const opens = csim::door_pass(
				csim::DoorPassInfo {
					.registry = registry,
					.character = thief,
					.from = position,
					.to = csim::house_door(*house).tile,
					.timestamp = now,
				}
			);
			impl_crime_log(csim::CrimeStep::TriedDoor, thief, crime.victim, now);
			advance(opens);
			return;
		}

		// -- or picked, which takes a while
		case csim::CrimePlanStepKind::PickLock:
			burglar.atDoor = true;
			if (burglar.plan.ticks < skImplCrimePickTicks) { return; }
			csim::site_lock_set(crime.home, false);
			impl_crime_log(csim::CrimeStep::PickedLock, thief, crime.victim, now);
			advance(true);
			return;

		// -- in, which had better be empty
		case csim::CrimePlanStepKind::Enter:
			break;

		// -- shoplifting, or a parcel off the doorstep, out in the open
		case csim::CrimePlanStepKind::Take: {
			bool const outside = (
				!house
				|| !csim::crime_plan_has(
					burglar.plan,
					csim::CrimePlanStepKind::Enter
				)
			);
			if (!outside) { break; }
			bool taken = true;
			if (house) {
				taken = impl_crime_parcels_take(registry, thief, crime);
			} else {
				impl_crime_loot(registry, thief, crime, now);
			}
			if (!taken) {
				// someone took it in first
				impl_crime_leave(registry, thief, burglar, now, false);
				return;
			}
			crime.status = csim::CrimeStatus::Done;
			crime.started = now;
			impl_crime_log(csim::CrimeStep::Stole, thief, crime.victim, now);
			advance(true);
			impl_crime_leave(registry, thief, burglar, now, false);
			return;
		}
		case csim::CrimePlanStepKind::Leave:
			return;
	}

	// -- into the house itself
	if (!house) { return; }
	csim::ZoneRegion const inside = csim::household_home_area(crime.household);
	if (entry->region != inside) {
		agenda.clear(now, entry->end);
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Rob,
				.region = inside,
				.start = now,
				.end = entry->end,
			}
		);
		SRAT_ASSERT(added);
	}
	if (!csim::world_site_contains(crime.home, position)) { return; }
	burglar.atDoor = false;
	for (
		entt::entity const other
		: registry.view<csim::CharacterComponentPerception>()
	) {
		if (other == thief) { continue; }
		csim::ZonePosition const at = (
			registry.get<csim::CharacterComponentPosition>(other).value
		);
		if (!csim::world_site_contains(crime.home, at)) { continue; }
		if (csim::crime_sees(registry, other, thief)) {
			impl_crime_caught(context, thief, burglar, other);
			return;
		}
		bool const sleeps = !csim::crime_awake(registry, other);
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

	// -- and gets to it
	if (!csim::zone_region_contains(inside, position)) { return; }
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
	advance(true);
}

// lets the thief wake up those asleep
static
auto impl_crime_wake(
	entt::registry & registry,
	entt::entity const thief,
	csim::Crime const & crime,
	csim::CalendarTimestamp const now
) -> void
{
	u64 const floor = registry.get<csim::CharacterComponentPosition>(thief).value.zone.id;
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
		csim::ZonePosition const at = registry.get<csim::CharacterComponentPosition>(other).value;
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
	csim::Crime & crime = csim::crime_mut(burglar.crime);
	impl_crime_wake(registry, thief, crime, now);

	// -- or walks in
	for (
		entt::entity const other
		: registry.view<csim::CharacterComponentPerception>()
	) {
		if (other == thief) { continue; }
		bool const inside = csim::world_site_contains(
			crime.home,
			registry.get<csim::CharacterComponentPosition>(other).value
		);
		if (!inside || !csim::crime_sees(registry, other, thief)) { continue; }
		impl_crime_caught(context, thief, burglar, other);
		return;
	}

	// -- or it is done
	u64 const left = (
		registry.get<csim::CharacterComponentActivity>(thief).until.tick
	);
	if (now.tick < left) { return; }
	crime.status = csim::CrimeStatus::Done;
	impl_crime_loot(registry, thief, crime, now);
	csim::crime_plan_advance(burglar.plan, true, 100u, now);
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
		registry.get<csim::CharacterComponentPosition>(thief).value
	);
	if (!home && now < burglar.leavesUntil) { return; }
	registry.get<csim::CharacterComponentMovement>(thief).speed = burglar.speed;
	impl_crime_stop(registry, thief, now + skImplCrimeRestDone);
}

// inclination it takes to make the most of a chance, ticks between noticing
//   one, the chance of taking it with no scruples at all, and tiles a door may
//   be away
static constexpr i32 skImplCrimeInclinedPetty = 30;
static constexpr u64 skImplCrimeChanceInterval = 60u;
static constexpr f32 skImplCrimeChanceTaken = 0.05f;
static constexpr i32 skImplCrimeChanceNear = 8;

// hours of the day stores are worth trying
static constexpr u32 skImplCrimeStoreFirst = 8u;
static constexpr u32 skImplCrimeStoreLast = 20u;

// returns a store with a door close by, if any
static
auto impl_crime_store_near(
	csim::ZonePosition const & position
) -> std::optional<csim::WorldSite>
{
	for (csim::Door const door : csim::doors()) {
		csim::DoorData const & data = csim::door_data(door);
		bool const store = (
			csim::world_site_kind(data.site) == csim::WorldSiteKind::Store
		);
		if (!store || data.tile.zone.id != position.zone.id) { continue; }
		i32v2 const offset = data.tile.position - position.position;
		i32 const away = std::max(std::abs(offset.x), std::abs(offset.y));
		if (away <= skImplCrimeChanceNear) { return data.site; }
	}
	return std::nullopt;
}

// how much seeing a parcel left lying tempts someone, and the chance of
//   taking it at the most inclined
static constexpr i32 skImplCrimeParcelTempts = 1;
static constexpr f32 skImplCrimeParcelTaken = 0.4f;

// returns the home a parcel lying close by was left for, if not the
//   household's own
static
auto impl_crime_parcel_near(
	csim::ZonePosition const & position,
	csim::Household const own
) -> std::optional<csim::WorldSite>
{
	csim::WorldSite const home = csim::household_home(own);
	for (
		csim::Parcel const parcel
		: csim::parcels_near(position, skImplCrimeChanceNear)
	) {
		csim::WorldSite const to = csim::parcel_data(parcel).to;
		if (to == home || !csim::house_of_site(to)) { continue; }
		return to;
	}
	return std::nullopt;
}

// sets the thief to take what was left outside the home's door
static
auto impl_crime_parcel_plan(
	entt::registry & registry,
	entt::entity const thief,
	csim::WorldSite const home,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	std::optional<csim::Household> const household = (
		csim::house_household(home)
	);
	if (!household) { return; }
	entt::entity const victim = csim::household_members(*household)[0];
	auto & burglar = registry.get<csim::CharacterComponentBurglar>(thief);
	burglar = {};
	burglar.plan = impl_crime_plan_make(
		registry,
		thief,
		csim::CrimePlanTarget::Parcel
	);
	burglar.belief.site = home;
	burglar.target = victim;
	burglar.crime = static_cast<u32>(csim::crimes().size());
	burglar.since = now;
	(void)csim::crime_add(
		csim::Crime {
			.kind = csim::CrimeKind::PorchPiracy,
			.thief = thief,
			.victim = victim,
			.household = *household,
			.home = home,
			.status = csim::CrimeStatus::Planned,
			.planned = now,
			.started = {},
			.ended = {},
			.caughtBy = entt::null,
			.event = {},
		}
	);
	impl_crime_set(
		csim::CharacterCasingInfo {
			.registry = registry,
			.thief = thief,
			.timestamp = now,
			.worldSeed = worldSeed,
		},
		now
	);
}

// lets those with few scruples try a parcel, a house or a store they come
//   across
static
auto impl_crime_chances_take(
	entt::registry & registry,
	csim::CalendarTimestamp const now,
	u64 const worldSeed
) -> void
{
	auto const view = registry.view<
		csim::CharacterComponentBurglar,
		csim::CharacterComponentHousehold,
		csim::CharacterComponentActivity
	>();
	for (entt::entity const character : view) {
		// -- idle and out, now and then
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skImplCrimeChanceInterval != 0u) { continue; }
		auto & burglar = view.get<csim::CharacterComponentBurglar>(character);

		// -- someone else's parcel lying about tempts anyone passing
		csim::Household const own = (
			view.get<csim::CharacterComponentHousehold>(character).household
		);
		csim::ZonePosition const position = (
			registry.get<csim::CharacterComponentPosition>(character).value
		);
		std::optional<csim::WorldSite> const parcel = (
			impl_crime_parcel_near(position, own)
		);
		if (parcel) {
			csim::character_inclination_shift(
				registry,
				character,
				skImplCrimeParcelTempts
			);
		}
		i32 const inclined = csim::character_inclination(registry, character);
		bool const able = (
			burglar.stage == csim::BurglarStage::None
			&& now >= burglar.restUntil
			&& inclined >= skImplCrimeInclinedPetty
			&& view.get<csim::CharacterComponentActivity>(character).kind
				== csim::CharacterActivityKind::Idle
			&& !csim::character_following(registry, character)
		);
		if (!able) { continue; }
		if (csim::world_site_at(position)) { continue; }
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = now.tick,
				.entity = entt::to_integral(character),
				.tag = csim::hash_tag("crime-chance"),
			}
		);
		// -- a parcel to take, easier to talk oneself into
		f32 const share = static_cast<f32>(inclined) / 100.0f;
		if (parcel) {
			if (stream.nextChance(skImplCrimeParcelTaken * share)) {
				impl_crime_parcel_plan(
					registry,
					character,
					*parcel,
					now,
					worldSeed
				);
			}
			continue;
		}
		if (!stream.nextChance(skImplCrimeChanceTaken * share)) { continue; }

		// -- or someone else's home right there, or a store open for business
		csim::House const * const house = (
			csim::house_door_near(position, skImplCrimeChanceNear)
		);
		bool const theirs = house && house->site != csim::household_home(own);
		u32 const hour = csim::calendar_date(now).hour;
		bool const open = (
			hour >= skImplCrimeStoreFirst && hour < skImplCrimeStoreLast
		);
		std::optional<csim::WorldSite> const store = (
			theirs || !open ? std::nullopt : impl_crime_store_near(position)
		);
		if (!theirs && !store) { continue; }
		csim::WorldSite const site = theirs ? house->site : *store;
		std::optional<csim::Household> const household = (
			theirs ? csim::house_household(site) : std::nullopt
		);
		if (theirs && !household) { continue; }

		// -- if it dares, going by what little it knows
		csim::CrimePlan const plan = impl_crime_plan_make(
			registry,
			character,
			theirs
			? csim::CrimePlanTarget::HouseAtHand
			: csim::CrimePlanTarget::Store
		);
		csim::HouseBelief belief {};
		belief.site = site;
		u32 const confidence = csim::crime_plan_confidence(belief, now);
		if (theirs && confidence < plan.needed) { continue; }
		entt::entity const victim = (
			household
			? csim::household_members(*household)[0]
			: entt::entity { entt::null }
		);
		burglar = {};
		burglar.plan = plan;
		burglar.belief = belief;
		burglar.target = victim;
		burglar.crime = static_cast<u32>(csim::crimes().size());
		burglar.since = now;
		(void)csim::crime_add(
			csim::Crime {
				.kind = (
					theirs
					? csim::CrimeKind::Burglary
					: csim::CrimeKind::Shoplifting
				),
				.thief = character,
				.victim = victim,
				.household = household.value_or(csim::Household { 0u }),
				.home = site,
				.status = csim::CrimeStatus::Planned,
				.planned = now,
				.started = {},
				.ended = {},
				.caughtBy = entt::null,
				.event = {},
			}
		);
		impl_crime_set(
			csim::CharacterCasingInfo {
				.registry = registry,
				.thief = character,
				.timestamp = now,
				.worldSeed = worldSeed,
			},
			now
		);
	}
}

auto csim::characters_burglary_update(
	ScheduleSystemContext const & context,
	u64 const worldSeed
) -> void
{
	entt::registry & registry = context.registry;
	CalendarTimestamp const now = context.timestamp;
	impl_crime_tails_start(registry, now, worldSeed);
	impl_crime_chances_take(registry, now, worldSeed);

	// -- those looking for a home to rob
	for (
		entt::entity const character
		: registry.view<csim::CharacterComponentBurglar>()
	) {
		csim::CharacterCasingInfo const info {
			.registry = registry,
			.thief = character,
			.timestamp = now,
			.worldSeed = worldSeed,
		};
		impl_crime_asking_update(info);
		csim::BurglarStage const stage = (
			registry.get<csim::CharacterComponentBurglar>(character).stage
		);
		if (stage != csim::BurglarStage::Tailing) { continue; }
		impl_crime_tailing_update(info);
	}
	if (csim::crimes().empty()) { return; }

	// -- those at it
	for (u32 index = 0u; index < csim::crimes().size(); ++index) {
		csim::Crime const crime = csim::crimes()[index];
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
			registry.get<csim::CharacterComponentPosition>(crime.thief).value
		);
		bool const notable = (
			burglar.stage == csim::BurglarStage::Robbing
			|| burglar.stage == csim::BurglarStage::Leaving
			|| (
				burglar.stage == csim::BurglarStage::Set
				&& now >= burglar.slot
				&& csim::crime_near(crime, at)
			)
		);
		if (notable) {
			csim::crime_witnesses_notice(registry, crime.thief, index, now);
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

}
