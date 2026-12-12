#include <render/lore-text.hpp>

#include <sim/bond.hpp>

#include <format>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns how the stage reads after "and they", such as "got married"
[[nodiscard]]
static
auto impl_lore_courted_text(csim::RomanceStage const stage) -> std::string_view
{
	switch (stage) {
		case csim::RomanceStage::Flirting: return "flirted";
		case csim::RomanceStage::Dating: return "started dating";
		case csim::RomanceStage::Hookup: return "hooked up";
		case csim::RomanceStage::Steady: return "got together";
		case csim::RomanceStage::Married: return "got married";
		case csim::RomanceStage::Ex: return "split";
	}
	return "?";
}

// returns what was asked for, such as "to marry"
[[nodiscard]]
static
auto impl_lore_asked_text(csim::RomanceStage const stage) -> std::string_view
{
	switch (stage) {
		case csim::RomanceStage::Flirting: return "to flirt";
		case csim::RomanceStage::Dating: return "out";
		case csim::RomanceStage::Hookup: return "to hook up";
		case csim::RomanceStage::Steady: return "to be together";
		case csim::RomanceStage::Married: return "to marry";
		case csim::RomanceStage::Ex: return "?";
	}
	return "?";
}

// returns how many times, such as "twice"
[[nodiscard]]
static
auto impl_lore_times_text(u32 const count) -> std::string
{
	if (count == 1u) { return "once"; }
	if (count == 2u) { return "twice"; }
	return std::format("{} times", count);
}

// -----------------------------------------------------------------------------
// -- lore text
// -----------------------------------------------------------------------------

auto csim::render_lore_day_text(LoreDay const day) -> std::string
{
	// -- whole years and days into one, counting back before the start
	i64 const perYear = skLoreDaysPerYear;
	i64 const perMonth = static_cast<i64>(skCalendarDaysPerMonth);
	i64 year = day.value / perYear;
	i64 within = day.value % perYear;
	if (within < 0) {
		within += perYear;
		year -= 1;
	}
	return std::format(
		"Y{}{} M{} D{}",
		year >= 0 ? "+" : "",
		year,
		within / perMonth + 1,
		within % perMonth + 1
	);
}

auto csim::render_lore_entry_text(
	LoreEntry const & entry,
	RenderLoreName const & name
) -> std::string
{
	auto const who = [&](u32 const index) {
		return index < entry.actorCount ? name(entry.actors[index]) : "someone";
	};
	std::string const a = who(0u);
	std::string const b = who(1u);
	std::string const c = who(2u);
	switch (entry.kind) {
		case LoreKind::Parent: return std::format("{} is {}'s parent", a, b);
		case LoreKind::Siblings:
			return std::format("{} and {} are siblings", a, b);
		case LoreKind::Befriended:
			return std::format("{} and {} became friends", a, b);
		case LoreKind::FellOut: return std::format("{} and {} fell out", a, b);
		case LoreKind::Rivals:
			return std::format("{} and {} are enemies", a, b);
		case LoreKind::Flirted:
			return std::format("{} flirted with {}, who flirted back", a, b);
		case LoreKind::Courted:
			return std::format(
				"{} and {} {}",
				a,
				b,
				impl_lore_courted_text(entry.stage)
			);
		case LoreKind::Refused:
			return std::format(
				"{} asked {} {} and was turned down",
				a,
				b,
				impl_lore_asked_text(entry.stage)
			);
		case LoreKind::BrokeUp:
			return std::format(
				"{} left {} ({})",
				a,
				b,
				impl_lore_courted_text(entry.stage)
			);
		case LoreKind::Faded:
			return std::format("{} and {}'s flirting went nowhere", a, b);
		case LoreKind::Affair:
			return std::format(
				"{} started seeing {} behind {}'s back",
				a,
				b,
				c
			);
		case LoreKind::Suspected:
			return std::format("{} heard {} was seeing {}", a, b, c);
		case LoreKind::Accused:
			return std::format("{} accused {} of seeing {}", a, b, c);
		case LoreKind::Denied:
			return std::format("{} truthfully denied seeing {} to {}", b, c, a);
		case LoreKind::Lied:
			return std::format("{} lied to {} about seeing {}", b, a, c);
		case LoreKind::Admitted:
			return std::format(
				"{} admitted seeing {} to {}, and left",
				b,
				c,
				a
			);
		case LoreKind::Confessed:
			return std::format("{} confessed seeing {} to {}", b, c, a);
		case LoreKind::Forgave: return std::format("{} forgave {}", a, b);
	}
	return "?";
}

