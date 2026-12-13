#include <sim/character-memory.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-facing.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/faith.hpp>

#include <algorithm>
#include <bit>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// familiarity gained from one exchange in conversation
static constexpr u16 skImplMemoryExchangeFamiliarity = 30u;

// time without a word after which talking again is another conversation
static constexpr csim::CalendarDuration skImplMemoryTalkApart { 80u };

// familiarity gained from overhearing someone
static constexpr u16 skImplMemoryOverheardFamiliarity = 9u;

// familiarity from which first impressions are over, and how much larger the
//   very first one is
static constexpr i32 skImplMemoryImpressionOver = 300;
static constexpr i32 skImplMemoryImpressionScale = 10;

static
auto impl_memory_familiarize(
	csim::MemoryPersonaData & persona,
	u16 const amount
) -> void
{
	u32 const raised = static_cast<u32>(persona.familiarity) + amount;
	persona.familiarity = static_cast<u16>(std::min(raised, 0xFFFFu));
}

// -----------------------------------------------------------------------------
// -- character memory, people
// -----------------------------------------------------------------------------

auto csim::CharacterComponentMemory::personas(
) const -> MemoryPersonaTable const &
{
	return implPersonas;
}

auto csim::CharacterComponentMemory::observe(
	MemoryPersonaObservation const & observation,
	CalendarTimestamp const now
) -> MemoryPersona
{
	// -- a guess, which changes nothing about who it might be
	u8 const sure = (
		static_cast<u8>(MemoryPersonaCue::Face)
		| static_cast<u8>(MemoryPersonaCue::Voice)
	);
	if ((observation.cues & sure) == 0u && !observation.name) {
		std::optional<MemoryPersona> const guess = (
			implPersonas.guess(observation)
		);

		// unless it is a stranger who never left its sight, or might as well
		bool const stranger = (
			guess
			&& implPersonas.data(*guess).anonymous()
			&& implPersonas.data(*guess).believed == observation.entity
		);
		if (guess && !stranger) { return *guess; }
	}

	// -- or for certain
	MemoryPersona const persona = implPersonas.recognise(observation, now);
	for (MemoryPersonaMerge const & merge : implPersonas.mergesTake()) {
		implReplace(merge);
	}
	return persona;
}

auto csim::CharacterComponentMemory::identify(
	MemoryPersona const into,
	MemoryPersona const from
) -> void
{
	implPersonas.merge(into, from);
	for (MemoryPersonaMerge const & merge : implPersonas.mergesTake()) {
		implReplace(merge);
	}
}

auto csim::CharacterComponentMemory::implReplace(
	MemoryPersonaMerge const & merge
) -> void
{
	auto const rename = [&](MemoryPersona & persona) {
		if (persona == merge.from) { persona = merge.into; }
	};
	implTies.replace(merge.from, merge.into);
	implBonds.replace(merge.from, merge.into);
	implWhereabouts.replace(merge.from, merge.into);
	for (MemoryInView & seen : implInView) { rename(seen.persona); }
	for (MemorySighting & sighting : implSightings) {
		rename(sighting.persona);
	}
	for (MemoryExchange & exchange : implExchanges) {
		rename(exchange.persona);
	}
	for (MemoryFact & fact : implFacts) { rename(fact.subject); }
	for (MemoryEpisode & episode : implEpisodes) {
		for (MemoryPersona & actor : episode.claim.actors) { rename(actor); }
	}
	for (MemoryHearsay & hearsay : implHearsay) {
		for (MemoryPersona & actor : hearsay.claim.actors) { rename(actor); }
		for (MemoryHearsaySource & source : hearsay.sources) {
			rename(source.persona);
		}
	}
	if (implTopic) { rename(implTopic->about); }
	if (implDisagreement) {
		rename(implDisagreement->with);
		rename(implDisagreement->about.persona);
	}
}

auto csim::CharacterComponentMemory::inViewAssign(
	srat::slice<MemoryInView const> const inView
) -> void
{
	implInView.assign(inView.begin(), inView.end());
}

auto csim::CharacterComponentMemory::inView(
) const -> srat::slice<MemoryInView const>
{
	if (implInView.empty()) { return {}; }
	return { implInView.data(), implInView.size() };
}

auto csim::CharacterComponentMemory::inViewFamiliarize(
	u16 const amount
) -> void
{
	for (MemoryInView const & seen : implInView) {
		// nobody grows more familiar by being mistaken for someone
		if (seen.guess || !implPersonas.valid(seen.persona)) { continue; }
		impl_memory_familiarize(implPersonas.dataMut(seen.persona), amount);
	}
}

auto csim::CharacterComponentMemory::introduce(
	CharacterName const name,
	CalendarTimestamp const now
) -> MemoryPersona
{
	return implPersonas.introduce(name, now);
}

auto csim::CharacterComponentMemory::timestampsCap(
	CalendarTimestamp const cap
) -> void
{
	for (MemoryPersona const persona : implPersonas.personas()) {
		MemoryPersonaData & data = implPersonas.dataMut(persona);
		data.lastSeen = std::min(data.lastSeen, cap);
	}
	implTies.timestampsCap(cap);
	implBonds.timestampsCap(cap);
	for (MemoryExchange & exchange : implExchanges) {
		exchange.last = std::min(exchange.last, cap);
	}
	for (MemoryRebuff & rebuff : implRebuffs) {
		rebuff.timestamp = std::min(rebuff.timestamp, cap);
	}
	for (MemoryTold & told : implTold) {
		told.timestamp = std::min(told.timestamp, cap);
	}
}

auto csim::CharacterComponentMemory::understand(
	MemoryReport const & report,
	MemoryPersona const teller,
	std::optional<CharacterName> const name,
	CalendarTimestamp const now
) -> MemoryClaim
{
	return memory_report_understand(
		MemoryReportUnderstandInfo {
			.report = report,
			.personas = implPersonas,
			.teller = teller,
			.name = name,
			.timestamp = now,
		}
	);
}

auto csim::CharacterComponentMemory::personaFamiliarize(
	MemoryPersona const persona,
	u16 const amount
) -> void
{
	if (!implPersonas.valid(persona)) { return; }
	impl_memory_familiarize(implPersonas.dataMut(persona), amount);
}

auto csim::CharacterComponentMemory::recordOverheard(
	MemoryPersona const persona,
	bool const watched
) -> void
{
	SRAT_ASSERT(implPersonas.valid(persona));
	u16 const amount = skImplMemoryOverheardFamiliarity;
	impl_memory_familiarize(
		implPersonas.dataMut(persona),
		watched ? static_cast<u16>(amount * 2u) : amount
	);
}

auto csim::CharacterComponentMemory::impress(
	MemoryPersona const persona,
	i32 const impression,
	MemoryAction const why,
	CalendarTimestamp const now,
	bool const lasting
) -> void
{
	// -- much larger for those hardly known
	if (impression == 0 || !implPersonas.valid(persona)) { return; }
	i32 const over = skImplMemoryImpressionOver;
	i32 const unknown = std::max(
		over - static_cast<i32>(implPersonas.data(persona).familiarity),
		0
	);
	if (unknown == 0) { return; }
	i32 const more = skImplMemoryImpressionScale - 1;
	i32 const change = impression * (
		over * over + more * unknown * unknown
	) / (over * over);
	MemoryTieReason const reason {
		.action = why,
		.change = static_cast<i8>(std::clamp(change, -100, 100)),
		.source = skMemoryPersonaSelf,
		.timestamp = now,
	};
	if (lasting) {
		implTies.impress(persona, reason);
		return;
	}

	// -- or in passing
	i32 const limited = memory_tie_change_limit(
		liking(persona),
		reason.change,
		skMemoryTieRestMax
	);
	if (limited == 0) { return; }
	MemoryTieReason passing = reason;
	passing.change = static_cast<i8>(limited);
	implTies.change(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Liking,
		passing
	);
}

