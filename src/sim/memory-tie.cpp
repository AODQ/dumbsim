#include <sim/memory-tie.hpp>

#include <algorithm>
#include <tuple>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how much ties fade each night, and how weak they have to be to be dropped
static constexpr i32 skImplMemoryTieFade = 2;
static constexpr i32 skImplMemoryTieNeutral = 3;

// returns true if the tie wears off by itself
static
auto impl_tie_fades(csim::MemoryTie const & tie) -> bool
{
	switch (tie.to.kind) {
		case csim::MemorySubjectKind::Faith:
		case csim::MemorySubjectKind::Team:
			return false;
		case csim::MemorySubjectKind::Person:
		case csim::MemorySubjectKind::Place:
			break;
	}
	switch (tie.kind) {
		case csim::MemoryTieKind::Household:
		case csim::MemoryTieKind::Respect:
			return false;
		case csim::MemoryTieKind::Liking:
		case csim::MemoryTieKind::Irritation:
		case csim::MemoryTieKind::Distrust:
		case csim::MemoryTieKind::Attraction:
		case csim::MemoryTieKind::Fear:
			break;
	}
	return true;
}

// how much attraction and fear settle each night
static constexpr i32 skImplMemoryTieAttractionFade = 8;
static constexpr i32 skImplMemoryTieFearFade = 1;

// returns how far the tie drifts towards where it rests in a night
static
auto impl_tie_fade_step(
	csim::MemoryTieKind const kind,
	i32 const irritation
) -> i32
{
	switch (kind) {
		case csim::MemoryTieKind::Irritation: return irritation;
		case csim::MemoryTieKind::Attraction:
			return skImplMemoryTieAttractionFade;
		case csim::MemoryTieKind::Fear: return skImplMemoryTieFearFade;
		case csim::MemoryTieKind::Liking:
		case csim::MemoryTieKind::Household:
		case csim::MemoryTieKind::Distrust:
		case csim::MemoryTieKind::Respect:
			break;
	}
	return skImplMemoryTieFade;
}

// returns the lowest the tie can be, fear never being less than none
static
auto impl_tie_least(csim::MemoryTieKind const kind) -> i32
{
	bool const atLeastNone = kind == csim::MemoryTieKind::Fear;
	return atLeastNone ? 0 : -csim::skMemoryTieStrengthMax;
}

static
auto impl_tie_key(
	csim::MemoryTie const & tie
) -> std::tuple<csim::MemoryPersona, csim::MemorySubject, csim::MemoryTieKind>
{
	return { tie.from, tie.to, tie.kind };
}

// distance from where a tie rests at which that slowly follows along
static constexpr i32 skImplMemoryTieRestFollow = 20;

// returns how large a change feels, given the impression someone made
// good things count for less from those disliked, and bad things for more
static
auto impl_tie_colored(i32 const change, i32 const rest) -> i32
{
	if (rest == 0) { return change; }
	bool const fitting = (change > 0) == (rest > 0);
	i32 const colored = change * (fitting ? 5 : 3) / 4;
	return colored == 0 ? change : colored;
}

// returns the sum as a change or strength, at most the maximum either way
static
auto impl_tie_sum(i32 const a, i32 const b) -> i8
{
	i32 const max = csim::skMemoryTieStrengthMax;
	return static_cast<i8>(std::clamp(a + b, -max, max));
}

// -----------------------------------------------------------------------------
// -- memory tie
// -----------------------------------------------------------------------------

auto csim::MemoryTieTable::strength(
	MemoryPersona const from,
	MemorySubject const to,
	MemoryTieKind const kind
) const -> i32
{
	std::optional<MemoryTie> const tie = find(from, to, kind);
	return tie ? tie->strength : 0;
}

auto csim::MemoryTieTable::find(
	MemoryPersona const from,
	MemorySubject const to,
	MemoryTieKind const kind
) const -> std::optional<MemoryTie>
{
	std::tuple const key { from, to, kind };
	auto const it = std::ranges::lower_bound(implTies, key, {}, impl_tie_key);
	bool const found = it != implTies.end() && impl_tie_key(*it) == key;
	return found ? std::optional { *it } : std::nullopt;
}

