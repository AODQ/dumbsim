#include <sim/character-crime-talk.hpp>

#include <sim/character-burglary.hpp>
#include <sim/crime-investigation.hpp>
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
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance of a line asking about whoever a thief is after, time between that,
//   and how much asking makes people wonder
static constexpr f32 skImplCrimeAskChance = 0.3f;
static constexpr csim::CalendarDuration skImplCrimeAsksApart = (
	csim::calendar_hours(6u)
);
static constexpr i32 skImplCrimeNosy = 10;

// how much someone seen inside, or only close, counts for
static constexpr u32 skImplCrimeInside = 60u;
static constexpr u32 skImplCrimeClose = 20u;

// liking from which people cover for someone
static constexpr i32 skImplCrimeCover = 40;

// chance of a line asking someone new about it
static constexpr f32 skImplCrimeQuestionChance = 0.5f;

auto csim::character_crime_topic(MemoryTopic const topic) -> bool
{
	return (
		topic == MemoryTopic::Prowler
		|| topic == MemoryTopic::Address
		|| topic == MemoryTopic::Schedule
	);
}

// returns a question for a thief to ask about whoever it is after
static
auto impl_crime_thief_question(
	csim::CharacterGossipPickInfo const & pickInfo
) -> std::optional<csim::ConversationQuestion>
{
	// -- after someone, now and then
	entt::registry const & registry = pickInfo.registry;
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(pickInfo.speaker)
	);
	if (!burglar || pickInfo.timestamp < burglar->nextAsk) {
		return std::nullopt;
	}
	bool const wants = (
		burglar->stage == csim::BurglarStage::None
		&& registry.valid(burglar->wanted)
		&& pickInfo.timestamp < burglar->wantedUntil
	);
	bool const cases = burglar->stage == csim::BurglarStage::Casing;
	if (!wants && !cases) { return std::nullopt; }
	entt::entity const about = wants ? burglar->wanted : burglar->target;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = csim::hash_tag("crime-thief-question"),
		}
	);
	if (!stream.nextChance(skImplCrimeAskChance)) { return std::nullopt; }

	// -- of someone there who isn't them
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(pickInfo.speaker)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(about)
	);
	if (!persona) { return std::nullopt; }
	for (entt::entity const other : pickInfo.participants) {
		bool const fits = (
			other != pickInfo.speaker
			&& other != about
			&& !std::ranges::contains(burglar->belief.residents(), other)
		);
		if (!fits) { continue; }
		csim::MemoryClaim const claim {
			.action = csim::MemoryAction::Presence,
			.actorCount = 1u,
			.actors = {
				*persona,
				csim::skMemoryPersonaSentinel,
				csim::skMemoryPersonaSentinel,
			},
			.site = std::nullopt,
			.timestamp = pickInfo.timestamp,
		};
		return csim::ConversationQuestion {
			.asker = pickInfo.speaker,
			.asked = other,
			.content = {
				.kind = csim::CommunicationKind::Question,
				.plan = {},
				.report = csim::memory_report_create(
					csim::MemoryReportCreateInfo {
						.claim = claim,
						.personas = memory.personas(),
						.confidence = 100u,
						.event = {},
					}
				),
				.question = {
					.topic = (
						wants
						? csim::MemoryTopic::Address
						: csim::MemoryTopic::Schedule
					),
				},
			},
		};
	}
	return std::nullopt;
}

