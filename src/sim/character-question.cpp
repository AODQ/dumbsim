#include <sim/character-question.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-police.hpp>
#include <sim/character-romance.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/crime-investigation.hpp>
#include <sim/crime.hpp>
#include <sim/faith.hpp>
#include <sim/match.hpp>
#include <sim/police.hpp>
#include <sim/sampler.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance a line of small talk asks something, or tells where someone was
static constexpr f32 skImplQuestionChance = 0.35f;
static constexpr f32 skImplQuestionAccountChance = 1.0f / 12.0f;

// chance of asking for rumors, which happens once in a conversation at most
static constexpr f32 skImplQuestionRumorChance = 0.15f;

// feelings about something weaker than this aren't worth a word
static constexpr i32 skImplQuestionReplyLeast = 8;

// chance of asking about an absence, at the most, and others about someone
static constexpr f32 skImplQuestionAbsenceChance = 0.25f;
static constexpr f32 skImplQuestionOthersChance = 0.1f;

// most others asked about someone, and distrust from which they are
static constexpr u8 skImplQuestionOthersMax = 3u;
static constexpr i32 skImplQuestionOthersDistrust = 10;

// how much of a push being asked is
static constexpr i32 skImplQuestionPush = 25;

// how well someone has to be known to be pictured from a description, in
//   percent, how many traits have to match, and how many are named at most
static constexpr u32 skImplQuestionPictures = 10u;
static constexpr u32 skImplQuestionLooksShared = 3u;
static constexpr usize skImplQuestionLooksMost = 3u;

// how long either side of the time someone seen counts as then, how many
//   traits have to match, and how sure anyone is of a face in the crowd, at
//   least and at most
static constexpr csim::CalendarDuration skImplQuestionSeenAround = (
	csim::calendar_minutes(45u)
);
static constexpr u32 skImplQuestionSeenShared = 2u;
static constexpr u32 skImplQuestionSeenSure = 35u;
static constexpr u32 skImplQuestionSeenSureMost = 80u;

// how much more open anyone is to a police officer, who has a right to ask
static constexpr i32 skImplQuestionOfficer = 20;

// bluntness from which people would rather not answer than lie
static constexpr u8 skImplQuestionBlunt = 70u;

// familiarity from which people bring up faith
static constexpr u32 skImplQuestionFaithFamiliar = 20u;

// hour of the day before that is asked about
static constexpr u32 skImplQuestionHour = 20u;

// distrust that makes certain
static constexpr i32 skImplQuestionCertain = 80;

// how much distrust different things cause
static constexpr i32 skImplQuestionSaw = 100;
static constexpr i32 skImplQuestionChanged = 60;
static constexpr i32 skImplQuestionMissed = 35;
static constexpr i32 skImplQuestionMissedLarge = 8;
static constexpr i32 skImplQuestionUnlikely = 10;
static constexpr i32 skImplQuestionRefused = 20;
static constexpr i32 skImplQuestionConfirmed = -40;

// tiles of a place large enough to miss someone at
static constexpr i32 skImplQuestionLarge = 200;

// time between two accounts of the same moment
static constexpr csim::CalendarDuration skImplQuestionAround = (
	csim::calendar_hours(1u)
);

// how strongly people are thought to like what they say they do
static constexpr i32 skImplQuestionFavorite = 70;

// how much being lied to irritates
static constexpr i32 skImplQuestionLieIrritation = 70;

static
auto impl_question_memory(
	entt::registry const & registry,
	entt::entity const character
) -> csim::CharacterComponentMemory const *
{
	return registry.try_get<csim::CharacterComponentMemory>(character);
}

// returns how private the topic is
static
auto impl_question_private(csim::MemoryTopic const topic) -> i32
{
	switch (topic) {
		case csim::MemoryTopic::FavoriteTeam: return 5;
		case csim::MemoryTopic::FavoritePlace: return 10;
		case csim::MemoryTopic::Whereabouts: return 20;
		case csim::MemoryTopic::Faith: return 40;
		case csim::MemoryTopic::Rumor: return 0;
		case csim::MemoryTopic::Prowler: return 0;
		case csim::MemoryTopic::Address: return 25;
		case csim::MemoryTopic::Schedule: return 35;
		case csim::MemoryTopic::Contact: return 30;
	}
	return 0;
}

static
auto impl_question_around(
	csim::CalendarTimestamp const a,
	csim::CalendarTimestamp const b
) -> bool
{
	return (a < b ? b - a : a - b) <= skImplQuestionAround;
}

// returns a report of someone being somewhere, nobody in particular for
//   whoever is asked
static
auto impl_question_report(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const who,
	std::optional<csim::WorldSite> const site,
	csim::CalendarTimestamp const at
) -> csim::MemoryReport
{
	csim::MemoryClaim const claim {
		.action = csim::MemoryAction::Presence,
		.actorCount = 1u,
		.actors = {
			who,
			csim::skMemoryPersonaSentinel,
			csim::skMemoryPersonaSentinel,
		},
		.site = site,
		.timestamp = at,
	};
	return csim::memory_report_create(
		csim::MemoryReportCreateInfo {
			.claim = claim,
			.personas = memory.personas(),
			.confidence = 100u,
			.event = {},
		}
	);
}

