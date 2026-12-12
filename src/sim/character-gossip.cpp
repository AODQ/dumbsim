#include <sim/character-gossip.hpp>

#include <sim/character-cult.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how interesting something has to be to be told, and what a name adds
static constexpr i32 skImplGossipInterestLeast = 60;
static constexpr i32 skImplGossipNamed = 25;

// how long something stays worth talking about
static constexpr csim::CalendarDuration skImplGossipFresh = (
	csim::calendar_days(2u)
);

// notability from which something is too good to keep to oneself, and how long
//   it stays so
static constexpr u8 skImplGossipJuicy = 70u;
static constexpr csim::CalendarDuration skImplGossipJuicyFresh = (
	csim::calendar_days(5u)
);

// time before saying the same again, and when someone else brings them up
static constexpr csim::CalendarDuration skImplGossipApart = (
	csim::calendar_hours(4u)
);
static constexpr csim::CalendarDuration skImplGossipTopicApart = (
	csim::calendar_hours(1u)
);

// how long someone is on everyone's mind after being brought up
static constexpr csim::CalendarDuration skImplGossipTopicTime { 45u };

// familiarity from which what others are up to is interesting
static constexpr u32 skImplGossipFamiliar = 20u;

// confidence below which hearsay is kept to oneself
static constexpr u8 skImplGossipConfidenceMin = 40u;

// returns true if someone in the conversation is who the speaker takes the
//   persona to be
static
auto impl_gossip_present(
	csim::CharacterGossipPickInfo const & pickInfo,
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona
) -> bool
{
	if (!memory.personas().valid(persona)) { return false; }
	entt::entity const believed = memory.personas().data(persona).believed;
	return (
		believed != pickInfo.speaker
		&& std::ranges::contains(pickInfo.participants, believed)
	);
}

// returns true if the claim is worth telling to the conversation
static
auto impl_gossip_worth_telling(
	csim::CharacterGossipPickInfo const & pickInfo,
	csim::CharacterComponentMemory const & memory,
	csim::MemoryClaim const & claim
) -> bool
{
	// -- nothing about cults by those in one
	auto const * const member = (
		pickInfo.registry.try_get<csim::CharacterComponentCult>(
			pickInfo.speaker
		)
	);
	bool const secret = (
		claim.action == csim::MemoryAction::Cult
		&& member
		&& member->cult.id != 0u
	);
	if (secret) { return false; }

	// -- still fresh
	bool const juicy = (
		csim::memory_action_notability(claim.action) >= skImplGossipJuicy
	);
	csim::CalendarDuration const fresh = (
		juicy ? skImplGossipJuicyFresh : skImplGossipFresh
	);
	if (pickInfo.timestamp > claim.timestamp + fresh) { return false; }

	// -- about someone, but nobody who is there
	bool known = false;
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		csim::MemoryPersona const persona = claim.actors[actor];
		if (impl_gossip_present(pickInfo, memory, persona)) { return false; }
		known = (
			known
			|| persona == csim::skMemoryPersonaSelf
			|| memory.personas().valid(persona)
		);
	}
	return known;
}

// returns how the speaker would refer to the person
static
auto impl_gossip_actor(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona
) -> csim::MemoryReportActor
{
	csim::MemoryClaim const claim {
		.action = csim::MemoryAction::Presence,
		.actorCount = 1u,
		.actors = {
			persona,
			csim::skMemoryPersonaSentinel,
			csim::skMemoryPersonaSentinel,
		},
		.site = std::nullopt,
		.timestamp = {},
	};
	return csim::memory_report_create(
		csim::MemoryReportCreateInfo {
			.claim = claim,
			.personas = memory.personas(),
			.confidence = 100u,
			.event = {},
		}
	).actors[0];
}

// returns everything the speaker could tell the conversation about others
static
auto impl_gossip_reports(
	csim::CharacterGossipPickInfo const & pickInfo,
	csim::CharacterComponentMemory const & memory
) -> std::vector<csim::MemoryReport>
{
	// -- everything seen worth telling
	std::vector<csim::MemoryReport> reports {};
	for (csim::MemoryEpisode const & episode : memory.episodes()) {
		if (!impl_gossip_worth_telling(pickInfo, memory, episode.claim)) {
			continue;
		}
		reports.emplace_back(
			csim::memory_report_create(
				csim::MemoryReportCreateInfo {
					.claim = episode.claim,
					.personas = memory.personas(),
					.confidence = episode.confidence,
					.event = episode.event,
				}
			)
		);
	}

	// -- everything heard, unless from someone who is there
	for (csim::MemoryHearsay const & hearsay : memory.hearsay()) {
		if (hearsay.confidence < skImplGossipConfidenceMin) { continue; }
		if (!impl_gossip_worth_telling(pickInfo, memory, hearsay.claim)) {
			continue;
		}
		bool const fromHere = (
			std::ranges::any_of(
				hearsay.sources,
				[&](csim::MemoryHearsaySource const & source) {
					return impl_gossip_present(pickInfo, memory, source.persona);
				}
			)
		);
		if (fromHere) { continue; }
		reports.emplace_back(
			csim::memory_report_create(
				csim::MemoryReportCreateInfo {
					.claim = hearsay.claim,
					.personas = memory.personas(),
					.confidence = hearsay.confidence,
					.event = hearsay.event,
				}
			)
		);
	}
	return reports;
}