auto csim::character_crime_question_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<ConversationQuestion>
{
	// -- up to something
	std::optional<ConversationQuestion> const sly = (
		impl_crime_thief_question(pickInfo)
	);
	if (sly) { return sly; }

	// -- or an open case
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
		if (!crime_investigation_open(investigation, pickInfo.timestamp)) {
			continue;
		}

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

// returns where someone lives and when they are out, as whoever was asked
//   knows it
static
auto impl_crime_answer_about(
	entt::registry const & registry,
	csim::ConversationQuestion const & question
) -> csim::CommunicationContent
{
	// -- someone it knows by that name
	csim::CommunicationContent content = question.content;
	content.kind = csim::CommunicationKind::Answer;
	content.question.answer = csim::CommunicationAnswer::Ignorant;
	csim::MemoryReportActor const & actor = content.report.actors[0];
	if (actor.kind != csim::MemoryReportActorKind::Named) { return content; }
	auto const & memory = (
		registry.get<csim::CharacterComponentMemory>(question.asked)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().named(actor.name)
	);
	if (!persona) { return content; }

	// -- unless that is a friend, who it wouldn't give away
	std::optional<csim::MemoryPersona> const asker = (
		memory.personas().believedPersona(question.asker)
	);
	i32 const trusted = asker ? memory.liking(*asker) : 0;
	bool const covers = (
		memory.liking(*persona) >= skImplCrimeCover
		&& trusted < skImplCrimeCover / 2
	);
	if (covers) {
		content.question.answer = csim::CommunicationAnswer::Refused;
		return content;
	}

	// -- where they live, as family or from seeing them there
	entt::entity const who = memory.personas().data(*persona).believed;
	auto const * const own = (
		registry.try_get<csim::CharacterComponentHousehold>(question.asked)
	);
	bool const family = (
		own
		&& registry.valid(who)
		&& csim::crime_lives(registry, who, own->household)
	);
	std::optional<csim::WorldSite> home {};
	if (family) { home = csim::household_home(own->household); }
	for (csim::MemoryFact const & fact : memory.factsAbout(*persona)) {
		if (fact.kind == csim::MemoryFactKind::LivesAt) { home = fact.site; }
	}
	if (question.content.question.topic == csim::MemoryTopic::Address) {
		if (!home) { return content; }
		content.report.site = home;
		content.question.answer = csim::CommunicationAnswer::Told;
		return content;
	}

	// -- or when they are at work, which family knows
	auto const * const job = (
		family ? registry.try_get<csim::CharacterComponentJob>(who) : nullptr
	);
	if (!job) { return content; }
	csim::CalendarTimestamp const now = question.content.report.timestamp;
	for (u64 ahead = 0u; ahead < csim::skCalendarDaysPerWeek; ++ahead) {
		u64 const day = csim::calendar_day_index(now) + ahead;
		csim::CalendarTimestamp const start = (
			csim::calendar_day_start(day) + job->shift.start
		);
		bool const works = (
			csim::work_shift_on_weekday(
				job->shift,
				csim::calendar_date(start).weekday
			)
			&& start > now
		);
		if (!works) { continue; }
		content.plan.start = start;
		content.plan.end = start + job->shift.length;
		content.question.answer = csim::CommunicationAnswer::Told;
		return content;
	}
	return content;
}

auto csim::character_crime_answer(
	entt::registry const & registry,
	ConversationQuestion const & question
) -> CommunicationContent
{
	// -- about someone else's home
	MemoryTopic const topic = question.content.question.topic;
	if (topic != MemoryTopic::Prowler) {
		return impl_crime_answer_about(registry, question);
	}

	// -- or nobody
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
			notice.crime < csim::crimes().size()
			&& csim::crime_mut(notice.crime).home == *content.report.site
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
	// -- or else whoever asked about the people living there
	CrimeNotice asking {};
	auto const & asker = registry.get<CharacterComponentMemory>(question.asked);
	for (CrimeAsked const & asked : witness->asked) {
		auto const * const home = (
			registry.valid(asked.about)
			? registry.try_get<CharacterComponentHousehold>(asked.about)
			: nullptr
		);
		std::optional<MemoryPersona> const persona = (
			asker.personas().believedPersona(asked.asker)
		);
		bool const fits = (
			!best
			&& home
			&& household_home(home->household) == *content.report.site
			&& persona
		);
		if (!fits) { continue; }
		MemoryPersonaData const & data = asker.personas().data(*persona);
		asking = CrimeNotice {
			.crime = 0u,
			.entity = asked.asker,
			.name = data.name,
			.traits = data.appearance.traits,
			.inside = false,
			.timestamp = asked.timestamp,
		};
		best = &asking;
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

// remembers being asked about someone's home, and takes in the answer to it
static
auto impl_crime_hear_about(
	csim::CharacterCrimeHearInfo const & hearInfo
) -> void
{
	// -- being asked
	entt::registry & registry = hearInfo.registry;
	csim::SpeechAction const & action = hearInfo.action;
	csim::CommunicationContent const & content = action.content;
	auto * const witness = (
		registry.try_get<csim::CharacterComponentWitness>(hearInfo.listener)
	);
	bool const asked = (
		content.kind == csim::CommunicationKind::Question
		&& action.addressee == hearInfo.listener
	);
	csim::MemoryReportActor const & actor = content.report.actors[0];
	auto & memory = (
		registry.get<csim::CharacterComponentMemory>(hearInfo.listener)
	);
	std::optional<csim::MemoryPersona> const about = (
		actor.kind == csim::MemoryReportActorKind::Named
		? memory.personas().named(actor.name)
		: std::nullopt
	);
	if (asked && witness && about) {
		witness->asked.emplace_back(
			csim::CrimeAsked {
				.asker = action.speaker,
				.about = memory.personas().data(*about).believed,
				.timestamp = action.timestamp,
			}
		);
		std::optional<csim::MemoryPersona> const asker = (
			memory.personas().believedPersona(action.speaker)
		);
		if (asker) {
			memory.distrustChange(*asker, skImplCrimeNosy, action.timestamp);
		}
		return;
	}

	// -- or the answer
	bool const answered = (
		content.kind == csim::CommunicationKind::Answer
		&& action.addressee == hearInfo.listener
		&& content.question.answer == csim::CommunicationAnswer::Told
		&& hearInfo.clear
	);
	auto * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(hearInfo.listener)
	);
	if (!answered || !burglar) { return; }
	bool const home = (
		content.question.topic == csim::MemoryTopic::Address
		&& content.report.site
		&& burglar->stage == csim::BurglarStage::None
	);
	if (home) { burglar->toldHome = content.report.site; }
	bool const hours = (
		content.question.topic == csim::MemoryTopic::Schedule
		&& burglar->stage == csim::BurglarStage::Casing
	);
	if (hours) {
		burglar->belief.recordTold(
			burglar->target,
			content.plan.start,
			content.plan.end
		);
	}
}

auto csim::character_crime_hear(
	CharacterCrimeHearInfo const & hearInfo
) -> void
{
	// -- about where someone lives
	CommunicationContent const & content = hearInfo.action.content;
	bool const homes = (
		content.question.topic == MemoryTopic::Address
		|| content.question.topic == MemoryTopic::Schedule
	);
	if (homes) {
		impl_crime_hear_about(hearInfo);
		return;
	}

	// -- an answer about the listener's own home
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
	// -- about someone's home
	CommunicationContent const & content = action.content;
	bool const sly = (
		content.kind == CommunicationKind::Question
		&& (
			content.question.topic == MemoryTopic::Address
			|| content.question.topic == MemoryTopic::Schedule
		)
	);
	auto * const burglar = registry.try_get<CharacterComponentBurglar>(speaker);
	if (sly && burglar) {
		burglar->asked += 1u;
		burglar->nextAsk = action.timestamp + skImplCrimeAsksApart;
		return;
	}

	// -- or its own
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