// returns what the character likes the most of the kind, if anything
static
auto impl_question_favorite(
	csim::CharacterComponentMemory const & memory,
	csim::MemorySubjectKind const kind
) -> std::optional<csim::MemorySubject>
{
	std::optional<csim::MemorySubject> favorite {};
	i32 most = 0;
	for (csim::MemoryTie const & tie : memory.ties().ties()) {
		bool const fits = (
			tie.from == csim::skMemoryPersonaSelf
			&& tie.to.kind == kind
			&& tie.kind == csim::MemoryTieKind::Liking
			&& tie.strength > most
		);
		if (!fits) { continue; }

		// -- only places to go out to
		if (kind == csim::MemorySubjectKind::Place) {
			csim::WorldSite const site { tie.to.id };
			bool const out = (
				csim::world_site_valid(site)
				&& csim::world_site_kind(site) == csim::WorldSiteKind::Meeting
			);
			if (!out) { continue; }
		}
		favorite = tie.to;
		most = tie.strength;
	}
	return favorite;
}

// -----------------------------------------------------------------------------
// -- asking
// -----------------------------------------------------------------------------

auto csim::character_question_open(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other,
	MemoryTopic const topic,
	bool const asked
) -> bool
{
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, character)
	);
	if (!memory) { return false; }

	// -- how close they are
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(other)
	);
	i32 close = 0;
	if (persona) {
		i32 const familiar = static_cast<i32>(
			memory_persona_familiarity_percent(
				memory->personas().data(*persona).familiarity
			)
		);
		close = (familiar + memory->liking(*persona)) / 2;
	}

	// -- against how private it is
	i32 const outspoken = (
		(character_personality(registry, character).outspokenness - 50) / 2
	);
	i32 const push = asked ? skImplQuestionPush : 0;
	i32 const badge = (
		registry.all_of<CharacterComponentOfficer>(other)
		? skImplQuestionOfficer
		: 0
	);
	return close + outspoken + push + badge >= impl_question_private(topic);
}

// returns the topic the speaker would like to know about the other, if any
static
auto impl_question_topic(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona,
	csim::CalendarTimestamp const now
) -> std::optional<csim::MemoryTopic>
{
	struct Topic { csim::MemoryTopic topic; csim::MemorySubjectKind kind; };
	srat::array<Topic, 3> const topics {{
		{ csim::MemoryTopic::FavoriteTeam, csim::MemorySubjectKind::Team },
		{ csim::MemoryTopic::FavoritePlace, csim::MemorySubjectKind::Place },
		{ csim::MemoryTopic::Faith, csim::MemorySubjectKind::Faith },
	}};
	u32 const familiar = csim::memory_persona_familiarity_percent(
		memory.personas().data(persona).familiarity
	);
	for (Topic const & entry : topics) {
		if (memory.whereabouts().askedAt(persona, entry.topic)) { continue; }
		if (memory.favoriteOf(persona, entry.kind)) { continue; }
		bool const team = entry.topic == csim::MemoryTopic::FavoriteTeam;
		if (team && csim::teams().empty()) { continue; }
		bool const faith = entry.topic == csim::MemoryTopic::Faith;
		if (faith && familiar < skImplQuestionFaithFamiliar) { continue; }
		return entry.topic;
	}

	// -- or what those close have been up to
	bool const close = (
		std::ranges::contains(memory.whereabouts().close(), persona)
	);
	std::optional<csim::CalendarTimestamp> const asked = (
		memory.whereabouts().askedAt(persona, csim::MemoryTopic::Whereabouts)
	);
	bool const today = (
		asked
		&& csim::calendar_day_index(*asked) == csim::calendar_day_index(now)
	);
	bool const first = csim::calendar_day_index(now) == 0u;
	if (!close || today || first) { return std::nullopt; }
	return csim::MemoryTopic::Whereabouts;
}