auto csim::render_lore_theme_text(LoreTheme const theme) -> std::string_view
{
	switch (theme) {
		case LoreTheme::Betrayed: return "betrayed";
		case LoreTheme::Deceived: return "deceived";
		case LoreTheme::Abandoned: return "abandoned";
		case LoreTheme::Rejected: return "rejected";
		case LoreTheme::Heartbreaker: return "heartbreaker";
		case LoreTheme::Unfaithful: return "unfaithful";
		case LoreTheme::Forgiving: return "forgiving";
		case LoreTheme::Devoted: return "devoted";
		case LoreTheme::Feuding: return "feuding";
		case LoreTheme::Befriending: return "befriending";
	}
	return "?";
}

auto csim::render_lore_summary_text(
	PersonId const person,
	LoreDay const now,
	RenderLoreName const & name
) -> std::string
{
	// -- counted from everything that happened to it
	u32 cheatedOn = 0u;
	u32 cheatedUnknown = 0u;
	u32 liedTo = 0u;
	u32 liedUnknown = 0u;
	u32 left = 0u;
	u32 leaving = 0u;
	u32 refused = 0u;
	u32 cheating = 0u;
	u32 friends = 0u;
	u32 fallouts = 0u;
	for (LoreEntry const & entry : lore_entries_of(person)) {
		bool const first = entry.actors[0] == person;
		bool const second = entry.actorCount > 1u && entry.actors[1] == person;
		bool const third = entry.actorCount > 2u && entry.actors[2] == person;
		switch (entry.kind) {
			case LoreKind::Affair:
				cheating += first ? 1u : 0u;
				cheatedOn += third ? 1u : 0u;
				cheatedUnknown += third && entry.secret ? 1u : 0u;
				break;
			case LoreKind::Lied:
				liedTo += first ? 1u : 0u;
				liedUnknown += first && entry.secret ? 1u : 0u;
				break;
			case LoreKind::BrokeUp:
				leaving += first ? 1u : 0u;
				left += second ? 1u : 0u;
				break;
			case LoreKind::Refused:
				refused += first ? 1u : 0u;
				break;
			case LoreKind::Befriended:
				friends += 1u;
				break;
			case LoreKind::FellOut:
				fallouts += 1u;
				break;
			default:
				break;
		}
	}

	// -- put together, most telling first
	std::vector<std::string> parts {};
	std::optional<PersonId> const partner = bond_partner(person);
	if (partner) {
		std::optional<Bond> const bond = (
			bond_find(person, *partner, BondKind::Romance)
		);
		LoreThemes const themes = lore_themes(person, now);
		f32 const years = themes.score(LoreTheme::Devoted).felt - 0.5f;
		bool const married = bond && bond->stage == RomanceStage::Married;
		parts.emplace_back(
			std::format(
				"{} {} for {:.0f} years",
				married ? "married to" : "with",
				name(*partner),
				std::max(years, 0.0f)
			)
		);
	}
	auto const counted = [&](
		u32 const count,
		u32 const unknown,
		std::string_view const what
	) {
		if (count == 0u) { return; }
		std::string part = (
			std::format("{} {}", what, impl_lore_times_text(count))
		);
		if (unknown > 0u) {
			part += std::format(
				" ({} without knowing)",
				impl_lore_times_text(unknown)
			);
		}
		parts.emplace_back(std::move(part));
	};
	counted(cheatedOn, cheatedUnknown, "cheated on");
	counted(liedTo, liedUnknown, "lied to");
	counted(cheating, 0u, "cheated");
	counted(left, 0u, "left");
	counted(leaving, 0u, "left someone");
	counted(refused, 0u, "turned down");
	counted(fallouts, 0u, "fell out with a friend");
	if (friends > 0u) {
		parts.emplace_back(std::format("{} friends made", friends));
	}
	if (parts.empty()) { return "nothing much has happened yet"; }
	std::string summary = parts[0];
	for (usize index = 1u; index < parts.size(); ++index) {
		summary += "; " + parts[index];
	}
	return summary;
}
