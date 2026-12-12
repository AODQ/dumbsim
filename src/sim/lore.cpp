#include <sim/lore.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplLore {
	// in the order they happened
	std::vector<csim::LoreEntry> entries;
	i64 offset { 0 };
};

static
auto impl_lore() -> ImplLore &
{
	static ImplLore sLore {};
	return sLore;
}

// years after which something counts for half as much
static constexpr f32 skImplLoreHalfYears = 3.0f;

// returns how much something that long ago still counts
[[nodiscard]]
static
auto impl_lore_weight(csim::LoreDay const day, csim::LoreDay const now) -> f32
{
	f32 const years = std::max(
		0.0f,
		static_cast<f32>(now.value - day.value)
			/ static_cast<f32>(csim::skLoreDaysPerYear)
	);
	return 1.0f / (1.0f + years / skImplLoreHalfYears);
}

// lets a confession or admission bring to light the affair, and any lie told
//   about it before
static
auto impl_lore_reveal(csim::LoreEntry const & entry) -> void
{
	using Kind = csim::LoreKind;
	bool const owned = (
		entry.kind == Kind::Admitted || entry.kind == Kind::Confessed
	);
	if (!owned) { return; }
	csim::PersonId const cheated = entry.actors[0];
	csim::PersonId const cheat = entry.actors[1];
	csim::PersonId const lover = entry.actors[2];
	for (csim::LoreEntry & earlier : impl_lore().entries) {
		bool const affair = (
			earlier.kind == Kind::Affair
			&& earlier.actors[0] == cheat
			&& earlier.actors[1] == lover
			&& earlier.actors[2] == cheated
		);
		bool const lie = (
			earlier.kind == Kind::Lied
			&& earlier.actors[0] == cheated
			&& earlier.actors[1] == cheat
			&& earlier.actors[2] == lover
		);
		if (affair || lie) { earlier.secret = false; }
	}
}

// -----------------------------------------------------------------------------
// -- lore day
// -----------------------------------------------------------------------------

auto csim::lore_clock_offset_set(i64 const days) -> void
{
	impl_lore().offset = days;
}

auto csim::lore_clock_offset() -> i64
{
	return impl_lore().offset;
}

auto csim::lore_day(CalendarTimestamp const timestamp) -> LoreDay
{
	return LoreDay {
		static_cast<i64>(calendar_day_index(timestamp)) + impl_lore().offset,
	};
}

// -----------------------------------------------------------------------------
// -- lore entry
// -----------------------------------------------------------------------------

auto csim::lore_record(LoreRecordInfo const & recordInfo) -> void
{
	u8 count = 0u;
	for (PersonId const actor : recordInfo.actors) {
		if (actor == skPersonIdSentinel) { break; }
		count += 1u;
	}
	LoreEntry const entry {
		.day = lore_day(recordInfo.timestamp),
		.kind = recordInfo.kind,
		.actorCount = count,
		.actors = recordInfo.actors,
		.stage = recordInfo.stage,
		.secret = recordInfo.secret,
		.seeded = recordInfo.seeded,
	};
	impl_lore_reveal(entry);

	// -- in order, though history may be told after the fact
	std::vector<LoreEntry> & entries = impl_lore().entries;
	auto const it = std::ranges::upper_bound(
		entries,
		entry.day,
		{},
		&LoreEntry::day
	);
	entries.insert(it, entry);
}

auto csim::lore_entries() -> srat::slice<LoreEntry const>
{
	std::vector<LoreEntry> const & entries = impl_lore().entries;
	if (entries.empty()) { return {}; }
	return { entries.data(), entries.size() };
}

auto csim::lore_entries_of(PersonId const person) -> std::vector<LoreEntry>
{
	std::vector<LoreEntry> of {};
	for (LoreEntry const & entry : impl_lore().entries) {
		if (lore_entry_involves(entry, person)) { of.emplace_back(entry); }
	}
	return of;
}

auto csim::lore_entry_involves(
	LoreEntry const & entry,
	PersonId const person
) -> bool
{
	for (u32 index = 0u; index < entry.actorCount; ++index) {
		if (entry.actors[index] == person) { return true; }
	}
	return false;
}

auto csim::lore_kind_romantic(LoreKind const kind) -> bool
{
	switch (kind) {
		case LoreKind::Parent:
		case LoreKind::Siblings:
		case LoreKind::Befriended:
		case LoreKind::FellOut:
		case LoreKind::Rivals:
			return false;
		case LoreKind::Flirted:
		case LoreKind::Courted:
		case LoreKind::Refused:
		case LoreKind::BrokeUp:
		case LoreKind::Faded:
		case LoreKind::Affair:
		case LoreKind::Suspected:
		case LoreKind::Accused:
		case LoreKind::Denied:
		case LoreKind::Lied:
		case LoreKind::Admitted:
		case LoreKind::Confessed:
		case LoreKind::Forgave:
			return true;
	}
	return true;
}

auto csim::lore_clear() -> void
{
	impl_lore().entries.clear();
	impl_lore().offset = 0;
}

// -----------------------------------------------------------------------------
// -- lore theme
// -----------------------------------------------------------------------------