auto csim::character_question_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<ConversationQuestion>
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, speaker)
	);
	if (!memory || pickInfo.participants.size() < 2u) { return std::nullopt; }
	CharacterPersonality const personality = (
		character_personality(registry, speaker)
	);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("question"),
		}
	);
	auto const ask = [&](
		entt::entity const asked,
		MemoryTopic const topic,
		MemoryPersona const who,
		CalendarTimestamp const at
	) {
		return ConversationQuestion {
			.asker = speaker,
			.asked = asked,
			.content = {
				.kind = CommunicationKind::Question,
				.plan = {},
				.report = impl_question_report(*memory, who, std::nullopt, at),
				.question = { .topic = topic },
			},
		};
	};
	auto const other = [&]() {
		usize const count = pickInfo.participants.size();
		usize const self = static_cast<usize>(
			std::ranges::find(pickInfo.participants, speaker)
			- pickInfo.participants.begin()
		);
		usize const offset = (
			stream.nextU32Range(1u, static_cast<u32>(count))
		);
		return pickInfo.participants[(self + offset) % count];
	};

	// -- where someone was
	for (MemoryInquiry const & inquiry : memory->whereabouts().inquiries()) {
		if (!memory->personas().valid(inquiry.persona)) { continue; }
		MemoryPersonaData const & data = (
			memory->personas().data(inquiry.persona)
		);
		bool const there = (
			std::ranges::contains(pickInfo.participants, data.believed)
		);
		if (there && !inquiry.asked) {
			u32 const familiar = (
				memory_persona_familiarity_percent(data.familiarity)
			);
			f32 const part = (
				static_cast<f32>(personality.bluntness + familiar) / 200.0f
			);
			if (!stream.nextChance(skImplQuestionAbsenceChance * part)) {
				continue;
			}
			return ask(
				data.believed,
				MemoryTopic::Whereabouts,
				skMemoryPersonaSentinel,
				inquiry.at
			);
		}

		// -- from others, behind their back
		bool const others = (
			!there
			&& data.name
			&& inquiry.others < skImplQuestionOthersMax
			&& memory->distrust(inquiry.persona) >= skImplQuestionOthersDistrust
		);
		if (!others) { continue; }
		if (!stream.nextChance(skImplQuestionOthersChance)) { continue; }
		return ask(
			other(),
			MemoryTopic::Whereabouts,
			inquiry.persona,
			inquiry.at
		);
	}

	// -- or what is going on
	bool const curious = (
		!pickInfo.rumorAsked && stream.nextChance(skImplQuestionRumorChance)
	);
	if (curious) {
		return ask(
			other(),
			MemoryTopic::Rumor,
			skMemoryPersonaSentinel,
			pickInfo.timestamp
		);
	}

	// -- or has it out with a partner it believes is seeing someone else
	std::optional<ConversationQuestion> const accusation = (
		character_accuse_pick(pickInfo)
	);
	if (accusation) { return accusation; }

	// -- or ends things with someone it can't stand being with any more, who
	//   takes its leave
	entt::entity const leaving = character_breakup_pick(pickInfo);
	if (leaving != entt::null) {
		return ConversationQuestion {
			.asker = speaker,
			.asked = leaving,
			.content = {
				.kind = CommunicationKind::BreakUp,
				.plan = {},
			},
		};
	}

	// -- or asks someone to take things further, who answers it next
	std::optional<CharacterProposalPick> const proposal = (
		character_propose_pick(pickInfo)
	);
	if (proposal) {
		return ConversationQuestion {
			.asker = speaker,
			.asked = proposal->who,
			.content = {
				.kind = CommunicationKind::Propose,
				.plan = {},
				.romance = proposal->stage,
			},
		};
	}

	// -- or flirts with someone it fancies, who answers it next
	entt::entity const fancied = character_flirt_pick(pickInfo);
	if (fancied != entt::null) {
		return ConversationQuestion {
			.asker = speaker,
			.asked = fancied,
			.content = {
				.kind = CommunicationKind::Flirt,
				.plan = {},
			},
		};
	}

	// -- or passes on who is seeing whom, said to everyone
	std::optional<CommunicationContent> const scandal = (
		character_romance_gossip_pick(pickInfo)
	);
	if (scandal) {
		return ConversationQuestion {
			.asker = speaker,
			.asked = entt::null,
			.content = *scandal,
		};
	}

	// -- or a way to message someone it likes
	entt::entity const wanted = character_contact_ask_pick(pickInfo);
	if (wanted != entt::null) {
		return ask(
			wanted,
			MemoryTopic::Contact,
			skMemoryPersonaSentinel,
			pickInfo.timestamp
		);
	}

	// -- or getting to know someone
	f32 const outspoken = static_cast<f32>(personality.outspokenness) / 50.0f;
	if (!stream.nextChance(skImplQuestionChance * outspoken)) {
		return std::nullopt;
	}
	entt::entity const asked = other();
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(asked)
	);
	if (!persona) { return std::nullopt; }
	std::optional<MemoryTopic> const topic = (
		impl_question_topic(*memory, *persona, pickInfo.timestamp)
	);
	if (!topic) { return std::nullopt; }
	bool const whereabouts = *topic == MemoryTopic::Whereabouts;
	u64 const today = calendar_day_index(pickInfo.timestamp);
	CalendarTimestamp const yesterday = (
		calendar_day_start(whereabouts ? today - 1u : today)
		+ calendar_hours(skImplQuestionHour)
	);
	return ask(
		asked,
		*topic,
		skMemoryPersonaSentinel,
		whereabouts ? yesterday : pickInfo.timestamp
	);
}