// returns how interesting it would be to hear, which isn't much for anything
//   ordinary about nobody in particular
static
auto impl_gossip_interest(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryReport const & report,
	csim::CalendarTimestamp const now
) -> i32
{
	// -- what
	i32 interest = csim::memory_action_notability(report.action);

	// -- who, the better known the better
	i32 who = 0;
	for (u32 index = 0u; index < report.actorCount; ++index) {
		csim::MemoryReportActor const & actor = report.actors[index];
		if (actor.kind != csim::MemoryReportActorKind::Named) { continue; }
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().named(actor.name)
		);
		i32 const familiar = persona ? static_cast<i32>(
			csim::memory_persona_familiarity_percent(
				memory.personas().data(*persona).familiarity
			)
		) : 0;
		who = std::max(who, skImplGossipNamed + familiar / 4);
	}
	interest += who;

	// -- and when
	u64 const hours = (
		(now - report.timestamp).ticks / csim::skCalendarTicksPerHour
	);
	return interest - static_cast<i32>(hours / 4u);
}

// -----------------------------------------------------------------------------
// -- character gossip
// -----------------------------------------------------------------------------

auto csim::character_gossip_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<MemoryReport>
{
	auto const * const memory = (
		pickInfo.registry.try_get<CharacterComponentMemory>(pickInfo.speaker)
	);
	if (!memory) { return std::nullopt; }

	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("gossip"),
		}
	);
	std::vector<MemoryReport> const reports = (
		impl_gossip_reports(pickInfo, *memory)
	);

	// -- more about whoever was just talked about
	std::optional<MemoryTopicHeard> const & topic = memory->topic();
	bool const talking = (
		topic
		&& memory->personas().valid(topic->about)
		&& pickInfo.timestamp <= topic->timestamp + skImplGossipTopicTime
		&& !impl_gossip_present(pickInfo, *memory, topic->about)
	);
	if (talking) {
		MemoryReportActor const about = impl_gossip_actor(*memory, topic->about);
		std::vector<MemoryReport> more {};
		for (MemoryReport const & report : reports) {
			bool const fits = (
				std::ranges::contains(report.actors, about)
				&& !(
					report.action == topic->report.action
					&& report.timestamp == topic->report.timestamp
				)
				&& !memory->toldWithin(
					report,
					skImplGossipTopicApart,
					pickInfo.timestamp
				)
			);
			if (fits) { more.emplace_back(report); }
		}
		u32 const outspoken = (
			character_personality(pickInfo.registry, pickInfo.speaker)
			.outspokenness
		);
		bool const joins = stream.nextChance(
			std::min(static_cast<f32>(outspoken) / 100.0f, 0.8f)
		);
		if (joins && !more.empty()) {
			return more[
				stream.nextU32Range(0u, static_cast<u32>(more.size()))
			];
		}
	}

	return std::nullopt;
}

auto csim::character_rumor_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<MemoryReport>
{
	auto const * const memory = (
		pickInfo.registry.try_get<CharacterComponentMemory>(pickInfo.speaker)
	);
	if (!memory) { return std::nullopt; }
	std::optional<MemoryReport> best {};
	i32 most = skImplGossipInterestLeast - 1;
	for (
		MemoryReport const & report
		: impl_gossip_reports(pickInfo, *memory)
	) {
		bool const again = memory->toldWithin(
			report,
			skImplGossipApart,
			pickInfo.timestamp
		);
		if (again) { continue; }
		i32 const interest = (
			impl_gossip_interest(*memory, report, pickInfo.timestamp)
		);
		if (interest <= most) { continue; }
		best = report;
		most = interest;
	}
	return best;
}

// chance a line of small talk says what one thinks, when there is anything
static constexpr f32 skImplOpinionChance = 1.0f / 25.0f;

// how long something someone disagrees with stays on their mind
static constexpr csim::CalendarDuration skImplOpinionReplyTime { 40u };