auto csim::lore_theme_troubled(LoreTheme const theme) -> bool
{
	switch (theme) {
		case LoreTheme::Betrayed:
		case LoreTheme::Deceived:
		case LoreTheme::Abandoned:
		case LoreTheme::Rejected:
		case LoreTheme::Unfaithful:
		case LoreTheme::Feuding:
			return true;
		case LoreTheme::Heartbreaker:
		case LoreTheme::Forgiving:
		case LoreTheme::Devoted:
		case LoreTheme::Befriending:
			return false;
	}
	return false;
}

// how much each kind of thing weighs in its theme
static constexpr f32 skImplLoreBetrayed = 3.0f;
static constexpr f32 skImplLoreDeceived = 2.0f;
static constexpr f32 skImplLoreAbandoned = 1.0f;
static constexpr f32 skImplLoreRejected = 0.5f;
static constexpr f32 skImplLoreHeartbreaker = 1.0f;
static constexpr f32 skImplLoreUnfaithful = 3.0f;
static constexpr f32 skImplLoreForgiving = 2.0f;
static constexpr f32 skImplLoreFellOut = 1.0f;
static constexpr f32 skImplLoreRivals = 2.0f;
static constexpr f32 skImplLoreBefriended = 1.0f;

auto csim::lore_themes(PersonId const person, LoreDay const now) -> LoreThemes
{
	LoreThemes themes {};
	auto const add = [&](
		LoreTheme const theme,
		f32 const amount,
		bool const hidden
	) {
		LoreThemeScore & score = themes.scores[static_cast<u32>(theme)];
		(hidden ? score.hidden : score.felt) += amount;
	};

	// -- everything that happened to it
	for (LoreEntry const & entry : impl_lore().entries) {
		if (!lore_entry_involves(entry, person)) { continue; }
		f32 const weight = impl_lore_weight(entry.day, now);
		bool const first = entry.actors[0] == person;
		bool const second = entry.actorCount > 1u && entry.actors[1] == person;
		bool const third = entry.actorCount > 2u && entry.actors[2] == person;
		auto const serious = static_cast<f32>(
			std::max(romance_stage_rank(entry.stage), 0) + 1
		);
		switch (entry.kind) {
			case LoreKind::Affair:
				if (first) {
					add(
						LoreTheme::Unfaithful,
						skImplLoreUnfaithful * weight,
						false
					);
				}
				if (third) {
					add(
						LoreTheme::Betrayed,
						skImplLoreBetrayed * weight,
						entry.secret
					);
				}
				break;
			case LoreKind::Lied:
				if (first) {
					add(
						LoreTheme::Deceived,
						skImplLoreDeceived * weight,
						entry.secret
					);
				}
				break;
			case LoreKind::BrokeUp:
				if (first) {
					add(
						LoreTheme::Heartbreaker,
						skImplLoreHeartbreaker * weight,
						false
					);
				}
				if (second) {
					add(
						LoreTheme::Abandoned,
						skImplLoreAbandoned * serious * weight,
						false
					);
				}
				break;
			case LoreKind::Refused:
				if (first) {
					add(
						LoreTheme::Rejected,
						skImplLoreRejected * serious * weight,
						false
					);
				}
				break;
			case LoreKind::Forgave:
				if (first) {
					add(
						LoreTheme::Forgiving,
						skImplLoreForgiving * weight,
						false
					);
				}
				break;
			case LoreKind::FellOut:
				add(LoreTheme::Feuding, skImplLoreFellOut * weight, false);
				break;
			case LoreKind::Rivals:
				add(LoreTheme::Feuding, skImplLoreRivals * weight, false);
				break;
			case LoreKind::Befriended:
				add(
					LoreTheme::Befriending,
					skImplLoreBefriended * weight,
					false
				);
				break;
			case LoreKind::Parent:
			case LoreKind::Siblings:
			case LoreKind::Flirted:
			case LoreKind::Courted:
			case LoreKind::Faded:
			case LoreKind::Suspected:
			case LoreKind::Accused:
			case LoreKind::Denied:
			case LoreKind::Admitted:
			case LoreKind::Confessed:
				break;
		}
	}

	// -- and the years with whoever it is with, since it got serious
	std::optional<PersonId> const partner = bond_partner(person);
	if (partner) {
		std::optional<LoreDay> since {};
		for (LoreEntry const & entry : impl_lore().entries) {
			bool const ours = (
				entry.kind == LoreKind::Courted
				&& romance_stage_committed(entry.stage)
				&& lore_entry_involves(entry, person)
				&& lore_entry_involves(entry, *partner)
			);
			if (ours) {
				since = entry.day;
				break;
			}
		}
		if (since) {
			f32 const years = static_cast<f32>(now.value - since->value)
				/ static_cast<f32>(skLoreDaysPerYear);
			add(LoreTheme::Devoted, std::max(years, 0.0f) + 0.5f, false);
		}
	}

	// -- all the hurt and wrongdoing in it
	for (u32 index = 0u; index < skLoreThemeCount; ++index) {
		if (!lore_theme_troubled(static_cast<LoreTheme>(index))) { continue; }
		themes.turmoil += themes.scores[index].felt;
		themes.turmoilHidden += themes.scores[index].hidden;
	}
	return themes;
}