auto csim::character_account_pick(
	CharacterGossipPickInfo const & pickInfo
) -> std::optional<CommunicationContent>
{
	// -- feels like it
	entt::registry const & registry = pickInfo.registry;
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, pickInfo.speaker)
	);
	if (!memory) { return std::nullopt; }
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("account"),
		}
	);
	if (!stream.nextChance(skImplQuestionAccountChance)) {
		return std::nullopt;
	}

	// -- only among those it would tell
	bool trusted = true;
	bool close = false;
	std::vector<MemoryPersona> listeners {};
	for (entt::entity const other : pickInfo.participants) {
		if (other == pickInfo.speaker) { continue; }
		trusted = trusted && character_question_open(
			registry,
			pickInfo.speaker,
			other,
			MemoryTopic::Whereabouts,
			false
		);
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		if (!persona) { continue; }
		listeners.emplace_back(*persona);
		close = (
			close
			|| std::ranges::contains(memory->whereabouts().close(), *persona)
		);
	}
	if (!trusted || !close) { return std::nullopt; }

	// -- somewhere it went, unless it is a secret
	std::vector<MemoryStay> stays {};
	for (MemoryStay const & stay : memory->whereabouts().own()) {
		bool const out = (
			stay.site
			&& world_site_valid(*stay.site)
			&& world_site_kind(*stay.site) == WorldSiteKind::Meeting
			&& stay.to + skImplQuestionAround < pickInfo.timestamp
		);
		if (!out) { continue; }
		bool const secret = std::ranges::any_of(
			listeners,
			[&](MemoryPersona const listener) {
				return (
					memory->whereabouts().secretAt(stay.from, listener)
					.has_value()
				);
			}
		);
		if (!secret) { stays.emplace_back(stay); }
	}
	if (stays.empty()) { return std::nullopt; }
	MemoryStay const & stay = (
		stays[stream.nextU32Range(0u, static_cast<u32>(stays.size()))]
	);
	return CommunicationContent {
		.kind = CommunicationKind::Account,
		.plan = {},
		.report = impl_question_report(
			*memory,
			skMemoryPersonaSelf,
			stay.site,
			stay.from
		),
		.question = {
			.topic = MemoryTopic::Whereabouts,
			.answer = CommunicationAnswer::Told,
		},
	};
}

// -----------------------------------------------------------------------------
// -- answering
// -----------------------------------------------------------------------------

// returns somewhere the character could have been instead, nothing when just
//   out and about
static
auto impl_question_invent(
	entt::registry const & registry,
	entt::entity const character,
	csim::MemoryPersona const asker,
	csim::MemorySecretKind const kind,
	csim::CalendarTimestamp const at
) -> std::optional<csim::WorldSite>
{
	csim::CharacterComponentMemory const & memory = (
		*impl_question_memory(registry, character)
	);
	std::optional<csim::MemoryStay> const truth = (
		memory.whereabouts().ownAt(at)
	);

	// -- what first comes to mind
	std::vector<csim::WorldSite> excuses {};
	auto const add = [&](csim::ZoneRegion const region) {
		std::optional<csim::WorldSite> const site = (
			csim::world_site_of_region(region)
		);
		if (site) { excuses.emplace_back(*site); }
	};
	auto const * const job = (
		registry.try_get<csim::CharacterComponentJob>(character)
	);
	srat::slice<csim::TransitLine const> const lines = csim::transit_lines();
	switch (kind) {
		// -- stuck at work
		case csim::MemorySecretKind::Dinner:
			if (job) { add(job->desks); }
			break;
		// -- the tram was late
		case csim::MemorySecretKind::Work:
			if (lines.empty()) { break; }
			excuses.emplace_back(
				csim::vehicle_data(
					csim::transit_vehicle_data(
						csim::transit_line_vehicles(lines[0])[0]
					).vehicle
				).site
			);
			break;
		// -- alone at the park
		case csim::MemorySecretKind::Cult:
		case csim::MemorySecretKind::Crime:
		case csim::MemorySecretKind::Company:
			for (csim::Venue const venue : csim::venues()) {
				csim::VenueCreateInfo const & info = csim::venue_info(venue);
				if (info.kind == csim::VenueKind::Park) { add(info.region); }
			}
			break;
	}
	srat::slice<csim::Venue const> const venues = csim::venues();
	for (usize index = 0u; index < venues.size(); ++index) {
		usize const at = (entt::to_integral(character) + index) % venues.size();
		add(csim::venue_info(venues[at]).region);
	}

	// -- that the asker doesn't know to be wrong
	for (csim::WorldSite const site : excuses) {
		if (truth && truth->site == site) { continue; }
		bool const known = (
			memory.personas().valid(asker)
			&& (
				memory.whereabouts().spottedAt(asker, at) == site
				|| memory.whereabouts().expectedAt(asker, at) == site
			)
		);
		if (!known) { return site; }
	}
	return std::nullopt;
}