// feelings weaker than this aren't worth mentioning
static constexpr i32 skImplOpinionLeast = 20;

// returns true if the kind of feeling is one people bring up in conversation
// the newer feelings stay unspoken until conversation knows what to make of
//   them
static
auto impl_opinion_kind_spoken(csim::MemoryTieKind const kind) -> bool
{
	switch (kind) {
		case csim::MemoryTieKind::Liking:
		case csim::MemoryTieKind::Household:
			return true;
		case csim::MemoryTieKind::Irritation:
		case csim::MemoryTieKind::Distrust:
		case csim::MemoryTieKind::Attraction:
		case csim::MemoryTieKind::Respect:
		case csim::MemoryTieKind::Fear:
			return false;
	}
	return false;
}

// returns true if the persona can be talked about in front of everyone
static
auto impl_opinion_about(
	csim::CharacterGossipPickInfo const & pickInfo,
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona
) -> bool
{
	if (persona == csim::skMemoryPersonaSelf) { return true; }

	// nobody cares about someone without a name
	return (
		memory.personas().valid(persona)
		&& memory.personas().data(persona).name
		&& !impl_gossip_present(pickInfo, memory, persona)
	);
}

auto csim::character_opinion_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<CharacterOpinion>
{
	auto const * const memory = (
		pickInfo.registry.try_get<CharacterComponentMemory>(pickInfo.speaker)
	);
	if (!memory) { return std::nullopt; }

	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("opinion"),
		}
	);
	CharacterPersonality const personality = (
		character_personality(pickInfo.registry, pickInfo.speaker)
	);
	auto const say = [&](MemoryTie const & tie) {
		bool const person = tie.to.kind == MemorySubjectKind::Person;
		MemoryClaim const claim {
			.action = MemoryAction::Opinion,
			.actorCount = static_cast<u8>(person ? 2u : 1u),
			.actors = { tie.from, tie.to.persona, skMemoryPersonaSentinel },
			.site = std::nullopt,
			.timestamp = pickInfo.timestamp,
		};
		return CharacterOpinion {
			.about = memory_report_create(
				MemoryReportCreateInfo {
					.claim = claim,
					.personas = memory->personas(),
					.confidence = 100u,
					.event = {},
				}
			),
			.opinion = {
				.kind = tie.kind,
				.strength = tie.strength,
				.about = person ? MemorySubject {} : tie.to,
			},
		};
	};

	// -- contradicts someone, the more readily the better it knows them
	std::optional<MemoryDisagreement> const & disagreement = (
		memory->disagreement()
	);
	bool const bothered = (
		disagreement
		&& pickInfo.timestamp < disagreement->timestamp + skImplOpinionReplyTime
		&& impl_gossip_present(pickInfo, *memory, disagreement->with)
	);
	if (bothered) {
		u32 const familiar = memory_persona_familiarity_percent(
			memory->personas().data(disagreement->with).familiarity
		);
		f32 const chance = (
			static_cast<f32>(personality.bluntness + familiar) / 200.0f
		);
		std::optional<MemoryTie> const own = (
			memory->ties().find(
				skMemoryPersonaSelf,
				disagreement->about,
				MemoryTieKind::Liking
			)
		);
		if (own && stream.nextChance(chance)) { return say(*own); }
	}

	// -- or has something to say about whoever was just talked about
	std::optional<MemoryTopicHeard> const & topic = memory->topic();
	bool const talking = (
		topic
		&& pickInfo.timestamp <= topic->timestamp + skImplGossipTopicTime
		&& impl_opinion_about(pickInfo, *memory, topic->about)
	);
	std::optional<MemoryTie> const ownTie = (
		talking
		? memory->ties().find(
			skMemoryPersonaSelf,
			topic->about,
			MemoryTieKind::Liking
		)
		: std::nullopt
	);
	bool const minds = (
		ownTie
		&& std::abs(static_cast<i32>(ownTie->strength)) >= skImplOpinionLeast
	);
	f32 const joins = static_cast<f32>(personality.outspokenness) / 300.0f;
	if (minds && stream.nextChance(joins)) { return say(*ownTie); }

	// -- or brings something up itself
	f32 const outspoken = static_cast<f32>(personality.outspokenness) / 50.0f;
	if (!stream.nextChance(skImplOpinionChance * outspoken)) {
		return std::nullopt;
	}

	// -- strong enough, about people who aren't there
	std::vector<MemoryTie> ties {};
	for (MemoryTie const & tie : memory->ties().ties()) {
		if (!impl_opinion_kind_spoken(tie.kind)) { continue; }
		if (std::abs(static_cast<i32>(tie.strength)) < skImplOpinionLeast) {
			continue;
		}
		bool const person = tie.to.kind == MemorySubjectKind::Person;
		bool const about = (
			impl_opinion_about(pickInfo, *memory, tie.from)
			&& (
				!person
				|| impl_opinion_about(pickInfo, *memory, tie.to.persona)
			)
		);
		if (about) { ties.emplace_back(tie); }
	}
	if (ties.empty()) { return std::nullopt; }

	// -- any kind of thing as likely as another, then any one of those
	std::vector<MemorySubjectKind> kinds {};
	for (MemoryTie const & tie : ties) {
		if (std::ranges::contains(kinds, tie.to.kind)) { continue; }
		kinds.emplace_back(tie.to.kind);
	}
	MemorySubjectKind const kind = (
		kinds[stream.nextU32Range(0u, static_cast<u32>(kinds.size()))]
	);
	std::erase_if(
		ties,
		[kind](MemoryTie const & tie) { return tie.to.kind != kind; }
	);
	return say(ties[stream.nextU32Range(0u, static_cast<u32>(ties.size()))]);
}