auto csim::MemoryTieTable::tiesOf(
	MemoryPersona const persona
) const -> std::vector<MemoryTie>
{
	std::vector<MemoryTie> of {};
	for (MemoryTie const & tie : implTies) {
		bool const part = tie.from == persona || tie.to == MemorySubject { persona };
		if (part) { of.emplace_back(tie); }
	}
	return of;
}

auto csim::MemoryTieTable::ties() const -> srat::slice<MemoryTie const>
{
	if (implTies.empty()) { return {}; }
	return { implTies.data(), implTies.size() };
}

auto csim::MemoryTieTable::change(
	MemoryPersona const from,
	MemorySubject const to,
	MemoryTieKind const kind,
	MemoryTieReason const & reason
) -> void
{
	if (MemorySubject { from } == to) { return; }

	// -- the tie, or a neutral new one
	std::tuple const key { from, to, kind };
	auto it = std::ranges::lower_bound(implTies, key, {}, impl_tie_key);
	if (it == implTies.end() || impl_tie_key(*it) != key) {
		it = implTies.insert(
			it,
			MemoryTie {
				.from = from,
				.to = to,
				.kind = kind,
				.strength = 0,
				.reasonCount = 0u,
				.reasons = {},
			}
		);
	}
	bool const plain = (
		reason.action == MemoryAction::Impression || kind != MemoryTieKind::Liking
	);
	i32 const felt = (
		plain ? reason.change : impl_tie_colored(reason.change, it->rest)
	);
	it->strength = static_cast<i8>(
		std::max<i32>(impl_tie_sum(it->strength, felt), impl_tie_least(kind))
	);

	// -- more of the same
	if (it->reasonCount > 0u) {
		MemoryTieReason & last = it->reasons[it->reasonCount - 1u];
		bool const same = (
			last.action == reason.action && last.source == reason.source
		);
		if (same) {
			last.change = impl_tie_sum(last.change, reason.change);
			last.timestamp = reason.timestamp;
			return;
		}
	}

	// -- or something new, dropping the oldest
	if (it->reasonCount == skMemoryTieReasonsMax) {
		std::ranges::rotate(it->reasons, it->reasons.begin() + 1);
		it->reasonCount -= 1u;
	}
	it->reasons[it->reasonCount] = reason;
	it->reasonCount += 1u;
}

auto csim::MemoryTieTable::impress(
	MemoryPersona const person,
	MemoryTieReason const & reason
) -> void
{
	// -- within limits
	std::optional<MemoryTie> const before = (
		find(skMemoryPersonaSelf, person, MemoryTieKind::Liking)
	);
	i32 const rest = before ? before->rest : 0;
	i32 const limit = skMemoryTieRestMax;
	i32 const impressed = std::clamp(rest + reason.change, -limit, limit);
	if (impressed == rest) { return; }

	// -- felt now, and from then on
	MemoryTieReason limited = reason;
	limited.change = static_cast<i8>(
		memory_tie_change_limit(
			before ? before->strength : 0,
			impressed - rest,
			limit
		)
	);
	change(skMemoryPersonaSelf, person, MemoryTieKind::Liking, limited);
	auto const it = std::ranges::lower_bound(
		implTies,
		std::tuple {
			skMemoryPersonaSelf,
			MemorySubject { person },
			MemoryTieKind::Liking,
		},
		{},
		impl_tie_key
	);
	it->rest = static_cast<i8>(impressed);
}