auto csim::character_question_answer(
	entt::registry const & registry,
	ConversationQuestion const & question
) -> CommunicationContent
{
	// -- flirted with, which it returns or not
	CommunicationContent content = question.content;
	if (question.content.kind == CommunicationKind::Flirt) {
		content.kind = character_flirt_answer(
			registry,
			question.asked,
			question.asker
		);
		return content;
	}

	// -- or accused, which it denies, admits or confesses
	if (question.content.kind == CommunicationKind::Accuse) {
		return character_accuse_answer(
			registry,
			question.asked,
			question.asker,
			question.content
		);
	}

	// -- or left, which it walks away from
	if (question.content.kind == CommunicationKind::BreakUp) {
		content.kind = CommunicationKind::Farewell;
		return content;
	}

	// -- or asked to take things further, which it agrees to or not
	if (question.content.kind == CommunicationKind::Propose) {
		content.kind = character_propose_answer(
			registry,
			question.asked,
			question.asker,
			question.content.romance
		);
		return content;
	}

	// -- nothing to say
	content.kind = CommunicationKind::Answer;
	content.question.answer = CommunicationAnswer::Refused;
	entt::entity const character = question.asked;
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, character)
	);
	if (!memory) { return content; }
	MemoryTopic const topic = question.content.question.topic;

	// -- a way to message it, to those it doesn't mind hearing from
	if (topic == MemoryTopic::Contact) {
		bool const willing = (
			character_contact_willing(registry, character, question.asker)
		);
		content.question.answer = (
			willing ? CommunicationAnswer::Told : CommunicationAnswer::Refused
		);
		return content;
	}
	bool const open = (
		character_question_open(registry, character, question.asker, topic, true)
	);

	// -- what it likes
	auto const answer = [&](std::optional<MemorySubject> const subject) {
		content.question.answer = (
			subject ? CommunicationAnswer::Told : CommunicationAnswer::Ignorant
		);
		content.question.subject = subject.value_or(MemorySubject {});
	};
	if (topic != MemoryTopic::Whereabouts && !open) { return content; }
	switch (topic) {
		case MemoryTopic::Whereabouts: break;
		case MemoryTopic::Contact: return content;
		// told as gossip instead, if there is any
		case MemoryTopic::Prowler:
		case MemoryTopic::Address:
		case MemoryTopic::Schedule:
			return character_crime_answer(registry, question);
		case MemoryTopic::Rumor:
			content.question.answer = CommunicationAnswer::Ignorant;
			return content;
		case MemoryTopic::FavoritePlace:
			answer(impl_question_favorite(*memory, MemorySubjectKind::Place));
			return content;
		case MemoryTopic::FavoriteTeam:
			answer(impl_question_favorite(*memory, MemorySubjectKind::Team));
			return content;
		case MemoryTopic::Faith: {
			auto const * const faith = (
				registry.try_get<CharacterComponentFaith>(character)
			);
			answer(MemorySubject { faith ? faith->faith : Faith::None });
			return content;
		}
	}

	// -- where someone else was
	CalendarTimestamp const at = question.content.report.timestamp;
	MemoryWhereabouts const & whereabouts = memory->whereabouts();
	auto const there = [&](
		MemoryPersona const who,
		std::optional<WorldSite> const site,
		CommunicationAnswer const said
	) {
		content.report = impl_question_report(*memory, who, site, at);
		content.question.answer = said;
	};
	MemoryReportActor const & about = question.content.report.actors[0];
	if (about.kind != MemoryReportActorKind::Unknown) {
		std::optional<MemoryPersona> const who = (
			about.kind == MemoryReportActorKind::Named
			? memory->personas().named(about.name)
			: std::nullopt
		);
		std::optional<WorldSite> site = (
			who ? whereabouts.spottedAt(*who, at) : std::nullopt
		);
		for (MemoryAccount const & account : whereabouts.accounts()) {
			bool const fits = (
				!site
				&& who
				&& account.persona == *who
				&& impl_question_around(account.at, at)
			);
			if (fits) { site = account.site; }
		}
		content.question.answer = CommunicationAnswer::Ignorant;
		if (site) { there(*who, site, CommunicationAnswer::Told); }
		return content;
	}

	// -- itself, which may be a secret
	MemoryPersona const asker = (
		memory->personas().believedPersona(question.asker)
		.value_or(skMemoryPersonaSentinel)
	);
	std::optional<MemorySecret> const secret = whereabouts.secretAt(at, asker);
	if (secret) {
		// -- something it already came up with, or something new
		std::optional<MemoryLie> const before = whereabouts.lieAt(at);
		u8 const blunt = (
			character_personality_base(registry, character).bluntness
		);
		if (!before && blunt >= skImplQuestionBlunt) {
			there(skMemoryPersonaSelf, std::nullopt, CommunicationAnswer::Refused);
			return content;
		}
		there(
			skMemoryPersonaSelf,
			(
				before
				? before->site
				: impl_question_invent(registry, character, asker, secret->kind, at)
			),
			CommunicationAnswer::Told
		);
		content.question.lie = true;
		return content;
	}
	if (!open) {
		there(skMemoryPersonaSelf, std::nullopt, CommunicationAnswer::Refused);
		return content;
	}
	std::optional<MemoryStay> const stay = whereabouts.ownAt(at);
	bool const gone = stay && stay->site && !world_site_valid(*stay->site);
	there(
		skMemoryPersonaSelf,
		stay && !gone ? stay->site : std::nullopt,
		stay ? CommunicationAnswer::Told : CommunicationAnswer::Ignorant
	);
	return content;
}

auto csim::character_question_looks_like(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const asker,
	CharacterTraits const & looks
) -> std::optional<std::vector<CharacterLooksLike>>
{
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, character)
	);
	if (!memory) { return std::vector<CharacterLooksLike> {}; }
	bool const open = character_question_open(
		registry,
		character,
		asker,
		MemoryTopic::Prowler,
		true
	);
	if (!open) { return std::nullopt; }

	// -- everyone it knows well enough to picture, who looks like that
	struct Fit { CharacterLooksLike who; u32 shared; };
	std::vector<Fit> fits {};
	MemoryPersonaTable const & personas = memory->personas();
	for (MemoryPersona const persona : personas.personas()) {
		MemoryPersonaData const & data = personas.data(persona);
		CharacterTraits const & traits = data.appearance.traits;
		bool const fitsLooks = (
			data.name
			&& memory_persona_familiarity_percent(data.familiarity)
				>= skImplQuestionPictures
			&& traits.shared(looks) >= skImplQuestionLooksShared
			&& traits.agrees(looks)
		);
		if (!fitsLooks) { continue; }
		fits.emplace_back(
			Fit {
				.who = { .name = *data.name, .looks = traits },
				.shared = traits.shared(looks),
			}
		);
	}
	std::ranges::stable_sort(fits, std::greater {}, &Fit::shared);
	std::vector<CharacterLooksLike> people {};
	for (Fit const & fit : fits) {
		if (people.size() >= skImplQuestionLooksMost) { break; }
		people.emplace_back(fit.who);
	}
	return people;
}