// chance a line makes up with someone there is an argument to make up for
static constexpr f32 skImplApologyChance = 1.0f / 8.0f;

// irritation above which nobody makes up
static constexpr i32 skImplApologyIrritation = 20;

auto csim::character_apology_pick(
	CharacterGossipPickInfo const & pickInfo
) -> entt::entity
{
	// -- someone there it argued with
	auto const * const memory = (
		pickInfo.registry.try_get<CharacterComponentMemory>(pickInfo.speaker)
	);
	if (!memory) { return entt::null; }
	entt::entity with = entt::null;
	for (entt::entity const other : pickInfo.participants) {
		if (other == pickInfo.speaker) { continue; }
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		bool const sorry = (
			persona
			&& memory->unresolved(*persona, pickInfo.timestamp)
			&& memory->irritation(*persona) <= skImplApologyIrritation
		);
		if (sorry) { with = other; }
	}
	if (with == entt::null) { return entt::null; }

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("apology"),
		}
	);
	f32 const forgiving = static_cast<f32>(
		character_personality(pickInfo.registry, pickInfo.speaker).forgiveness
	) / 50.0f;
	return stream.nextChance(skImplApologyChance * forgiving) ? with : entt::null;
}

auto csim::character_gossip_hear(
	CharacterGossipHearInfo const & hearInfo
) -> void
{
	entt::registry & registry = hearInfo.registry;
	auto * const memory = (
		registry.try_get<CharacterComponentMemory>(hearInfo.listener)
	);
	if (!memory) { return; }
	auto const * const name = (
		registry.try_get<CharacterComponentName>(hearInfo.listener)
	);
	MemoryHearInfo const heard {
		.report = hearInfo.action.content.report,
		.teller = hearInfo.speaker,
		.tellerEntity = hearInfo.action.speaker,
		.name = name ? std::optional { name->value } : std::nullopt,
		.timestamp = hearInfo.action.timestamp,
	};
	CommunicationOpinion const opinion = hearInfo.action.content.opinion;
	if (hearInfo.action.content.kind == CommunicationKind::Opinion) {
		memory->hearOpinion(
			heard,
			MemoryOpinionInfo {
				.kind = opinion.kind,
				.strength = opinion.strength,
				.about = opinion.about,
				.personality = character_personality(registry, hearInfo.listener),
			}
		);
		return;
	}
	memory->hear(heard);

	// -- and may have more to say about them
	for (MemoryReportActor const & actor : heard.report.actors) {
		if (actor.kind != MemoryReportActorKind::Named) { continue; }
		std::optional<MemoryPersona> const about = (
			memory->personas().named(actor.name)
		);
		if (!about) { continue; }
		memory->topicAssign(
			MemoryTopicHeard {
				.about = *about,
				.report = heard.report,
				.timestamp = heard.timestamp,
			}
		);
		break;
	}

	// -- and wonders what they were up to, if it knows them
	MemoryAction const action = heard.report.action;
	bool const absence = (
		action == MemoryAction::StoodUp || action == MemoryAction::Lateness
	);
	bool const named = (
		heard.report.actors[0].kind == MemoryReportActorKind::Named
	);
	if (!absence || !named) { return; }
	std::optional<MemoryPersona> const who = (
		memory->personas().named(heard.report.actors[0].name)
	);
	if (!who) { return; }
	u32 const familiar = memory_persona_familiarity_percent(
		memory->personas().data(*who).familiarity
	);
	if (familiar < skImplGossipFamiliar) { return; }
	memory->whereaboutsMut().inquire(*who, heard.report.timestamp);
}