auto csim::MemoryTieTable::restAssign(
	MemoryPersona const from,
	MemorySubject const to,
	MemoryTieKind const kind,
	i32 const rest
) -> void
{
	if (MemorySubject { from } == to) { return; }
	std::tuple const key { from, to, kind };
	auto it = std::ranges::lower_bound(implTies, key, {}, impl_tie_key);
	if (it == implTies.end() || impl_tie_key(*it) != key) {
		it = implTies.insert(
			it,
			MemoryTie {
				.from = from,
				.to = to,
				.kind = kind,
				.strength = 0,
				.reasonCount = 0u,
				.reasons = {},
			}
		);
	}
	it->rest = static_cast<i8>(
		std::clamp(rest, impl_tie_least(kind), skMemoryTieStrengthMax)
	);
}

auto csim::MemoryTieTable::fade(i32 const irritation) -> void
{
	for (MemoryTie & tie : implTies) {
		if (!impl_tie_fades(tie)) { continue; }
		i32 const apart = tie.strength - tie.rest;
		i32 const step = std::min(
			impl_tie_fade_step(tie.kind, irritation),
			std::abs(apart)
		);
		tie.strength = impl_tie_sum(tie.strength, apart > 0 ? -step : step);

		// -- which slowly changes when it keeps being far off
		bool const follows = (
			tie.rest != 0 && std::abs(apart) >= skImplMemoryTieRestFollow
		);
		if (follows) { tie.rest = impl_tie_sum(tie.rest, apart > 0 ? 1 : -1); }
	}
	std::erase_if(
		implTies,
		[](MemoryTie const & tie) {
			i32 const strength = std::abs(static_cast<i32>(tie.strength));
			return (
				impl_tie_fades(tie)
				&& tie.rest == 0
				&& strength < skImplMemoryTieNeutral
			);
		}
	);
}

auto csim::MemoryTieTable::replace(
	MemoryPersona const from,
	MemoryPersona const into
) -> void
{
	// -- rename
	for (MemoryTie & tie : implTies) {
		if (tie.from == from) { tie.from = into; }
		if (tie.to == MemorySubject { from }) { tie.to = MemorySubject { into }; }
		for (MemoryTieReason & reason : tie.reasons) {
			if (reason.source == from) { reason.source = into; }
		}
	}
	std::erase_if(
		implTies,
		[](MemoryTie const & tie) {
			return MemorySubject { tie.from } == tie.to;
		}
	);

	// -- keep the stronger of two
	std::ranges::stable_sort(
		implTies,
		[](MemoryTie const & a, MemoryTie const & b) {
			if (impl_tie_key(a) != impl_tie_key(b)) {
				return impl_tie_key(a) < impl_tie_key(b);
			}
			return (
				std::abs(static_cast<i32>(a.strength))
				> std::abs(static_cast<i32>(b.strength))
			);
		}
	);
	auto const doubles = std::ranges::unique(implTies, {}, impl_tie_key);
	implTies.erase(doubles.begin(), doubles.end());
}

auto csim::MemoryTieTable::timestampsCap(CalendarTimestamp const cap) -> void
{
	for (MemoryTie & tie : implTies) {
		for (MemoryTieReason & reason : tie.reasons) {
			reason.timestamp = std::min(reason.timestamp, cap);
		}
	}
}

auto csim::MemoryTieTable::forget(MemoryPersona const persona) -> void
{
	std::erase_if(
		implTies,
		[persona](MemoryTie const & tie) {
			return tie.from == persona || tie.to == MemorySubject { persona };
		}
	);
}

// -----------------------------------------------------------------------------
// -- memory action effect
// -----------------------------------------------------------------------------