auto csim::character_question_seen_like(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const asker,
	CharacterTraits const & looks,
	WorldSite const site,
	CalendarTimestamp const at
) -> std::optional<CharacterSeenLike>
{
	CharacterSeenLike nobody {
		.looks = {},
		.confidence = 0u,
		.name = std::nullopt,
		.at = at,
	};
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, character)
	);
	if (!memory) { return nobody; }
	bool const open = character_question_open(
		registry,
		character,
		asker,
		MemoryTopic::Prowler,
		true
	);
	if (!open) { return std::nullopt; }
	auto const around = [&](
		CalendarTimestamp const from,
		CalendarTimestamp const to
	) {
		return (
			from <= at + skImplQuestionSeenAround
			&& at <= to + skImplQuestionSeenAround
		);
	};
	auto const fitting = [&](CharacterTraits const & seen) -> u32 {
		u32 const shared = seen.shared(looks);
		bool const fits = (
			shared >= std::min(looks.count(), skImplQuestionSeenShared)
			&& seen.agrees(looks)
		);
		return fits ? shared : 0u;
	};

	// -- anyone it noticed about a house while it was broken into, even only
	//   passing by
	auto const * const witness = (
		registry.try_get<CharacterComponentWitness>(character)
	);
	CrimeNotice const * noticed = nullptr;
	u32 noticedShared = 0u;
	if (witness) {
		for (CrimeNotice const & notice : witness->notices) {
			bool const there = (
				notice.crime < crimes().size()
				&& crimes()[notice.crime].home == site
				&& around(notice.timestamp, notice.last)
			);
			if (!there) { continue; }
			u32 const shared = fitting(notice.traits);
			if (shared <= noticedShared) { continue; }
			noticed = &notice;
			noticedShared = shared;
		}
	}
	if (noticed) {
		api::Description const said = police_notice_description(*noticed);
		return CharacterSeenLike {
			.looks = said.looks,
			.confidence = said.looksConfidence,
			.name = said.suspected,
			.at = noticed->timestamp,
		};
	}

	// -- or whoever it saw there around then who fits best
	MemoryGlimpse const * best = nullptr;
	u32 bestShared = 0u;
	for (MemoryGlimpse const & glimpse : memory->whereabouts().glimpses()) {
		bool const then = (
			glimpse.site == site && around(glimpse.from, glimpse.to)
		);
		if (!then) { continue; }
		u32 const shared = fitting(glimpse.looks);
		if (shared <= bestShared) { continue; }
		best = &glimpse;
		bestShared = shared;
	}
	if (!best) { return nobody; }

	// -- as they looked, and who they were if it knows
	MemoryPersonaTable const & personas = memory->personas();
	std::optional<CharacterName> name {};
	u32 familiar = 0u;
	if (personas.valid(best->persona)) {
		MemoryPersonaData const & data = personas.data(best->persona);
		name = data.name;
		familiar = memory_persona_familiarity_percent(data.familiarity);
	}
	u64 const minutes = (best->to.tick - best->from.tick)
		/ calendar_minutes(1u).ticks;
	u32 const sure = std::min<u32>(
		skImplQuestionSeenSure
			+ static_cast<u32>(std::min<u64>(minutes, 20u))
			+ familiar / 4u,
		skImplQuestionSeenSureMost
	);
	return CharacterSeenLike {
		.looks = best->looks,
		.confidence = static_cast<u8>(sure),
		.name = name,
		.at = best->from,
	};
}

auto csim::character_question_reply(
	entt::registry const & registry,
	ConversationQuestion const & answer
) -> std::optional<CommunicationContent>
{
	CharacterComponentMemory const * const memory = (
		impl_question_memory(registry, answer.asked)
	);
	MemorySubject const about = answer.content.question.subject;
	if (!memory || about.kind == MemorySubjectKind::Person) {
		return std::nullopt;
	}
	i32 const own = memory->liking(about);
	if (std::abs(own) < skImplQuestionReplyLeast) { return std::nullopt; }
	return CommunicationContent {
		.kind = CommunicationKind::Opinion,
		.plan = {},
		.report = impl_question_report(
			*memory,
			skMemoryPersonaSelf,
			std::nullopt,
			answer.content.report.timestamp
		),
		.opinion = {
			.kind = MemoryTieKind::Liking,
			.strength = static_cast<i8>(own),
			.about = about,
		},
	};
}

// -----------------------------------------------------------------------------
// -- hearing
// -----------------------------------------------------------------------------

// returns how many tiles the site takes up
static
auto impl_question_size(csim::WorldSite const site) -> i32
{
	i32 size = 0;
	for (csim::WorldSiteArea const & area : csim::world_site_areas(site)) {
		i32bbox2 const bounds = csim::zone_region_bounds(area.region);
		i32v2 const dim = bounds.max - bounds.min + i32v2 { 1, 1 };
		size += dim.x * dim.y;
	}
	return size;
}

