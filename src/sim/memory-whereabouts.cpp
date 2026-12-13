#include <sim/memory-whereabouts.hpp>

#include <algorithm>
#include <utility>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// longest between noticing someone twice for them to have stayed
static constexpr csim::CalendarDuration skImplWhereaboutsGap {
	45u
};

// time around being noticed that says where someone was
static constexpr csim::CalendarDuration skImplWhereaboutsAround = (
	csim::calendar_minutes(5u)
);

// time around a lie it covers as well
static constexpr csim::CalendarDuration skImplWhereaboutsLieAround = (
	csim::calendar_hours(1u)
);

// days whereabouts, things made up, and having asked something are remembered
static constexpr u64 skImplWhereaboutsDays = 2u;
static constexpr u64 skImplWhereaboutsLieDays = 6u;
static constexpr u64 skImplWhereaboutsAskedDays = 12u;

// most that is remembered
static constexpr usize skImplWhereaboutsSpottedMax = 256u;
static constexpr usize skImplWhereaboutsGlimpsesMax = 192u;

// how far back a glimpse looks for the same person to merge into, and the
//   longest gap that still counts as the same stay: faces are noted less often
//   than those who matter
static constexpr usize skImplWhereaboutsGlimpseRecent = 24u;
static constexpr csim::CalendarDuration skImplWhereaboutsGlimpseGap {
	150u
};
static constexpr usize skImplWhereaboutsAccountsMax = 64u;

// days something has to fit to be expected
static constexpr u32 skImplWhereaboutsRoutineLeast = 3u;

// days after which a routine that no longer fits is forgotten
static constexpr u64 skImplWhereaboutsRoutineDays = 18u;

static
auto impl_slice(auto const & vector)
{
	using Entry = typename std::remove_cvref_t<decltype(vector)>::value_type;
	if (vector.empty()) { return srat::slice<Entry const> {}; }
	return srat::slice<Entry const> { vector.data(), vector.size() };
}

// returns the time between the two, whichever comes first
static
auto impl_apart(
	csim::CalendarTimestamp const a,
	csim::CalendarTimestamp const b
) -> csim::CalendarDuration
{
	return a < b ? b - a : a - b;
}

static
auto impl_stay_covers(
	csim::MemoryStay const & stay,
	csim::CalendarTimestamp const at
) -> bool
{
	return (
		(stay.from <= at && at <= stay.to)
		|| impl_apart(stay.from, at) <= skImplWhereaboutsAround
		|| impl_apart(stay.to, at) <= skImplWhereaboutsAround
	);
}

static
auto impl_old(
	csim::CalendarTimestamp const at,
	csim::CalendarTimestamp const now,
	u64 const days
) -> bool
{
	return (
		csim::calendar_day_index(at) + days < csim::calendar_day_index(now)
	);
}

auto csim::memory_day_part(CalendarTimestamp const timestamp) -> u8
{
	u32 const hour = calendar_date(timestamp).hour;
	if (hour < 6u || hour >= 22u) { return 0u; }
	if (hour < 12u) { return 1u; }
	if (hour < 17u) { return 2u; }
	return 3u;
}

// -----------------------------------------------------------------------------
// -- where it was, and saw others
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::recordOwn(
	std::optional<WorldSite> const site,
	CalendarTimestamp const now
) -> void
{
	bool const same = (
		!implOwn.empty()
		&& implOwn.back().site == site
		&& now <= implOwn.back().to + skImplWhereaboutsGap
	);
	if (same) {
		implOwn.back().to = now;
		return;
	}
	implOwn.emplace_back(MemoryStay { .site = site, .from = now, .to = now });
}

auto csim::MemoryWhereabouts::own() const -> srat::slice<MemoryStay const>
{
	return impl_slice(implOwn);
}

