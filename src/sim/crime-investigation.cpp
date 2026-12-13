#include <sim/crime-investigation.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-burglary.hpp>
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
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how long people look closer at someone clearly up to something
static constexpr csim::CalendarDuration skImplCrimeLookCloser = (
	csim::calendar_minutes(10u)
);

// how long someone has to be about to be more than passing by
static constexpr csim::CalendarDuration skImplCrimeAWhile = (
	csim::calendar_minutes(3u)
);

// days a case is open for, and after which any hunch will do
static constexpr u64 skImplCrimeOpenDays = 6u;
static constexpr u64 skImplCrimeHunchDays = 3u;

// how much someone seen only close, or seen inside firsthand, counts for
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

// dislike from which someone is suspected without any clue, and how much so at
//   the most
static constexpr i32 skImplCrimeGrudge = 15;
static constexpr i32 skImplCrimeGrudgeMost = 30;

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

// lets someone living there know that it was broken into
auto csim::crime_discover(
	entt::registry & registry,
	entt::entity const character,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	csim::Crime const & crime = csim::crime_mut(index);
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

// lets everyone around remember who they see about the house
auto csim::crime_witnesses_notice(
	entt::registry & registry,
	entt::entity const thief,
	u32 const index,
	csim::CalendarTimestamp const now
) -> void
{
	csim::Crime const & crime = csim::crime_mut(index);

	// -- the thief at the door or inside is clearly up to something, and
	//   somewhere open to all, nobody else is worth remembering
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(thief)
	);
	bool const breakingIn = (
		burglar && burglar->stage == csim::BurglarStage::Robbing
	);
	bool const home = (
		csim::world_site_valid(crime.home)
		&& csim::world_site_kind(crime.home) == csim::WorldSiteKind::Home
	);
	auto const view = registry.view<
		csim::CharacterComponentWitness,
		csim::CharacterComponentMemory,
		csim::CharacterComponentPerception
	>();
	for (entt::entity const witness : view) {
		if (witness == thief || !csim::crime_awake(registry, witness)) {
			continue;
		}
		auto const & memory = view.get<csim::CharacterComponentMemory>(witness);
		for (csim::MemoryInView const & seen : memory.inView()) {
			// -- anyone who doesn't live there
			if (!registry.valid(seen.entity)) { continue; }
			if (csim::crime_lives(registry, seen.entity, crime.household)) {
				continue;
			}
			csim::ZonePosition const at = (
				registry.get<csim::CharacterComponentPosition>(seen.entity).value
			);
			bool const running = (
				seen.entity == thief
				&& crime.status == csim::CrimeStatus::Interrupted
				&& crime.caughtBy == witness
			);
			if (!running && !csim::crime_near(crime, at)) { continue; }
			bool const known = memory.personas().valid(seen.persona);
			std::optional<csim::CharacterName> const name = (
				known ? memory.personas().data(seen.persona).name : std::nullopt
			);
			u8 const familiarity = known ? static_cast<u8>(
				csim::memory_persona_familiarity_percent(
					memory.personas().data(seen.persona).familiarity
				)
			) : u8 { 0u };
			if (!name && seen.traits.count() == 0u) { continue; }
			bool const inside = (
				running || csim::world_site_contains(crime.home, at)
			);

			// -- and looks closer, when it is clearly up to something
			bool const suspicious = (
				seen.entity == thief && (inside || breakingIn)
			);
			if (!home && !suspicious) { continue; }
			auto * const watch = (
				registry.try_get<csim::CharacterComponentWatch>(witness)
			);
			if (suspicious && watch) {
				watch->subject = thief;
				watch->until = now + skImplCrimeLookCloser;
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
				if (name && (!seen.guess || !it->name)) {
					it->name = name;
					it->familiarity = familiarity;
				}
				it->faceSeen = it->faceSeen || !seen.guess;
				it->suspicious = it->suspicious || suspicious;
				it->last = now;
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
					.faceSeen = !seen.guess,
					.familiarity = familiarity,
					.suspicious = suspicious,
					.last = now,
				}
			);
		}
	}
}

auto csim::crime_notice_about(CrimeNotice const & notice) -> CalendarDuration
{
	return CalendarDuration {
		notice.last.tick - std::min(notice.timestamp.tick, notice.last.tick)
	};
}

auto csim::crime_notice_telling(CrimeNotice const & notice) -> bool
{
	return (
		notice.suspicious
		|| notice.inside
		|| crime_notice_about(notice) >= skImplCrimeAWhile
	);
}

auto csim::crime_notice_worth(CrimeNotice const & notice) -> u64
{
	u64 const about = std::min<u64>(
		crime_notice_about(notice).ticks / calendar_minutes(1u).ticks,
		999u
	);
	return (
		(notice.suspicious ? 1'000'000'000u : 0u)
		+ (notice.inside ? 100'000'000u : 0u)
		+ about * 1000u
		+ (notice.name ? 100u : 0u)
		+ notice.traits.count()
	);
}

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
	csim::Crime const & crime = csim::crime_mut(investigation.crime);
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
		if (!csim::crime_investigation_open(investigation, now)) { continue; }
		u64 const days = (
			csim::calendar_day_index(now)
			- csim::calendar_day_index(investigation.noticed)
		);
		std::vector<csim::CrimeSuspect> const suspects = (
			csim::crime_suspects(registry, character, investigation)
		);
		if (suspects.empty()) { continue; }

		// -- asks the worst of them where they were
		csim::CrimeSuspect const top = suspects[0];
		if (!memory.personas().valid(top.persona)) { continue; }
		csim::Crime const & crime = csim::crime_mut(investigation.crime);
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

// lets people find out about what happened while they were away
static
auto impl_crime_homecomings(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	if (now.tick % 10u != 0u) { return; }
	for (u32 index = 0u; index < csim::crimes().size(); ++index) {
		csim::Crime const & crime = csim::crime_mut(index);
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
				registry.get<csim::CharacterComponentPosition>(member).value
			);
			if (knows || !home || !csim::crime_awake(registry, member)) {
				continue;
			}
			csim::crime_discover(registry, member, index, now);
		}
	}
}

auto csim::crime_investigation_open(
	CrimeInvestigation const & investigation,
	CalendarTimestamp const now
) -> bool
{
	u64 const days = (
		calendar_day_index(now) - calendar_day_index(investigation.noticed)
	);
	return investigation.accused == entt::null && days <= skImplCrimeOpenDays;
}

auto csim::characters_investigation_update(
	entt::registry & registry,
	CalendarTimestamp const now
) -> void
{
	if (crimes().empty()) { return; }
	impl_crime_homecomings(registry, now);
	for (
		entt::entity const character
		: registry.view<CharacterComponentInvestigation>()
	) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skCalendarTicksPerHour != 0u) { continue; }
		impl_crime_investigate(registry, character, now);
	}
}