// lets the listener judge where the person is said to have been
static
auto impl_question_judge(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const who,
	csim::MemoryPersona const teller,
	csim::WorldSite const site,
	csim::CalendarTimestamp const at,
	csim::CalendarTimestamp const now
) -> void
{
	csim::MemoryWhereabouts & whereabouts = memory.whereaboutsMut();
	bool const ownWords = who == teller;
	i32 doubt = 0;
	if (ownWords) {
		// -- seen there, or somewhere else
		std::optional<csim::WorldSite> const seen = (
			whereabouts.spottedAt(who, at)
		);
		if (seen) {
			doubt += (
				*seen == site ? skImplQuestionConfirmed : skImplQuestionSaw
			);
		}

		// -- not there while the listener was
		std::optional<csim::MemoryStay> const own = whereabouts.ownAt(at);
		bool const missed = (
			!seen
			&& own
			&& own->site == site
			&& own->from <= at
			&& at <= own->to
			&& csim::world_site_kind(site) != csim::WorldSiteKind::Vehicle
		);
		if (missed) {
			doubt += (
				impl_question_size(site) <= skImplQuestionLarge
				? skImplQuestionMissed
				: skImplQuestionMissedLarge
			);
		}

		// -- or not where they usually are
		std::optional<csim::WorldSite> const expected = (
			whereabouts.expectedAt(who, at)
		);
		if (!seen && expected && *expected != site) {
			doubt += skImplQuestionUnlikely;
		}
	}

	// -- against what was said before
	for (csim::MemoryAccount const & account : whereabouts.accounts()) {
		bool const same = (
			account.persona == who && impl_question_around(account.at, at)
		);
		if (!same || account.teller == teller) {
			bool const changed = (
				same && ownWords && account.site != site && account.at == at
			);
			if (changed) { doubt += skImplQuestionChanged; }
			continue;
		}

		// only when one of the two is in their own words
		bool const compares = ownWords || account.teller == who;
		if (!compares) { continue; }
		csim::MemoryPersona const witness = ownWords ? account.teller : teller;
		i32 const trust = std::clamp(30 + memory.liking(witness) / 3, 10, 60);
		doubt += account.site == site ? skImplQuestionConfirmed : trust;
	}
	bool const already = std::ranges::any_of(
		whereabouts.accounts(),
		[&](csim::MemoryAccount const & account) {
			return (
				account.persona == who
				&& account.teller == teller
				&& account.site == site
				&& account.at == at
			);
		}
	);
	if (!already) {
		whereabouts.recordAccount(
			csim::MemoryAccount {
				.persona = who,
				.site = site,
				.at = at,
				.teller = teller,
				.heard = now,
			}
		);
	}

	// -- and draw conclusions
	i32 const before = memory.distrust(who);
	memory.distrustChange(who, doubt, now);
	bool const certain = (
		before < skImplQuestionCertain
		&& memory.distrust(who) >= skImplQuestionCertain
	);
	if (certain) { whereabouts.recordCaught(who); }
	if (certain || doubt <= 0) {
		whereabouts.inquiryClose(who, at);
	} else {
		whereabouts.inquire(who, at);
	}
}