auto csim::MemoryWhereabouts::ownAt(
	CalendarTimestamp const at
) const -> std::optional<MemoryStay>
{
	// -- somewhere in particular rather than in between
	std::optional<MemoryStay> outside {};
	for (MemoryStay const & stay : implOwn) {
		if (stay.from <= at && at <= stay.to) { return stay; }
		if (!impl_stay_covers(stay, at)) { continue; }
		if (stay.site) { return stay; }
		outside = stay;
	}
	return outside;
}

auto csim::MemoryWhereabouts::recordSpotted(
	MemoryPersona const persona,
	WorldSite const site,
	CalendarTimestamp const now
) -> void
{
	// -- still there, going by the last time
	auto const last = std::find_if(
		implSpotted.rbegin(),
		implSpotted.rend(),
		[&](MemorySpotted const & spotted) {
			return spotted.persona == persona;
		}
	);
	bool const same = (
		last != implSpotted.rend()
		&& last->stay.site == site
		&& now <= last->stay.to + skImplWhereaboutsGap
	);
	if (same) {
		last->stay.to = now;
		return;
	}

	// -- or somewhere new
	if (implSpotted.size() >= skImplWhereaboutsSpottedMax) {
		implSpotted.erase(implSpotted.begin());
	}
	implSpotted.emplace_back(
		MemorySpotted {
			.persona = persona,
			.stay = { .site = site, .from = now, .to = now },
		}
	);
}

auto csim::MemoryWhereabouts::recordGlimpse(
	MemoryPersona const persona,
	CharacterTraits const looks,
	WorldSite const site,
	CalendarTimestamp const now
) -> void
{
	// -- still there, going by the last few
	usize const recent = std::min(
		implGlimpses.size(),
		skImplWhereaboutsGlimpseRecent
	);
	for (usize back = 0u; back < recent; ++back) {
		MemoryGlimpse & glimpse = implGlimpses[implGlimpses.size() - 1u - back];
		bool const same = (
			glimpse.persona == persona
			&& glimpse.site == site
			&& now <= glimpse.to + skImplWhereaboutsGlimpseGap
		);
		if (!same) { continue; }
		glimpse.to = now;
		glimpse.looks.learn(looks);
		return;
	}

	// -- or someone new
	if (implGlimpses.size() >= skImplWhereaboutsGlimpsesMax) {
		implGlimpses.erase(implGlimpses.begin());
	}
	implGlimpses.emplace_back(
		MemoryGlimpse {
			.persona = persona,
			.looks = looks,
			.site = site,
			.from = now,
			.to = now,
		}
	);
}

auto csim::MemoryWhereabouts::glimpses(
) const -> srat::slice<MemoryGlimpse const>
{
	return impl_slice(implGlimpses);
}

auto csim::MemoryWhereabouts::spotted(
) const -> srat::slice<MemorySpotted const>
{
	return impl_slice(implSpotted);
}