auto csim::memory_action_effects(
	MemoryAction const action
) -> srat::slice<MemoryActionEffect const>
{
	using Role = MemoryEffectRole;
	using Kind = MemoryTieKind;
	static constexpr std::array<MemoryActionEffect, 2> skConversation {{
		{ Role::Actor0, Role::Actor1, Kind::Liking, 4 },
		{ Role::Actor1, Role::Actor0, Kind::Liking, 4 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skArgument {{
		{ Role::Actor0, Role::Actor1, Kind::Liking, -25 },
		{ Role::Actor1, Role::Actor0, Kind::Liking, -25 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skReconciliation {{
		{ Role::Actor0, Role::Actor1, Kind::Liking, 15 },
		{ Role::Actor1, Role::Actor0, Kind::Liking, 15 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skStoodUp {{
		{ Role::Actor1, Role::Actor0, Kind::Liking, -10 },
		{ Role::Observer, Role::Actor0, Kind::Liking, -4 },
	}};
	static constexpr std::array<MemoryActionEffect, 1> skLateness {{
		{ Role::Observer, Role::Actor0, Kind::Liking, -3 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skLie {{
		{ Role::Actor1, Role::Actor0, Kind::Liking, -15 },
		{ Role::Observer, Role::Actor0, Kind::Liking, -6 },
	}};
	static constexpr std::array<MemoryActionEffect, 1> skCult {{
		{ Role::Observer, Role::Actor0, Kind::Liking, -10 },
	}};
	static constexpr std::array<MemoryActionEffect, 1> skDrunk {{
		{ Role::Observer, Role::Actor0, Kind::Liking, -5 },
	}};
	static constexpr std::array<MemoryActionEffect, 1> skPassedOut {{
		{ Role::Observer, Role::Actor0, Kind::Liking, -12 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skBreakIn {{
		{ Role::Actor1, Role::Actor0, Kind::Liking, -45 },
		{ Role::Observer, Role::Actor0, Kind::Liking, -20 },
	}};
	static constexpr std::array<MemoryActionEffect, 2> skStalk {{
		{ Role::Actor1, Role::Actor0, Kind::Liking, -30 },
		{ Role::Observer, Role::Actor0, Kind::Liking, -12 },
	}};
	static constexpr std::array<MemoryActionEffect, 1> skProwl {{
		{ Role::Observer, Role::Actor0, Kind::Liking, -12 },
	}};
	// -- violence frightens the victim and anyone who knows of it, and costs
	//   the attacker the respect of those who weren't hit
	static constexpr std::array<MemoryActionEffect, 3> skPunch {{
		{ Role::Actor1, Role::Actor0, Kind::Fear, 25 },
		{ Role::Observer, Role::Actor0, Kind::Fear, 10 },
		{ Role::Observer, Role::Actor0, Kind::Respect, -5 },
	}};
	static constexpr std::array<MemoryActionEffect, 3> skStab {{
		{ Role::Actor1, Role::Actor0, Kind::Fear, 60 },
		{ Role::Observer, Role::Actor0, Kind::Fear, 35 },
		{ Role::Observer, Role::Actor0, Kind::Respect, -20 },
	}};
	static constexpr std::array<MemoryActionEffect, 3> skShotWithGun {{
		{ Role::Actor1, Role::Actor0, Kind::Fear, 80 },
		{ Role::Observer, Role::Actor0, Kind::Fear, 50 },
		{ Role::Observer, Role::Actor0, Kind::Respect, -30 },
	}};
	switch (action) {
		case MemoryAction::Punch:
			return { skPunch.data(), skPunch.size() };
		case MemoryAction::Stab:
			return { skStab.data(), skStab.size() };
		case MemoryAction::ShotWithGun:
			return { skShotWithGun.data(), skShotWithGun.size() };
		case MemoryAction::Stalk:
			return { skStalk.data(), skStalk.size() };
		case MemoryAction::Prowl:
			return { skProwl.data(), skProwl.size() };
		case MemoryAction::BreakIn:
			return { skBreakIn.data(), skBreakIn.size() };
		case MemoryAction::Drunk:
			return { skDrunk.data(), skDrunk.size() };
		case MemoryAction::PassedOut:
			return { skPassedOut.data(), skPassedOut.size() };
		case MemoryAction::Cult:
			return { skCult.data(), skCult.size() };
		case MemoryAction::Lie:
			return { skLie.data(), skLie.size() };
		case MemoryAction::StoodUp:
			return { skStoodUp.data(), skStoodUp.size() };
		case MemoryAction::Lateness:
			return { skLateness.data(), skLateness.size() };
		case MemoryAction::Reconciliation:
			return { skReconciliation.data(), skReconciliation.size() };
		case MemoryAction::Conversation:
			return { skConversation.data(), skConversation.size() };
		case MemoryAction::Argument:
			return { skArgument.data(), skArgument.size() };
		// -- nothing yet
		case MemoryAction::Presence:
		case MemoryAction::Stare:
		case MemoryAction::Worship:
		case MemoryAction::Impression:
		case MemoryAction::Taste:
		case MemoryAction::Banter:
		case MemoryAction::Rebuff:
		case MemoryAction::Interruption:
		case MemoryAction::Opinion:
		case MemoryAction::Cohabitation:
		case MemoryAction::Friction:
		case MemoryAction::Upbringing:
		case MemoryAction::History:
		case MemoryAction::ContactShared:
		case MemoryAction::Invited:
		case MemoryAction::Flirt:
		case MemoryAction::Proposal:
		case MemoryAction::BreakUp:
		case MemoryAction::Cheating:
		case MemoryAction::Victory:
		case MemoryAction::Defeat:
		case MemoryAction::Theft:
			return {};
	}
	return {};
}

// returns who plays the role in the claim, skMemoryPersonaSentinel if unknown
static
auto impl_effect_persona(
	csim::MemoryClaim const & claim,
	csim::MemoryEffectRole const role
) -> csim::MemoryPersona
{
	// -- someone in it
	if (role != csim::MemoryEffectRole::Observer) {
		u32 const actor = static_cast<u32>(role);
		return (
			actor < claim.actorCount
			? claim.actors[actor]
			: csim::skMemoryPersonaSentinel
		);
	}

	// -- the believer, unless part of it
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		if (claim.actors[actor] == csim::skMemoryPersonaSelf) {
			return csim::skMemoryPersonaSentinel;
		}
	}
	return csim::skMemoryPersonaSelf;
}

// returns true if the role is among the actors that are news
static
auto impl_effect_news(
	csim::MemoryEffectRole const role,
	u8 const news
) -> bool
{
	if (role == csim::MemoryEffectRole::Observer) { return false; }
	return ((news >> static_cast<u32>(role)) & 1u) != 0u;
}

auto csim::memory_claim_apply(MemoryClaimApplyInfo const & applyInfo) -> void
{
	MemoryClaim const & claim = applyInfo.claim;
	bool const firsthand = applyInfo.source == skMemoryPersonaSelf;
	for (MemoryActionEffect const & effect : memory_action_effects(claim.action)) {
		// -- between people who are known
		bool const news = (
			impl_effect_news(effect.from, applyInfo.news)
			|| impl_effect_news(effect.to, applyInfo.news)
		);
		MemoryPersona const from = impl_effect_persona(claim, effect.from);
		MemoryPersona const to = impl_effect_persona(claim, effect.to);
		bool const known = (
			from != skMemoryPersonaSentinel && to != skMemoryPersonaSentinel
		);
		if (!news || !known) { continue; }

		// -- as much as it is believed
		i32 const believed = (
			effect.change * static_cast<i32>(applyInfo.confidence) / 100
		);
		bool const limited = !firsthand && from == skMemoryPersonaSelf;
		i32 const change = memory_tie_change_limit(
			applyInfo.ties.strength(from, to, effect.kind),
			believed,
			limited ? skMemoryTieHearsayMax : skMemoryTieStrengthMax
		);
		if (change == 0) { continue; }
		applyInfo.ties.change(
			from,
			to,
			effect.kind,
			MemoryTieReason {
				.action = claim.action,
				.change = static_cast<i8>(change),
				.source = applyInfo.source,
				.timestamp = applyInfo.timestamp,
			}
		);
	}
}

auto csim::memory_tie_change_limit(
	i32 const strength,
	i32 const change,
	i32 const limit
) -> i32
{
	if (change > 0) { return std::clamp(limit - strength, 0, change); }
	return std::clamp(-limit - strength, change, 0);
}