// lets the listener react to what someone likes
static
auto impl_question_react(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const speaker,
	csim::MemorySubject const subject,
	csim::CalendarTimestamp const now
) -> void
{
	// -- the same, or something it can't stand
	i32 const own = memory.liking(subject);
	std::optional<csim::MemorySubject> const favorite = (
		memory.favoriteOf(csim::skMemoryPersonaSelf, subject.kind)
	);
	bool const team = subject.kind == csim::MemorySubjectKind::Team;
	bool const shared = favorite == subject;
	bool const rival = team && favorite && *favorite != subject && own <= 5;
	bool const hated = own <= -15;
	if (!shared && !rival && !hated) { return; }
	i32 const strong = (
		subject.kind == csim::MemorySubjectKind::Place ? 1 : 2
	);
	i32 const impression = shared ? strong : -strong;
	memory.impress(speaker, impression, csim::MemoryAction::Impression, now);

	// -- which isn't lost on those well known either
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		speaker,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Taste,
			.change = static_cast<i8>(impression),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

auto csim::character_question_hear(
	CharacterQuestionHearInfo const & hearInfo
) -> void
{
	auto * const memory = (
		hearInfo.registry.try_get<CharacterComponentMemory>(hearInfo.listener)
	);
	if (!memory) { return; }
	SpeechAction const & action = hearInfo.action;
	if (character_crime_topic(action.content.question.topic)) { return; }
	CommunicationQuestion const & question = action.content.question;

	// -- swapping contacts is taken in by the exchange instead
	if (question.topic == MemoryTopic::Contact) { return; }
	bool const asker = action.addressee == hearInfo.listener;

	// -- not being told
	bool const favorite = (
		question.topic == MemoryTopic::FavoritePlace
		|| question.topic == MemoryTopic::FavoriteTeam
	);
	if (question.answer == CommunicationAnswer::Refused) {
		if (!asker) { return; }
		if (favorite) {
			memory->impress(
				hearInfo.speaker,
				-1,
				MemoryAction::Impression,
				action.timestamp
			);
		}
		bool const suspicious = std::ranges::any_of(
			memory->whereabouts().inquiries(),
			[&](MemoryInquiry const & inquiry) {
				return (
					inquiry.persona == hearInfo.speaker
					&& inquiry.at == action.content.report.timestamp
				);
			}
		);
		if (question.topic == MemoryTopic::Whereabouts && suspicious) {
			memory->distrustChange(
				hearInfo.speaker,
				skImplQuestionRefused,
				action.timestamp
			);
		}
		return;
	}
	if (question.answer != CommunicationAnswer::Told) { return; }

	// -- what they like or believe in
	if (question.topic != MemoryTopic::Whereabouts) {
		bool const nothing = (
			question.subject == MemorySubject { Faith::None }
		);
		if (nothing) { return; }
		memory->believe(
			hearInfo.speaker,
			question.subject,
			skImplQuestionFavorite,
			MemoryTieReason {
				.action = MemoryAction::Opinion,
				.change = 0,
				.source = hearInfo.speaker,
				.timestamp = action.timestamp,
			}
		);
		impl_question_react(
			*memory,
			hearInfo.speaker,
			question.subject,
			action.timestamp
		);
		return;
	}

	// -- where someone was, if it is clear who and when
	MemoryReport const & report = action.content.report;
	if (!report.site || !world_site_valid(*report.site)) { return; }
	if (!hearInfo.heardQuestion) { return; }
	MemoryReportActor const & actor = report.actors[0];
	std::optional<MemoryPersona> who {};
	if (actor.kind == MemoryReportActorKind::Teller) { who = hearInfo.speaker; }
	if (actor.kind == MemoryReportActorKind::Named) {
		who = memory->personas().named(actor.name);
	}
	if (!who) { return; }
	impl_question_judge(
		*memory,
		*who,
		hearInfo.speaker,
		*report.site,
		report.timestamp,
		action.timestamp
	);
}

auto csim::character_question_said(
	entt::registry & registry,
	entt::entity const speaker,
	SpeechAction const & action
) -> void
{
	auto * const memory = (
		registry.try_get<CharacterComponentMemory>(speaker)
	);
	if (!memory) { return; }
	MemoryWhereabouts & whereabouts = memory->whereaboutsMut();
	CommunicationContent const & content = action.content;

	// -- made something up
	if (content.kind == CommunicationKind::Answer && content.question.lie) {
		whereabouts.recordLie(
			MemoryLie {
				.site = content.report.site,
				.at = content.report.timestamp,
			}
		);
	}

	// -- or passed something on
	if (content.kind == CommunicationKind::Gossip) {
		memory->recordTold(content.report, action.timestamp);
	}

	// -- or asked something
	character_crime_said(registry, speaker, action);
	bool const passing = (
		content.question.topic == MemoryTopic::Rumor
		|| character_crime_topic(content.question.topic)
	);
	if (passing) { return; }
	if (content.kind != CommunicationKind::Question) { return; }
	MemoryReportActor const & about = content.report.actors[0];
	if (about.kind == MemoryReportActorKind::Named) {
		std::optional<MemoryPersona> const who = (
			memory->personas().named(about.name)
		);
		if (who) { whereabouts.recordAskedAbout(*who, content.report.timestamp); }
		return;
	}
	std::optional<MemoryPersona> const asked = (
		memory->personas().believedPersona(action.addressee)
	);
	if (!asked) { return; }
	whereabouts.recordAsked(
		MemoryAsked {
			.persona = *asked,
			.topic = content.question.topic,
			.timestamp = action.timestamp,
		}
	);
}

// -----------------------------------------------------------------------------
// -- lies seen through
// -----------------------------------------------------------------------------

// remembers being lied to
static
auto impl_question_caught(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryPersona const liar,
	csim::CalendarTimestamp const now
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	if (!memory.personas().valid(liar)) { return; }
	memory.irritate(
		liar,
		skImplQuestionLieIrritation,
		csim::MemoryAction::Lie,
		now
	);
	csim::character_mood_shift(registry, character, -8);
	entt::entity const believed = memory.personas().data(liar).believed;
	if (!registry.valid(believed)) { return; }
	csim::ZonePosition const place = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::MemoryEvent const event = csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = csim::MemoryAction::Lie,
			.actorCount = 2u,
			.actors = { believed, character, entt::null },
			.place = place,
			.timestamp = now,
		}
	);
	memory.witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = csim::MemoryAction::Lie,
				.actorCount = 2u,
				.actors = {
					liar,
					csim::skMemoryPersonaSelf,
					csim::skMemoryPersonaSentinel,
				},
				.site = csim::world_site_at(place),
				.timestamp = now,
			},
			.perceived = UINT8_MAX,
			.salience = csim::memory_action_notability(csim::MemoryAction::Lie),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

auto csim::characters_question_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 4> const sections {{
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<MemoryEvent>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-lies-noticed",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				entt::registry & registry = context.registry;
				auto const view = registry.view<CharacterComponentMemory>();
				for (entt::entity const character : view) {
					std::vector<MemoryPersona> const caught = (
						view.get<CharacterComponentMemory>(character)
						.whereaboutsMut().caughtTake()
					);
					for (MemoryPersona const liar : caught) {
						impl_question_caught(
							registry,
							character,
							liar,
							context.timestamp
						);
					}
				}
			},
		}
	);
}