auto csim::CharacterComponentMemory::sizesUp(
	MemoryPersona const persona
) const -> bool
{
	// those living together have long made up their mind
	return (
		!implPersonas.data(persona).sizedUp
		&& implTies.strength(
			skMemoryPersonaSelf,
			persona,
			MemoryTieKind::Household
		) == 0
	);
}

auto csim::CharacterComponentMemory::sizeUp(
	MemoryPersona const persona,
	i32 const impression,
	CalendarTimestamp const now,
	i32 const disposition
) -> void
{
	if (!sizesUp(persona)) { return; }
	implPersonas.dataMut(persona).sizedUp = true;
	if (disposition != 0) {
		implTies.impress(
			persona,
			MemoryTieReason {
				.action = MemoryAction::Impression,
				.change = static_cast<i8>(disposition),
				.source = skMemoryPersonaSelf,
				.timestamp = now,
			}
		);
	}
	impress(persona, impression, MemoryAction::Impression, now);
}

auto csim::CharacterComponentMemory::banter(
	MemoryPersona const persona,
	i32 const change,
	CalendarTimestamp const now
) -> void
{
	// -- a first impression, or nothing much
	bool const fresh = (
		implPersonas.data(persona).familiarity
		< static_cast<u16>(skImplMemoryImpressionOver)
	);
	if (fresh) {
		i32 const sign = change > 0 ? 1 : -1;
		impress(persona, sign, MemoryAction::Banter, now);
		return;
	}
	implTies.change(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Liking,
		MemoryTieReason {
			.action = MemoryAction::Banter,
			.change = static_cast<i8>(change),
			.source = skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

// -----------------------------------------------------------------------------
// -- character memory, talking
// -----------------------------------------------------------------------------

auto csim::CharacterComponentMemory::recordExchange(
	MemoryPersona const persona,
	CalendarTimestamp const now,
	i32 const scale
) -> void
{
	// -- getting along
	recordCompany(skMemoryPersonaSelf, persona, now, scale);

	// -- familiarity
	SRAT_ASSERT(implPersonas.valid(persona));
	impl_memory_familiarize(
		implPersonas.dataMut(persona),
		skImplMemoryExchangeFamiliarity
	);

	// -- count, adding the first exchange with them
	auto const it = (
		std::ranges::find(
			implExchanges,
			persona,
			&MemoryExchange::persona
		)
	);
	if (it != implExchanges.end()) {
		bool const newDay = (
			calendar_day_index(it->last) != calendar_day_index(now)
		);
		bool const newTalk = now > it->last + skImplMemoryTalkApart;
		if (newDay) { it->talks = 0u; }
		if (newDay || newTalk) { it->talks += 1u; }
		it->count += 1u;
		it->last = now;
		return;
	}
	implExchanges.emplace_back(
		MemoryExchange { .persona = persona, .count = 1u, .last = now }
	);
}

auto csim::CharacterComponentMemory::exchangeWith(
	MemoryPersona const persona
) const -> std::optional<MemoryExchange>
{
	auto const it = (
		std::ranges::find(
			implExchanges,
			persona,
			&MemoryExchange::persona
		)
	);
	if (it == implExchanges.end()) { return std::nullopt; }
	return *it;
}

// time before bothering someone again
static constexpr csim::CalendarDuration skImplMemoryRebuffTime = (
	csim::calendar_hours(2u)
);

// how much being brushed off by someone it lives with hurts
static constexpr i8 skImplMemoryRebuffHurt = -2;

auto csim::CharacterComponentMemory::recordRebuff(
	entt::entity const other,
	CalendarTimestamp const now
) -> void
{
	std::erase_if(
		implRebuffs,
		[&](MemoryRebuff const & rebuff) {
			return (
				rebuff.by == other
				|| now > rebuff.timestamp + skImplMemoryRebuffTime
			);
		}
	);
	implRebuffs.emplace_back(MemoryRebuff { .by = other, .timestamp = now });

	// -- and minds, if they are family
	std::optional<MemoryPersona> const persona = (
		implPersonas.believedPersona(other)
	);
	bool const household = (
		persona
		&& implTies.strength(
			skMemoryPersonaSelf,
			*persona,
			MemoryTieKind::Household
		) > 0
	);
	if (!household) { return; }
	implTies.change(
		skMemoryPersonaSelf,
		*persona,
		MemoryTieKind::Liking,
		MemoryTieReason {
			.action = MemoryAction::Rebuff,
			.change = skImplMemoryRebuffHurt,
			.source = skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

auto csim::CharacterComponentMemory::rebuffedBy(
	entt::entity const other,
	CalendarTimestamp const now
) const -> bool
{
	return std::ranges::any_of(
		implRebuffs,
		[&](MemoryRebuff const & rebuff) {
			return (
				rebuff.by == other
				&& now <= rebuff.timestamp + skImplMemoryRebuffTime
			);
		}
	);
}

// -----------------------------------------------------------------------------
// -- character memory, ties
// -----------------------------------------------------------------------------

// liking at or below which someone is always kept away from
static constexpr i32 skImplMemoryLikingAvoided = -40;

// time between getting along with someone counts, and the most it counts for
static constexpr csim::CalendarDuration skImplMemoryCompanyTime = (
	csim::calendar_hours(1u)
);
static constexpr i32 skImplMemoryCompanyMax = 60;

auto csim::CharacterComponentMemory::bonds() const -> MemoryBondTable const &
{
	return implBonds;
}

auto csim::CharacterComponentMemory::bondsMut() -> MemoryBondTable &
{
	return implBonds;
}

auto csim::CharacterComponentMemory::ties() const -> MemoryTieTable const &
{
	return implTies;
}

auto csim::CharacterComponentMemory::tiesMut() -> MemoryTieTable &
{
	return implTies;
}

auto csim::CharacterComponentMemory::liking(
	MemorySubject const subject
) const -> i32
{
	return implTies.strength(
		skMemoryPersonaSelf,
		subject,
		MemoryTieKind::Liking
	);
}

auto csim::CharacterComponentMemory::irritation(
	MemoryPersona const persona
) const -> i32
{
	return implTies.strength(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Irritation
	);
}

auto csim::CharacterComponentMemory::irritate(
	MemoryPersona const persona,
	i32 const amount,
	MemoryAction const why,
	CalendarTimestamp const now
) -> void
{
	// -- never less than calm
	i32 const change = std::max(amount, -irritation(persona));
	if (change == 0) { return; }
	implTies.change(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Irritation,
		MemoryTieReason {
			.action = why,
			.change = static_cast<i8>(std::clamp(change, -100, 100)),
			.source = skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

auto csim::CharacterComponentMemory::unresolved(
	MemoryPersona const persona,
	CalendarTimestamp const now
) const -> bool
{
	// -- argued on an earlier day, and not made up since
	std::optional<MemoryTie> const tie = (
		implTies.find(skMemoryPersonaSelf, persona, MemoryTieKind::Liking)
	);
	bool argued = false;
	for (u32 index = 0u; tie && index < tie->reasonCount; ++index) {
		MemoryTieReason const & reason = tie->reasons[index];
		if (reason.source != skMemoryPersonaSelf) { continue; }
		if (reason.action == MemoryAction::Reconciliation) { argued = false; }
		if (reason.action != MemoryAction::Argument) { continue; }
		argued = (
			calendar_day_index(reason.timestamp) < calendar_day_index(now)
		);
	}
	return argued;
}

auto csim::CharacterComponentMemory::disagreement(
) const -> std::optional<MemoryDisagreement> const &
{
	return implDisagreement;
}

auto csim::CharacterComponentMemory::avoiding(
	MemoryPersona const persona,
	CalendarTimestamp const now
) const -> bool
{
	std::optional<MemoryTie> const tie = (
		implTies.find(skMemoryPersonaSelf, persona, MemoryTieKind::Liking)
	);
	if (!tie) { return false; }
	bool const household = (
		implTies.strength(
			skMemoryPersonaSelf,
			persona,
			MemoryTieKind::Household
		) > 0
	);
	bool const despised = tie->strength <= skImplMemoryLikingAvoided;

	// those living together can't keep away for long
	if (despised && !household) { return true; }

	// -- for the rest of the day after arguing
	u64 const today = calendar_day_index(now);
	for (u32 index = 0u; index < tie->reasonCount; ++index) {
		MemoryTieReason const & reason = tie->reasons[index];
		bool const argued = (
			reason.action == MemoryAction::Argument
			&& reason.source == skMemoryPersonaSelf
			&& calendar_day_index(reason.timestamp) == today
		);
		if (argued) { return true; }
	}
	return false;
}

auto csim::CharacterComponentMemory::recordCompany(
	MemoryPersona const from,
	MemorySubject const to,
	CalendarTimestamp const now,
	i32 const scale
) -> void
{
	// -- worth keeping, every so often
	std::optional<MemoryTie> const tie = (
		implTies.find(from, to, MemoryTieKind::Liking)
	);
	if (!tie && from != skMemoryPersonaSelf) { return; }
	for (u32 index = 0u; tie && index < tie->reasonCount; ++index) {
		MemoryTieReason const & reason = tie->reasons[index];
		bool const recent = (
			reason.action == MemoryAction::Conversation
			&& now < reason.timestamp + skImplMemoryCompanyTime
		);
		if (recent) { return; }
	}

	// -- up to a point
	MemoryActionEffect const & effect = (
		memory_action_effects(MemoryAction::Conversation)[0]
	);
	i32 const change = memory_tie_change_limit(
		tie ? tie->strength : 0,
		effect.change * scale,
		skImplMemoryCompanyMax
	);
	if (change == 0) { return; }
	implTies.change(
		from,
		to,
		MemoryTieKind::Liking,
		MemoryTieReason {
			.action = MemoryAction::Conversation,
			.change = static_cast<i8>(change),
			.source = skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

// share of what is said about others that is believed, out of 100
static constexpr i32 skImplMemoryOpinionBelief = 80;

// parts of a teller's opinion taken on, and of being liked back
static constexpr i32 skImplMemoryOpinionSway = 5;
static constexpr i32 skImplMemoryOpinionSwayThing = 2;
static constexpr i32 skImplMemoryOpinionReturn = 8;

// time before the same person's opinion sways again
static constexpr csim::CalendarDuration skImplMemoryOpinionTime = (
	csim::calendar_days(2u)
);

// changes of belief smaller than this don't matter
static constexpr i32 skImplMemoryOpinionLeast = 3;

// feelings weaker than this aren't worth disagreeing over
static constexpr i32 skImplMemoryClashLeast = 12;

// part of a disagreement that turns into irritation
static constexpr i32 skImplMemoryClashIrritation = 2;

// how much hearing a favorite's rival praised irritates, and costs the rival
static constexpr i32 skImplMemoryRivalLeast = 25;
static constexpr i32 skImplMemoryRivalIrritation = 4;
static constexpr i32 skImplMemoryRivalCost = -2;

// returns how the listener's own feelings about the subject shift, given what
//   the teller thinks of it and how the teller is liked
static
auto impl_memory_opinion_sway(
	i32 const strength,
	i32 const tellerLiking,
	u8 const allegiance,
	i32 const part
) -> i32
{
	// -- towards those liked, and away from those disliked
	i32 const swayed = strength * tellerLiking / csim::skMemoryTieStrengthMax;
	return swayed * (50 + allegiance) / 100 / part;
}

auto csim::CharacterComponentMemory::hearOpinion(
	MemoryHearInfo const & hearInfo,
	MemoryOpinionInfo const & opinionInfo
) -> void
{
	// -- who feels what, other than the listener itself
	MemoryClaim const claim = memory_report_understand(
		MemoryReportUnderstandInfo {
			.report = hearInfo.report,
			.personas = implPersonas,
			.teller = hearInfo.teller,
			.name = hearInfo.name,
			.timestamp = hearInfo.timestamp,
		}
	);
	bool const aboutPerson = (
		opinionInfo.about.kind == MemorySubjectKind::Person
	);
	MemoryPersona const from = claim.actors[0];
	MemorySubject const to = (
		aboutPerson ? MemorySubject { claim.actors[1] } : opinionInfo.about
	);
	bool const known = (
		from != skMemoryPersonaSentinel
		&& to != MemorySubject { skMemoryPersonaSentinel }
	);
	if (!known || from == skMemoryPersonaSelf) { return; }
	MemoryTieKind const kind = opinionInfo.kind;
	i32 const strength = opinionInfo.strength;
	auto const change = [&](
		MemoryPersona const feels,
		MemorySubject const about,
		i32 const amount
	) {
		i32 const max = skMemoryTieStrengthMax;
		implTies.change(
			feels,
			about,
			kind,
			MemoryTieReason {
				.action = MemoryAction::Opinion,
				.change = static_cast<i8>(std::clamp(amount, -max, max)),
				.source = hearInfo.teller,
				.timestamp = hearInfo.timestamp,
			}
		);
	};

	// -- halfway to believing it
	i32 const believed = implTies.strength(from, to, kind);
	if (kind == MemoryTieKind::Household) {
		if (believed < strength) { change(from, to, strength - believed); }
		return;
	}
	i32 const said = strength * skImplMemoryOpinionBelief / 100;
	i32 const shift = (said - believed) / 2;
	if (std::abs(shift) >= skImplMemoryOpinionLeast) {
		change(from, to, shift);
	}

	// -- irritated by the opposite of what it thinks itself
	bool const aboutSelf = to == MemorySubject { skMemoryPersonaSelf };
	i32 const own = liking(to);
	bool const tellersOwn = from == hearInfo.teller;
	i32 const weaker = std::min(std::abs(strength), std::abs(own));
	bool const clashes = (
		tellersOwn
		&& !aboutSelf
		&& (strength > 0) != (own > 0)
		&& weaker >= skImplMemoryClashLeast
	);
	if (clashes) {
		irritate(
			hearInfo.teller,
			weaker / skImplMemoryClashIrritation,
			MemoryAction::Opinion,
			hearInfo.timestamp
		);
		impress(
			hearInfo.teller,
			-2,
			MemoryAction::Impression,
			hearInfo.timestamp
		);
		implDisagreement = MemoryDisagreement {
			.with = hearInfo.teller,
			.about = to,
			.timestamp = hearInfo.timestamp,
		};
	}

	bool const agrees = (
		tellersOwn
		&& !aboutSelf
		&& (strength > 0) == (own > 0)
		&& weaker >= skImplMemoryClashLeast
	);
	if (agrees) {
		impress(
			hearInfo.teller,
			1,
			MemoryAction::Impression,
			hearInfo.timestamp
		);
	}

	// -- or by the rival of a favorite being praised
	bool rival = false;
	if (tellersOwn && !aboutPerson && strength >= skImplMemoryRivalLeast) {
		for (MemoryTie const & tie : implTies.ties()) {
			bool const favorite = (
				tie.from == skMemoryPersonaSelf
				&& tie.to.kind == to.kind
				&& tie.strength >= skImplMemoryRivalLeast
				&& tie.strength > own
			);
			rival = rival || favorite;
		}
	}
	if (rival) {
		impress(
			hearInfo.teller,
			-2,
			MemoryAction::Impression,
			hearInfo.timestamp
		);
		irritate(
			hearInfo.teller,
			skImplMemoryRivalIrritation,
			MemoryAction::Opinion,
			hearInfo.timestamp
		);
	}

	// -- nobody is talked out of what they believe in
	if (to.kind == MemorySubjectKind::Faith) { return; }

	// -- swayed by it, unless it is the same person again
	MemorySubject const about = aboutSelf ? MemorySubject { from } : to;
	std::optional<MemoryTie> const before = (
		implTies.find(skMemoryPersonaSelf, about, kind)
	);
	for (u32 index = 0u; before && index < before->reasonCount; ++index) {
		MemoryTieReason const & reason = before->reasons[index];
		bool const again = (
			reason.action == MemoryAction::Opinion
			&& reason.source == hearInfo.teller
			&& hearInfo.timestamp < reason.timestamp + skImplMemoryOpinionTime
		);
		if (again) { return; }
	}
	i32 sway = rival ? skImplMemoryRivalCost : 0;
	if (aboutSelf) {
		sway += strength / skImplMemoryOpinionReturn;
	} else if (tellersOwn) {
		// people come to like and hate things by who does, more so than people
		i32 const teller = liking(hearInfo.teller) - irritation(hearInfo.teller);
		sway += impl_memory_opinion_sway(
			strength,
			teller,
			opinionInfo.personality.allegiance,
			aboutPerson ? skImplMemoryOpinionSway : skImplMemoryOpinionSwayThing
		);
	}
	i32 const limited = memory_tie_change_limit(
		before ? before->strength : 0,
		sway,
		skMemoryTieHearsayMax
	);
	if (limited != 0) { change(skMemoryPersonaSelf, about, limited); }
}

// -----------------------------------------------------------------------------
// -- character memory, events
// -----------------------------------------------------------------------------

// how much arguing somewhere makes someone like the place less
static constexpr i8 skImplMemoryPlaceSpoiled = -10;

// returns true if people have feelings about the place
static
auto impl_memory_place_matters(csim::WorldSite const site) -> bool
{
	switch (csim::world_site_kind(site)) {
		case csim::WorldSiteKind::Meeting:
		case csim::WorldSiteKind::Store:
		case csim::WorldSiteKind::Workplace:
			return true;
		case csim::WorldSiteKind::Home:
		case csim::WorldSiteKind::Vehicle:
			return false;
	}
	return false;
}

auto csim::CharacterComponentMemory::witness(
	MemoryEpisode const & episode
) -> void
{
	// -- something new
	auto const it = (
		std::ranges::find(
			implEpisodes,
			episode.event,
			&MemoryEpisode::event
		)
	);
	auto const apply = [&](MemoryClaim const & claim, u8 const news) {
		memory_claim_apply(
			MemoryClaimApplyInfo {
				.ties = implTies,
				.claim = claim,
				.news = news,
				.source = skMemoryPersonaSelf,
				.confidence = 100u,
				.timestamp = episode.createdAt,
			}
		);
	};
	if (it == implEpisodes.end()) {
		implEpisodes.emplace_back(episode);
		apply(episode.claim, episode.perceived);

		// -- which leaves an impression of whoever did it
		bool const part = (
			std::ranges::contains(episode.claim.actors, skMemoryPersonaSelf)
		);
		bool const bad = (
			memory_action_valence(episode.claim.action)
			== MemoryActionValence::Bad
		);
		bool const both = episode.claim.action == MemoryAction::Argument;
		for (u32 actor = 0u; bad && actor < (both ? 2u : 1u); ++actor) {
			impress(
				episode.claim.actors[actor],
				part ? -3 : -1,
				MemoryAction::Impression,
				episode.createdAt,
				part
			);
		}

		// -- which spoils the place for those in it
		bool const own = (
			std::ranges::contains(episode.claim.actors, skMemoryPersonaSelf)
		);
		bool const spoils = (
			own
			&& episode.claim.action == MemoryAction::Argument
			&& episode.claim.site
			&& impl_memory_place_matters(*episode.claim.site)
		);
		if (!spoils) { return; }
		implTies.change(
			skMemoryPersonaSelf,
			*episode.claim.site,
			MemoryTieKind::Liking,
			MemoryTieReason {
				.action = MemoryAction::Argument,
				.change = skImplMemoryPlaceSpoiled,
				.source = skMemoryPersonaSelf,
				.timestamp = episode.createdAt,
			}
		);
		return;
	}

	// -- or someone not noticed in it before
	u8 const news = static_cast<u8>(episode.perceived & ~it->perceived);
	if (news == 0u) { return; }
	it->perceived |= episode.perceived;
	for (u32 actor = 0u; actor < episode.claim.actorCount; ++actor) {
		if (it->claim.actors[actor] != skMemoryPersonaSentinel) { continue; }
		it->claim.actors[actor] = episode.claim.actors[actor];
	}
	apply(it->claim, news);
}

auto csim::CharacterComponentMemory::episodes(
) const -> srat::slice<MemoryEpisode const>
{
	if (implEpisodes.empty()) { return {}; }
	return { implEpisodes.data(), implEpisodes.size() };
}

// share of the teller's confidence a listener has, out of 100
static constexpr u32 skImplMemoryHearsayBelief = 80u;

// hearsay is never more certain than this
static constexpr u32 skImplMemoryHearsayConfidenceMax = 95u;

auto csim::CharacterComponentMemory::hear(
	MemoryHearInfo const & hearInfo
) -> void
{
	MemoryClaim const claim = memory_report_understand(
		MemoryReportUnderstandInfo {
			.report = hearInfo.report,
			.personas = implPersonas,
			.teller = hearInfo.teller,
			.name = hearInfo.name,
			.timestamp = hearInfo.timestamp,
		}
	);
	u32 const belief = (
		hearInfo.report.confidence * skImplMemoryHearsayBelief / 100u
	);
	MemoryHearsaySource const source {
		.persona = hearInfo.teller,
		.timestamp = hearInfo.timestamp,
		.entity = hearInfo.tellerEntity,
	};

	// -- nothing new to someone who was there
	bool const there = (
		std::ranges::any_of(
			implEpisodes,
			[&](MemoryEpisode const & episode) {
				return memory_claim_fits(episode.claim, claim);
			}
		)
	);
	if (there) { return; }

	// -- something new
	auto const it = (
		std::ranges::find_if(
			implHearsay,
			[&](MemoryHearsay const & hearsay) {
				return memory_claim_fits(hearsay.claim, claim);
			}
		)
	);
	if (it == implHearsay.end()) {
		implHearsay.emplace_back(
			MemoryHearsay {
				.claim = claim,
				.sources = { source },
				.confidence = static_cast<u8>(belief),
				.event = hearInfo.report.event,
			}
		);
		memory_claim_apply(
			MemoryClaimApplyInfo {
				.ties = implTies,
				.claim = claim,
				.news = 0xFFu,
				.source = hearInfo.teller,
				.confidence = belief,
				.timestamp = hearInfo.timestamp,
			}
		);
		return;
	}

	// -- or another account of something already heard
	// the same person saying it again adds nothing
	bool const toldBefore = (
		std::ranges::contains(
			it->sources,
			source.persona,
			&MemoryHearsaySource::persona
		)
	);
	if (toldBefore) { return; }
	memory_claim_complete(it->claim, claim);
	it->sources.emplace_back(source);
	u32 const doubt = 100u - it->confidence;
	it->confidence = (
		static_cast<u8>(
			std::min(
				it->confidence + doubt * belief / 200u,
				skImplMemoryHearsayConfidenceMax
			)
		)
	);
}

// returns true if both say the same, however sure they are
static
auto impl_memory_report_same(
	csim::MemoryReport const & a,
	csim::MemoryReport const & b
) -> bool
{
	return (
		a.action == b.action
		&& a.actors == b.actors
		&& a.timestamp == b.timestamp
	);
}

// how long it remembers what it told others
static constexpr csim::CalendarDuration skImplMemoryToldTime = (
	csim::calendar_hours(4u)
);

auto csim::CharacterComponentMemory::recordTold(
	MemoryReport const & report,
	CalendarTimestamp const now
) -> void
{
	std::erase_if(
		implTold,
		[&](MemoryTold const & told) {
			return (
				now > told.timestamp + skImplMemoryToldTime
				|| impl_memory_report_same(told.report, report)
			);
		}
	);
	implTold.emplace_back(MemoryTold { .report = report, .timestamp = now });
}

auto csim::CharacterComponentMemory::toldWithin(
	MemoryReport const & report,
	CalendarDuration const time,
	CalendarTimestamp const now
) const -> bool
{
	return std::ranges::any_of(
		implTold,
		[&](MemoryTold const & told) {
			return (
				now <= told.timestamp + time
				&& impl_memory_report_same(told.report, report)
			);
		}
	);
}

auto csim::CharacterComponentMemory::topic(
) const -> std::optional<MemoryTopicHeard> const &
{
	return implTopic;
}

auto csim::CharacterComponentMemory::topicAssign(
	MemoryTopicHeard const & topic
) -> void
{
	implTopic = topic;
}

auto csim::CharacterComponentMemory::hearsay(
) const -> srat::slice<MemoryHearsay const>
{
	if (implHearsay.empty()) { return {}; }
	return { implHearsay.data(), implHearsay.size() };
}

// -----------------------------------------------------------------------------
// -- character memory, places and facts
// -----------------------------------------------------------------------------

auto csim::CharacterComponentMemory::recordSighting(
	MemoryPersona const persona,
	WorldSite const site,
	CalendarTimestamp const now
) -> void
{
	// -- once per day per place
	u64 const day = calendar_day_index(now);
	auto const it = (
		std::ranges::find_if(
			implSightings,
			[&](MemorySighting const & sighting) {
				return sighting.persona == persona && sighting.site.id == site.id;
			}
		)
	);
	if (it != implSightings.end()) {
		if (it->lastDay == day) { return; }
		it->days += 1u;
		it->lastDay = day;
		return;
	}
	implSightings.emplace_back(
		MemorySighting {
			.persona = persona,
			.site = site,
			.days = 1u,
			.lastDay = day,
		}
	);
}

auto csim::CharacterComponentMemory::sightingsOf(
	MemoryPersona const persona
) const -> std::vector<MemorySighting>
{
	std::vector<MemorySighting> of {};
	for (MemorySighting const & sighting : implSightings) {
		if (sighting.persona == persona) { of.emplace_back(sighting); }
	}
	return of;
}

auto csim::CharacterComponentMemory::factsAbout(
	MemoryPersona const persona
) const -> std::vector<MemoryFact>
{
	std::vector<MemoryFact> about {};
	for (MemoryFact const & fact : implFacts) {
		if (fact.subject == persona) { about.emplace_back(fact); }
	}
	return about;
}

auto csim::CharacterComponentMemory::facts(
) const -> srat::slice<MemoryFact const>
{
	if (implFacts.empty()) { return {}; }
	return { implFacts.data(), implFacts.size() };
}

// -----------------------------------------------------------------------------
// -- character memory, whereabouts and trust
// -----------------------------------------------------------------------------

// liking from which something counts as a favorite
static constexpr i32 skImplMemoryFavorite = 20;

auto csim::CharacterComponentMemory::whereabouts(
) const -> MemoryWhereabouts const &
{
	return implWhereabouts;
}

auto csim::CharacterComponentMemory::whereaboutsMut() -> MemoryWhereabouts &
{
	return implWhereabouts;
}

auto csim::CharacterComponentMemory::distrust(
	MemoryPersona const persona
) const -> i32
{
	return implTies.strength(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Distrust
	);
}

auto csim::CharacterComponentMemory::distrustChange(
	MemoryPersona const persona,
	i32 const amount,
	CalendarTimestamp const now
) -> void
{
	i32 const change = std::clamp(amount, -distrust(persona), 100);
	if (change == 0) { return; }
	implTies.change(
		skMemoryPersonaSelf,
		persona,
		MemoryTieKind::Distrust,
		MemoryTieReason {
			.action = MemoryAction::Lie,
			.change = static_cast<i8>(change),
			.source = skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

auto csim::CharacterComponentMemory::believe(
	MemoryPersona const persona,
	MemorySubject const likes,
	i32 const strength,
	MemoryTieReason const & reason
) -> void
{
	i32 const before = (
		implTies.strength(persona, likes, MemoryTieKind::Liking)
	);
	if (before >= strength) { return; }
	MemoryTieReason more = reason;
	more.change = static_cast<i8>(std::min(strength - before, 100));
	implTies.change(persona, likes, MemoryTieKind::Liking, more);
}

auto csim::CharacterComponentMemory::favoriteOf(
	MemoryPersona const persona,
	MemorySubjectKind const kind
) const -> std::optional<MemorySubject>
{
	std::optional<MemorySubject> favorite {};
	i32 most = skImplMemoryFavorite - 1;
	for (MemoryTie const & tie : implTies.ties()) {
		bool const fits = (
			tie.from == persona
			&& tie.to.kind == kind
			&& tie.kind == MemoryTieKind::Liking
		);
		if (!fits || tie.strength <= most) { continue; }
		favorite = tie.to;
		most = tie.strength;
	}
	return favorite;
}

// -----------------------------------------------------------------------------
// -- character memory, consolidation
// -----------------------------------------------------------------------------

// share of familiarity kept each night, out of 8
static constexpr u32 skImplMemoryFamiliarityKeptEighths = 7u;

// strangers below this familiarity, unseen for a while, are forgotten
static constexpr u16 skImplMemoryForgetFamiliarity = 16u;
static constexpr u64 skImplMemoryForgetDays = 3u;

// days something that happened is remembered
static constexpr u64 skImplMemoryEpisodeDays = 5u;

// returns what being seen often at the site says about someone
static
auto impl_memory_fact_kind(csim::WorldSite const site) -> csim::MemoryFactKind
{
	switch (csim::world_site_kind(site)) {
		case csim::WorldSiteKind::Workplace:
			return csim::MemoryFactKind::WorksAt;
		case csim::WorldSiteKind::Home:
			return csim::MemoryFactKind::LivesAt;
		case csim::WorldSiteKind::Store:
		case csim::WorldSiteKind::Meeting:
		case csim::WorldSiteKind::Vehicle:
			return csim::MemoryFactKind::OftenAt;
	}
	return csim::MemoryFactKind::OftenAt;
}

// part of an irritation that turns into liking someone less each night
static constexpr i32 skImplMemoryIrritationCost = 8;

// least irritation that wears off in a night
static constexpr i32 skImplMemoryIrritationFade = 15;

// most people someone remembers, how much feelings about them matter, and
//   what those who don't matter are forgotten after
static constexpr usize skImplMemoryPeopleMax = 300u;
static constexpr i32 skImplMemoryMatters = 10;
static constexpr i32 skImplMemoryMattersLeast = 200;
static constexpr u64 skImplMemoryFadedDays = 12u;

// liking and familiarity it takes to be close, where living together counts
//   for a lot
static constexpr i32 skImplMemoryCloseLeast = 30;
static constexpr i32 skImplMemoryCloseHousehold = 1000;

auto csim::CharacterComponentMemory::consolidate(
	CalendarTimestamp const now,
	CharacterPersonality const & personality
) -> void
{
	// -- once a day
	u64 const day = calendar_day_index(now);
	if (implConsolidatedDay == day) { return; }
	implConsolidatedDay = day;

	// -- facts from places seen often
	for (MemorySighting const & sighting : implSightings) {
		if (sighting.days < skMemoryFactDaysMin) { continue; }
		MemoryFactKind const kind = impl_memory_fact_kind(sighting.site);
		auto const it = (
			std::ranges::find_if(
				implFacts,
				[&](MemoryFact const & fact) {
					return (
						fact.subject == sighting.persona
						&& fact.kind == kind
						&& fact.site.id == sighting.site.id
					);
				}
			)
		);
		if (it != implFacts.end()) {
			it->days = sighting.days;
			continue;
		}
		implFacts.emplace_back(
			MemoryFact {
				.subject = sighting.persona,
				.kind = kind,
				.site = sighting.site,
				.days = sighting.days,
			}
		);
	}

	// -- old events are let go, and feelings fade
	std::erase_if(
		implEpisodes,
		[day](MemoryEpisode const & episode) {
			u64 const seen = calendar_day_index(episode.createdAt);
			return seen + skImplMemoryEpisodeDays <= day;
		}
	);
	std::vector<MemoryTie> const ties(
		implTies.ties().begin(),
		implTies.ties().end()
	);
	for (MemoryTie const & tie : ties) {
		// those who stay irritated are liked less over time
		if (tie.kind != MemoryTieKind::Irritation) { continue; }
		i32 const bothered = tie.strength * (100 - personality.tolerance) / 100;
		i32 const cost = bothered / skImplMemoryIrritationCost;
		if (cost == 0) { continue; }
		implTies.change(
			tie.from,
			tie.to,
			MemoryTieKind::Liking,
			MemoryTieReason {
				.action = MemoryAction::Friction,
				.change = static_cast<i8>(-cost),
				.source = skMemoryPersonaSelf,
				.timestamp = now,
			}
		);
	}
	implTies.fade(
		skImplMemoryIrritationFade + personality.forgiveness * 3 / 10
	);
	std::erase_if(
		implHearsay,
		[day](MemoryHearsay const & hearsay) {
			u64 const happened = calendar_day_index(hearsay.claim.timestamp);
			return happened + skImplMemoryEpisodeDays <= day;
		}
	);

	// -- what those closest are up to, its household first
	struct Close { MemoryPersona persona; i32 score; };
	std::vector<Close> close {};
	for (MemoryPersona const persona : implPersonas.personas()) {
		bool const household = (
			implTies.strength(
				skMemoryPersonaSelf,
				persona,
				MemoryTieKind::Household
			) > 0
		);
		i32 const familiar = static_cast<i32>(
			memory_persona_familiarity_percent(
				implPersonas.data(persona).familiarity
			)
		);
		i32 const score = (
			(household ? skImplMemoryCloseHousehold : 0)
			+ liking(persona)
			+ familiar
		);
		if (score < skImplMemoryCloseLeast) { continue; }
		close.emplace_back(Close { .persona = persona, .score = score });
	}
	std::ranges::sort(
		close,
		{},
		[](Close const & entry) {
			return std::pair { -entry.score, entry.persona.index };
		}
	);
	std::vector<MemoryPersona> closest {};
	for (Close const & entry : close) {
		if (closest.size() == skMemoryCloseMax) { break; }
		closest.emplace_back(entry.persona);
	}
	implWhereabouts.consolidate(now, closest);

	// -- people in what is still remembered
	std::vector<MemoryPersona> involved {};
	for (MemoryEpisode const & episode : implEpisodes) {
		involved.insert(
			involved.end(),
			episode.claim.actors.begin(),
			episode.claim.actors.end()
		);
	}
	for (MemoryHearsay const & hearsay : implHearsay) {
		involved.insert(
			involved.end(),
			hearsay.claim.actors.begin(),
			hearsay.claim.actors.end()
		);
		for (MemoryHearsaySource const & source : hearsay.sources) {
			involved.emplace_back(source.persona);
		}
	}

	for (MemoryTie const & tie : implTies.ties()) {
		involved.emplace_back(tie.from);
		involved.emplace_back(tie.to.persona);
	}
	for (MemoryBondBelief const & belief : implBonds.beliefs()) {
		involved.emplace_back(belief.a);
		involved.emplace_back(belief.b);
	}

	// -- familiarity fades, and strangers not seen for a while are forgotten
	for (MemoryPersona const persona : implPersonas.personas()) {
		MemoryPersonaData & data = implPersonas.dataMut(persona);
		data.familiarity = (
			static_cast<u16>(
				data.familiarity * skImplMemoryFamiliarityKeptEighths / 8u
			)
		);
		bool const stranger = (
			!data.name
			&& data.familiarity < skImplMemoryForgetFamiliarity
			&& calendar_day_index(data.lastSeen) + skImplMemoryForgetDays <= day
			&& !std::ranges::contains(involved, persona)
		);
		if (!stranger) { continue; }
		implForget(persona);
	}

	// -- and so are those who matter the least, once there are too many
	struct Known { MemoryPersona persona; i32 matters; };
	std::vector<Known> known {};
	for (MemoryPersona const persona : implPersonas.personas()) {
		MemoryPersonaData const & data = implPersonas.data(persona);
		bool const household = (
			implTies.strength(
				skMemoryPersonaSelf,
				persona,
				MemoryTieKind::Household
			) > 0
		);
		if (household) { continue; }

		// -- nor family, friends, enemies and lovers, past ones included
		bool const bonded = (
			std::ranges::any_of(
				implBonds.beliefsOf(skMemoryPersonaSelf),
				[persona](MemoryBondBelief const & belief) {
					return belief.a == persona || belief.b == persona;
				}
			)
		);
		if (bonded) { continue; }
		i32 const matters = (
			data.familiarity + std::abs(liking(persona)) * skImplMemoryMatters
		);
		u64 const seen = calendar_day_index(data.lastSeen);
		bool const faded = (
			matters < skImplMemoryMattersLeast
			&& seen + skImplMemoryFadedDays <= day
		);
		if (faded) {
			implForget(persona);
			continue;
		}
		known.emplace_back(Known { .persona = persona, .matters = matters });
	}
	std::ranges::sort(
		known,
		{},
		[](Known const & entry) {
			return std::pair { entry.matters, entry.persona.index };
		}
	);
	usize const spare = (
		known.size() - std::min(known.size(), skImplMemoryPeopleMax)
	);
	for (usize index = 0u; index < spare; ++index) {
		implForget(known[index].persona);
	}
}

auto csim::CharacterComponentMemory::implForget(
	MemoryPersona const persona
) -> void
{
	implPersonas.forget(persona);
	implTies.forget(persona);
	implBonds.forget(persona);
	implWhereabouts.forget(persona);
	std::erase_if(
		implSightings,
		[persona](MemorySighting const & s) { return s.persona == persona; }
	);
	std::erase_if(
		implExchanges,
		[persona](MemoryExchange const & e) { return e.persona == persona; }
	);
	std::erase_if(
		implFacts,
		[persona](MemoryFact const & fact) { return fact.subject == persona; }
	);
	std::erase_if(
	implInView,
	[persona](MemoryInView const & seen) { return seen.persona == persona; }
	);
	if (implTopic && implTopic->about == persona) { implTopic.reset(); }
	if (implDisagreement && implDisagreement->with == persona) {
	implDisagreement.reset();
	}
}

// -----------------------------------------------------------------------------
// -- character memory systems
// -----------------------------------------------------------------------------

// ticks between growing familiar with the people in view
static constexpr u64 skImplMemorySeenInterval = 8u;

// ticks between counting where the people in view are
static constexpr u64 skImplMemorySightingInterval = 60u;

auto csim::memory_front_shown(
	i32v2 const facing,
	i32v2 const towardsViewer
) -> bool
{
	// those who aren't turned any way show it to everyone
	if (facing == i32v2 { 0, 0 } || towardsViewer == i32v2 { 0, 0 }) {
		return true;
	}
	auto const dot = [](i32v2 const a, i32v2 const b) {
		return i64 { a.x } * b.x + i64 { a.y } * b.y;
	};
	i64 const ahead = dot(facing, towardsViewer);
	i64 const lengths = dot(facing, facing) * dot(towardsViewer, towardsViewer);
	return ahead > 0 && ahead * ahead * 2 >= lengths;
}

// makes out a little more of someone in view
// returns true if that was anything new
static
auto impl_memory_make_out(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterAppearance const & appearance,
	csim::MemoryPersonaTable const & personas,
	csim::MemoryInView & seen
) -> bool
{
	// -- how well they can be seen
	auto const * const talk = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	auto const * const otherTalk = (
		registry.try_get<csim::CharacterComponentConversation>(seen.entity)
	);
	bool const talking = (
		talk
		&& otherTalk
		&& talk->conversation.id != 0u
		&& talk->conversation.id == otherTalk->conversation.id
	);
	i32v2 const offset = (
		registry.get<csim::CharacterComponentPosition>(character).value.position
		- registry.get<csim::CharacterComponentPosition>(seen.entity)
			.value.position
	);
	auto const * const facing = (
		registry.try_get<csim::CharacterComponentFacing>(seen.entity)
	);
	bool const shown = talking || csim::memory_front_shown(
		facing ? facing->direction : i32v2 { 0, 0 },
		offset
	);
	i32 const scale = (
		csim::character_watch_subject(registry, character) == seen.entity
		? 2
		: 1
	);
	i32 const distance = std::max(std::abs(offset.x), std::abs(offset.y));
	bool const front = (
		shown && (talking || distance <= csim::skMemoryClothesRange * scale)
	);
	bool const close = (
		shown && (talking || distance <= csim::skMemoryFaceRange * scale)
	);

	// -- everything there is to see from here
	using Group = csim::CharacterTraitGroup;
	u64 const bits = (
		csim::character_trait_group_bits(Group::Body)
		| (front ? csim::character_trait_group_bits(Group::Clothes) : 0u)
		| (close ? csim::character_trait_group_bits(Group::Face) : 0u)
	);
	csim::CharacterTraits const there = appearance.traits.within(bits);
	u32 const before = seen.traits.count();

	// -- what is already known of them is recognised at once
	if (personas.valid(seen.persona)) {
		csim::MemoryPersonaData const & known = personas.data(seen.persona);
		if (known.believed == seen.entity) {
			seen.traits.learn(
				there.within(known.appearance.traits.known())
			);
		}
	}

	// -- or the next most noticeable thing, after a while
	u64 const left = there.known() & ~seen.traits.known();
	if (left != 0u) {
		u8 const needed = (
			talking ? csim::skMemoryTraitTalkTicks : csim::skMemoryTraitTicks
		);
		seen.ticks += static_cast<u8>(scale);
		if (seen.ticks >= needed) {
			u32 const next = static_cast<u32>(std::countr_zero(left)) / 3u;
			auto const trait = static_cast<csim::CharacterTrait>(next);
			seen.traits.set(trait, there.get(trait));
			seen.ticks -= needed;
		}
	}

	// -- and at last the face, or sooner if it is a known one
	bool const finishes = (
		seen.guess
		&& close
		&& (
			(there.known() & ~seen.traits.known()) == 0u
			|| personas.faceKnown(appearance.face)
		)
	);
	if (finishes) { seen.faceTicks += static_cast<u8>(scale); }
	bool const face = finishes && seen.faceTicks >= csim::skMemoryFaceTicks;
	if (face) { seen.guess = false; }
	return face || seen.traits.count() != before;
}

// ticks between keeping track of where everyone is
static constexpr u64 skImplMemorySpottedInterval = 20u;

// familiarity below which nobody cares where a stranger is
static constexpr u16 skImplMemorySpottedFamiliarity = 30u;

// how much more certain seeing someone in church makes their faith each time
static constexpr i32 skImplMemoryWorship = 4;

// notes where the character and those it sees are, and who goes to church
static
auto impl_memory_spot(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterComponentMemory & memory,
	csim::CalendarTimestamp const now
) -> void
{
	memory.whereaboutsMut().recordOwn(
		csim::world_site_at(
			registry.get<csim::CharacterComponentPosition>(character).value
		),
		now
	);
	for (csim::MemoryInView const & seen : memory.inView()) {
		if (!memory.personas().valid(seen.persona)) { continue; }
		csim::MemoryPersonaData const & data = (
			memory.personas().data(seen.persona)
		);
		bool const matters = (
			data.name || data.familiarity >= skImplMemorySpottedFamiliarity
		);
		if (!matters) { continue; }
		std::optional<csim::WorldSite> const site = csim::world_site_at(
			registry.get<csim::CharacterComponentPosition>(seen.entity).value
		);
		if (!site) { continue; }
		memory.whereaboutsMut().recordSpotted(seen.persona, *site, now);
		csim::Faith const faith = csim::faith_of_church(*site);
		if (faith == csim::Faith::None) { continue; }
		i32 const sure = memory.ties().strength(
			seen.persona,
			faith,
			csim::MemoryTieKind::Liking
		);
		memory.believe(
			seen.persona,
			faith,
			std::min(sure + skImplMemoryWorship, csim::skMemoryTieStrengthMax),
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Worship,
				.change = 0,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = now,
			}
		);
	}
}

// traits it takes to take someone for anyone
static constexpr u32 skImplMemoryTraitsLeast = 3u;

// recognises everyone the character sees, keeping who was already in view
static
auto impl_memory_perceive_character(
	entt::registry & registry,
	entt::entity const character,
	csim::CalendarTimestamp const now
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(character);
	auto const & perception = (
		registry.get<csim::CharacterComponentPerception>(character)
	);
	srat::slice<csim::MemoryInView const> const previous = memory.inView();

	std::vector<csim::MemoryInView> inView {};
	for (entt::entity const other : perception.visibleCharacters()) {
		// -- someone already in view stays who they were recognised as
		auto const kept = (
			std::ranges::find(
				previous,
				other,
				&csim::MemoryInView::entity
			)
		);
		bool const old = (
			kept != previous.end()
			&& (
				kept->persona == csim::skMemoryPersonaSentinel
				|| memory.personas().valid(kept->persona)
			)
		);
		auto const * const appearance = (
			registry.try_get<csim::CharacterComponentAppearance>(other)
		);
		if (!appearance) { continue; }
		csim::MemoryInView seen = (
			old
			? *kept
			: csim::MemoryInView {
				.entity = other,
				.persona = csim::skMemoryPersonaSentinel,
				.guess = true,
			}
		);
		bool const news = impl_memory_make_out(
			registry,
			character,
			appearance->value,
			memory.personas(),
			seen
		);

		// which takes a few things to go by
		bool const enough = (
			!seen.guess || seen.traits.count() >= skImplMemoryTraitsLeast
		);
		if ((old && !news) || !enough) {
			inView.emplace_back(seen);
			continue;
		}

		// -- recognise them by it
		csim::CharacterAppearance caught = appearance->value;
		caught.traits = seen.traits;
		csim::MemoryPersona const before = seen.persona;
		seen.persona = memory.observe(
			csim::MemoryPersonaObservation {
				.entity = other,
				.appearance = caught,
				.cues = (
					seen.guess
					? u8 { 0u }
					: static_cast<u8>(csim::MemoryPersonaCue::Face)
				),
				.name = std::nullopt,
			},
			now
		);

		// -- who can't have changed in plain sight
		bool const same = (
			!seen.guess
			&& before != seen.persona
			&& memory.personas().valid(before)
			&& memory.personas().data(before).anonymous()
			&& memory.personas().data(before).believed == other
		);
		if (same) { memory.identify(seen.persona, before); }

		// -- which may have turned out to be the same as someone else in view
		for (csim::MemoryInView & entry : inView) {
			bool const gone = (
				entry.persona != csim::skMemoryPersonaSentinel
				&& !memory.personas().valid(entry.persona)
			);
			if (gone) { entry.persona = seen.persona; }
		}
		inView.emplace_back(seen);
	}
	memory.inViewAssign({ inView.data(), inView.size() });

	// -- just seeing people hardly counts, unless paying attention to them
	u64 const stagger = entt::to_integral(character);
	if ((now.tick + stagger) % skImplMemorySeenInterval == 0u) {
		memory.inViewFamiliarize(1u);
		auto const * const watch = (
			registry.try_get<csim::CharacterComponentWatch>(character)
		);
		for (csim::MemoryInView const & seen : memory.inView()) {
			bool const watched = watch && watch->subject == seen.entity;
			if (!watched || seen.guess) { continue; }
			memory.personaFamiliarize(seen.persona, 1u);
		}
	}

	// -- keep track of where everyone is
	if ((now.tick + stagger) % skImplMemorySpottedInterval == 0u) {
		impl_memory_spot(registry, character, memory, now);
	}

	// -- every so often, count where the people in view are
	if ((now.tick + stagger) % skImplMemorySightingInterval != 0u) { return; }
	for (csim::MemoryInView const & seen : memory.inView()) {
		std::optional<csim::WorldSite> const site = (
			csim::world_site_at(
				registry.get<csim::CharacterComponentPosition>(seen.entity).value
			)
		);
		if (!site || !memory.personas().valid(seen.persona)) { continue; }
		memory.recordSighting(seen.persona, *site, now);

		// -- and anyone, as a face in the crowd
		memory.whereaboutsMut().recordGlimpse(
			seen.persona,
			seen.traits,
			*site,
			now
		);
	}
}

auto csim::characters_memory_perceive(
	CharactersMemoryInfo const & memoryInfo
) -> void
{
	entt::registry & registry = memoryInfo.registry;
	auto & memories = registry.storage<CharacterComponentMemory>();
	entt::entity const * const characters = memories.data();
	executor_parallel_for(
		memoryInfo.executor,
		static_cast<u32>(memories.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- perceive
				// a character only writes its own memory
				impl_memory_perceive_character(
					registry,
					characters[index],
					memoryInfo.timestamp
				);
			}
		}
	);
}

// returns who the character takes an actor of an event to be
static
auto impl_memory_actor(
	csim::CharacterComponentMemory const & memory,
	entt::entity const character,
	entt::entity const actor,
	bool const takesPart
) -> csim::MemoryPersona
{
	if (actor == character) { return csim::skMemoryPersonaSelf; }
	srat::slice<csim::MemoryInView const> const inView = memory.inView();
	auto const seen = (
		std::ranges::find(
			inView,
			actor,
			&csim::MemoryInView::entity
		)
	);
	if (seen != inView.end()) { return seen->persona; }

	// -- those in it know who they are with
	if (!takesPart) { return csim::skMemoryPersonaSentinel; }
	return (
		memory.personas().believedPersona(actor)
		.value_or(csim::skMemoryPersonaSentinel)
	);
}

// remembers the event if the character took part in it or sees it happening
static
auto impl_memory_witness_event(
	csim::CharacterComponentMemory & memory,
	entt::entity const character,
	csim::MemoryEvent const event,
	csim::CalendarTimestamp const now
) -> void
{
	// -- who the character can tell is involved
	csim::MemoryEventCreateInfo const & info = csim::memory_event_info(event);
	std::array<csim::MemoryPersona, csim::skMemoryEventActorsMax> actors {};
	actors.fill(csim::skMemoryPersonaSentinel);
	u8 perceived = 0u;
	bool const takesPart = std::ranges::contains(info.actors, character);
	for (u32 actor = 0u; actor < info.actorCount; ++actor) {
		actors[actor] = (
			impl_memory_actor(memory, character, info.actors[actor], takesPart)
		);
		if (actors[actor] == csim::skMemoryPersonaSentinel) { continue; }
		perceived |= static_cast<u8>(1u << actor);
	}
	if (perceived == 0u) { return; }

	// -- nobody makes much of having been drunk themself
	bool const drunk = (
		info.action == csim::MemoryAction::Drunk
		|| info.action == csim::MemoryAction::PassedOut
	);
	if (drunk && takesPart) { return; }

	// -- remember it
	memory.witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = info.action,
				.actorCount = info.actorCount,
				.actors = actors,
				.site = csim::world_site_at(info.place),
				.timestamp = now,
			},
			.perceived = static_cast<u8>(
				perceived | static_cast<u8>(csim::MemoryPerceived::Action)
			),
			.salience = csim::memory_action_notability(info.action),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

auto csim::characters_memory_witness(
	CharactersMemoryInfo const & memoryInfo
) -> void
{
	// -- events happening now
	std::vector<MemoryEvent> happening {};
	for (Conversation const conversation : conversations_active()) {
		MemoryEvent const event = conversation_event(conversation);
		if (event.id == 0u || !memory_event_valid(event)) { continue; }
		happening.emplace_back(event);
	}
	entt::registry & registry = memoryInfo.registry;
	auto const drinkers = registry.view<CharacterComponentIntoxication>();
	for (entt::entity const character : drinkers) {
		auto const & drinker = (
			drinkers.get<CharacterComponentIntoxication>(character)
		);
		bool const shows = (
			drinker.level / 10u >= skCharacterWasted
			&& drinker.event.id != 0u
			&& memory_event_valid(drinker.event)
		);
		if (shows) { happening.emplace_back(drinker.event); }
	}
	if (happening.empty()) { return; }

	auto & memories = registry.storage<CharacterComponentMemory>();
	entt::entity const * const characters = memories.data();
	executor_parallel_for(
		memoryInfo.executor,
		static_cast<u32>(memories.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- check if awake
				// a character only writes its own memory
				entt::entity const character = characters[index];
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const asleep = (
					activity
					&& character_activity_unconscious(activity->kind)
				);
				if (asleep) { continue; }

				// -- remember what it sees
				for (MemoryEvent const event : happening) {
					impl_memory_witness_event(
						memories.get(character),
						character,
						event,
						memoryInfo.timestamp
					);
				}
			}
		}
	);
}

auto csim::characters_memory_events_sweep(
	CharactersMemoryInfo const & memoryInfo
) -> void
{
	// -- once a day
	CalendarTimestamp const now = memoryInfo.timestamp;
	if (now.tick % skCalendarTicksPerDay != 0u) { return; }

	// -- events still remembered
	std::vector<MemoryEvent> remembered {};
	auto const view = memoryInfo.registry.view<CharacterComponentMemory>();
	for (entt::entity const character : view) {
		auto const & memory = view.get<CharacterComponentMemory>(character);
		for (MemoryEpisode const & episode : memory.episodes()) {
			remembered.emplace_back(episode.event);
		}
		for (MemoryHearsay const & hearsay : memory.hearsay()) {
			remembered.emplace_back(hearsay.event);
		}
	}
	std::ranges::sort(remembered);

	// -- destroy the rest, unless still fresh
	// copied, as destroying changes the list
	srat::slice<MemoryEvent const> const eventSlice = memory_events();
	std::vector<MemoryEvent> const events(
		eventSlice.begin(),
		eventSlice.end()
	);
	for (MemoryEvent const event : events) {
		if (std::ranges::binary_search(remembered, event)) { continue; }
		CalendarTimestamp const happened = memory_event_info(event).timestamp;
		if (now < happened + calendar_days(1u)) { continue; }
		memory_event_destroy(event);
	}
}

auto csim::characters_memory_consolidate(
	CharactersMemoryInfo const & memoryInfo
) -> void
{
	entt::registry & registry = memoryInfo.registry;
	auto & memories = registry.storage<CharacterComponentMemory>();
	entt::entity const * const characters = memories.data();
	executor_parallel_for(
		memoryInfo.executor,
		static_cast<u32>(memories.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- consolidate while asleep
				// a character only writes its own memory
				entt::entity const character = characters[index];
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const asleep = (
					activity
					&& character_activity_unconscious(activity->kind)
				);
				if (!asleep) { continue; }
				memories.get(character).consolidate(
					memoryInfo.timestamp,
					character_personality(registry, character)
				);
			}
		}
	);
}

auto csim::characters_memory_schedule_add(Schedule const schedule) -> void
{
	// -- perceive
	srat::array<ScheduleSection, 7> const perceiveSections {{
		schedule_section_read<CharacterComponentFacing>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentWatch>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentAppearance>(),
		schedule_section_write<CharacterComponentMemory>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-memory-perceive",
			.sections = { perceiveSections.ptr(), perceiveSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_memory_perceive(
					CharactersMemoryInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- witness
	srat::array<ScheduleSection, 5> const witnessSections {{
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<MemoryEvent>(),
		schedule_section_write<CharacterComponentMemory>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-memory-witness",
			.sections = { witnessSections.ptr(), witnessSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_memory_witness(
					CharactersMemoryInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- events sweep
	srat::array<ScheduleSection, 2> const sweepSections {{
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_write<MemoryEvent>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-memory-events-sweep",
			.sections = { sweepSections.ptr(), sweepSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_memory_events_sweep(
					CharactersMemoryInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- consolidate
	srat::array<ScheduleSection, 4> const consolidateSections {{
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentMemory>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-memory-consolidate",
			.sections = { consolidateSections.ptr(), consolidateSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_memory_consolidate(
					CharactersMemoryInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}