auto csim::MemoryWhereabouts::spottedAt(
	MemoryPersona const persona,
	CalendarTimestamp const at
) const -> std::optional<WorldSite>
{
	for (MemorySpotted const & spotted : implSpotted) {
		if (spotted.persona != persona) { continue; }
		if (impl_stay_covers(spotted.stay, at)) { return spotted.stay.site; }
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- what it was told
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::recordAccount(
	MemoryAccount const & account
) -> void
{
	if (implAccounts.size() >= skImplWhereaboutsAccountsMax) {
		implAccounts.erase(implAccounts.begin());
	}
	implAccounts.emplace_back(account);
}

auto csim::MemoryWhereabouts::accounts(
) const -> srat::slice<MemoryAccount const>
{
	return impl_slice(implAccounts);
}

// -----------------------------------------------------------------------------
// -- routines
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::close() const -> srat::slice<MemoryPersona const>
{
	return impl_slice(implClose);
}

auto csim::MemoryWhereabouts::routines(
) const -> srat::slice<MemoryRoutine const>
{
	return impl_slice(implRoutines);
}

auto csim::MemoryWhereabouts::expectedAt(
	MemoryPersona const persona,
	CalendarTimestamp const at
) const -> std::optional<WorldSite>
{
	// -- days at each place around that time, the same weekday counting double
	u32 const weekday = calendar_date(at).weekday;
	u8 const part = memory_day_part(at);
	struct Place { WorldSite site; u32 days; };
	std::vector<Place> places {};
	u32 total = 0u;
	for (MemoryRoutine const & routine : implRoutines) {
		if (routine.persona != persona || routine.part != part) { continue; }
		u32 const days = routine.days * (routine.weekday == weekday ? 2u : 1u);
		total += days;
		auto const it = std::ranges::find(places, routine.site, &Place::site);
		if (it != places.end()) {
			it->days += days;
			continue;
		}
		places.emplace_back(Place { .site = routine.site, .days = days });
	}

	// -- mostly at one of them
	for (Place const & place : places) {
		bool const mostly = (
			place.days >= skImplWhereaboutsRoutineLeast
			&& place.days * 2u > total
		);
		if (mostly) { return place.site; }
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- secrets
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::recordSecret(
	MemorySecret const & secret
) -> void
{
	for (MemorySecret & other : implSecrets) {
		bool const more = (
			other.kind == secret.kind
			&& other.hiddenFrom == secret.hiddenFrom
			&& secret.from <= other.to
			&& other.from <= secret.to
		);
		if (!more) { continue; }
		other.from = std::min(other.from, secret.from);
		other.to = std::max(other.to, secret.to);
		return;
	}
	implSecrets.emplace_back(secret);
}

auto csim::MemoryWhereabouts::secrets(
) const -> srat::slice<MemorySecret const>
{
	return impl_slice(implSecrets);
}

auto csim::MemoryWhereabouts::secretAt(
	CalendarTimestamp const at,
	MemoryPersona const from
) const -> std::optional<MemorySecret>
{
	for (MemorySecret const & secret : implSecrets) {
		bool const hidden = (
			secret.hiddenFrom == skMemoryPersonaSentinel
			|| secret.hiddenFrom == from
		);
		if (hidden && secret.from <= at && at <= secret.to) { return secret; }
	}
	return std::nullopt;
}

auto csim::MemoryWhereabouts::recordLie(MemoryLie const & lie) -> void
{
	if (lieAt(lie.at)) { return; }
	implLies.emplace_back(lie);
}

auto csim::MemoryWhereabouts::lies() const -> srat::slice<MemoryLie const>
{
	return impl_slice(implLies);
}

auto csim::MemoryWhereabouts::lieAt(
	CalendarTimestamp const at
) const -> std::optional<MemoryLie>
{
	for (MemoryLie const & lie : implLies) {
		if (impl_apart(lie.at, at) <= skImplWhereaboutsLieAround) { return lie; }
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- questions
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::inquire(
	MemoryPersona const persona,
	CalendarTimestamp const at
) -> void
{
	for (MemoryInquiry const & inquiry : implInquiries) {
		bool const same = (
			inquiry.persona == persona
			&& impl_apart(inquiry.at, at) <= skImplWhereaboutsLieAround
		);
		if (same) { return; }
	}
	implInquiries.emplace_back(
		MemoryInquiry {
			.persona = persona,
			.at = at,
			.asked = false,
			.others = 0u,
		}
	);
}

auto csim::MemoryWhereabouts::inquiries(
) const -> srat::slice<MemoryInquiry const>
{
	return impl_slice(implInquiries);
}

auto csim::MemoryWhereabouts::inquiryClose(
	MemoryPersona const persona,
	CalendarTimestamp const at
) -> void
{
	// kept, so that it isn't wondered about again
	for (MemoryInquiry & inquiry : implInquiries) {
		bool const same = (
			inquiry.persona == persona
			&& impl_apart(inquiry.at, at) <= skImplWhereaboutsLieAround
		);
		if (!same) { continue; }
		inquiry.asked = true;
		inquiry.others = UINT8_MAX;
	}
}

auto csim::MemoryWhereabouts::recordAsked(MemoryAsked const & asked) -> void
{
	if (asked.topic == MemoryTopic::Whereabouts) {
		for (MemoryInquiry & inquiry : implInquiries) {
			if (inquiry.persona == asked.persona) { inquiry.asked = true; }
		}
	}
	for (MemoryAsked & other : implAsked) {
		bool const same = (
			other.persona == asked.persona && other.topic == asked.topic
		);
		if (!same) { continue; }
		other.timestamp = asked.timestamp;
		return;
	}
	implAsked.emplace_back(asked);
}

auto csim::MemoryWhereabouts::recordAskedAbout(
	MemoryPersona const about,
	CalendarTimestamp const at
) -> void
{
	for (MemoryInquiry & inquiry : implInquiries) {
		bool const same = inquiry.persona == about && inquiry.at == at;
		if (same && inquiry.others < UINT8_MAX) { inquiry.others += 1u; }
	}
}

auto csim::MemoryWhereabouts::askedAt(
	MemoryPersona const persona,
	MemoryTopic const topic
) const -> std::optional<CalendarTimestamp>
{
	for (MemoryAsked const & asked : implAsked) {
		if (asked.persona == persona && asked.topic == topic) {
			return asked.timestamp;
		}
	}
	return std::nullopt;
}

auto csim::MemoryWhereabouts::recordCaught(MemoryPersona const liar) -> void
{
	if (std::ranges::contains(implCaught, liar)) { return; }
	implCaught.emplace_back(liar);
}

auto csim::MemoryWhereabouts::recordCultist(
	MemoryPersona const cultist
) -> void
{
	if (std::ranges::contains(implCultists, cultist)) { return; }
	implCultists.emplace_back(cultist);
}

auto csim::MemoryWhereabouts::cultistsTake() -> std::vector<MemoryPersona>
{
	return std::exchange(implCultists, {});
}

auto csim::MemoryWhereabouts::pin(
	std::optional<MemoryPersona> const persona
) -> void
{
	implPinned = persona;
}

auto csim::MemoryWhereabouts::caughtTake() -> std::vector<MemoryPersona>
{
	return std::exchange(implCaught, {});
}

// -----------------------------------------------------------------------------
// -- upkeep
// -----------------------------------------------------------------------------

auto csim::MemoryWhereabouts::consolidate(
	CalendarTimestamp const now,
	std::vector<MemoryPersona> const & close
) -> void
{
	// -- what those closest did, whether seen or told
	implClose = close;
	bool const pins = implPinned && !std::ranges::contains(close, *implPinned);
	if (pins) {
		implClose.insert(implClose.begin(), *implPinned);
		if (implClose.size() > skMemoryCloseMax) { implClose.pop_back(); }
	}
	auto const learn = [&](
		MemoryPersona const persona,
		WorldSite const site,
		CalendarTimestamp const at
	) {
		if (!std::ranges::contains(implClose, persona)) { return; }
		u8 const weekday = static_cast<u8>(calendar_date(at).weekday);
		u8 const part = memory_day_part(at);
		u64 const day = calendar_day_index(at);
		for (MemoryRoutine & routine : implRoutines) {
			bool const same = (
				routine.persona == persona
				&& routine.weekday == weekday
				&& routine.part == part
				&& routine.site == site
			);
			if (!same) { continue; }
			if (routine.lastDay < day) {
				routine.days += 1u;
				routine.lastDay = day;
			}
			return;
		}
		implRoutines.emplace_back(
			MemoryRoutine {
				.persona = persona,
				.weekday = weekday,
				.part = part,
				.site = site,
				.days = 1u,
				.lastDay = day,
			}
		);
	};
	for (MemorySpotted const & spotted : implSpotted) {
		learn(spotted.persona, *spotted.stay.site, spotted.stay.from);
	}
	for (MemoryAccount const & account : implAccounts) {
		learn(account.persona, account.site, account.at);
	}
	std::erase_if(
		implRoutines,
		[&](MemoryRoutine const & routine) {
			return (
				!std::ranges::contains(implClose, routine.persona)
				|| routine.lastDay + skImplWhereaboutsRoutineDays
					< calendar_day_index(now)
			);
		}
	);

	// -- forget
	std::erase_if(
		implOwn,
		[now](MemoryStay const & stay) {
			return impl_old(stay.to, now, skImplWhereaboutsDays);
		}
	);
	std::erase_if(
		implSpotted,
		[now](MemorySpotted const & spotted) {
			return impl_old(spotted.stay.to, now, skImplWhereaboutsDays);
		}
	);
	std::erase_if(
		implGlimpses,
		[now](MemoryGlimpse const & glimpse) {
			return impl_old(glimpse.to, now, skImplWhereaboutsDays);
		}
	);
	std::erase_if(
		implAccounts,
		[now](MemoryAccount const & account) {
			return impl_old(account.heard, now, skImplWhereaboutsDays);
		}
	);
	std::erase_if(
		implInquiries,
		[now](MemoryInquiry const & inquiry) {
			return impl_old(inquiry.at, now, skImplWhereaboutsDays);
		}
	);
	std::erase_if(
		implSecrets,
		[now](MemorySecret const & secret) {
			return impl_old(secret.to, now, skImplWhereaboutsLieDays);
		}
	);
	std::erase_if(
		implLies,
		[now](MemoryLie const & lie) {
			return impl_old(lie.at, now, skImplWhereaboutsLieDays);
		}
	);
	std::erase_if(
		implAsked,
		[now](MemoryAsked const & asked) {
			return impl_old(asked.timestamp, now, skImplWhereaboutsAskedDays);
		}
	);
}

auto csim::MemoryWhereabouts::forget(MemoryPersona const persona) -> void
{
	auto const about = [persona](auto const & entry) {
		return entry.persona == persona;
	};
	std::erase_if(implSpotted, about);
	// -- the face stays, but not who it was
	for (MemoryGlimpse & glimpse : implGlimpses) {
		if (glimpse.persona == persona) {
			glimpse.persona = skMemoryPersonaSentinel;
		}
	}
	std::erase_if(implAccounts, about);
	std::erase_if(
		implAccounts,
		[persona](MemoryAccount const & account) {
			return account.teller == persona;
		}
	);
	std::erase_if(implRoutines, about);
	std::erase_if(implInquiries, about);
	std::erase_if(implAsked, about);
	std::erase(implClose, persona);
	std::erase(implCaught, persona);
	std::erase(implCultists, persona);
	if (implPinned == persona) { implPinned.reset(); }
	std::erase_if(
		implSecrets,
		[persona](MemorySecret const & secret) {
			return secret.hiddenFrom == persona;
		}
	);
}

auto csim::MemoryWhereabouts::replace(
	MemoryPersona const from,
	MemoryPersona const into
) -> void
{
	auto const rename = [&](MemoryPersona & persona) {
		if (persona == from) { persona = into; }
	};
	for (MemorySpotted & entry : implSpotted) { rename(entry.persona); }
	for (MemoryGlimpse & entry : implGlimpses) { rename(entry.persona); }
	for (MemoryAccount & entry : implAccounts) {
		rename(entry.persona);
		rename(entry.teller);
	}
	for (MemoryRoutine & entry : implRoutines) { rename(entry.persona); }
	for (MemorySecret & entry : implSecrets) { rename(entry.hiddenFrom); }
	for (MemoryInquiry & entry : implInquiries) { rename(entry.persona); }
	for (MemoryAsked & entry : implAsked) { rename(entry.persona); }

	// -- only once each
	auto const once = [&](std::vector<MemoryPersona> & personas) {
		if (std::ranges::contains(personas, into)) {
			std::erase(personas, from);
			return;
		}
		for (MemoryPersona & persona : personas) { rename(persona); }
	};
	once(implClose);
	once(implCaught);
	once(implCultists);
	if (implPinned == from) { implPinned = into; }
}
