#include <app/stats.hpp>

#include <core/core-enum.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-burglary.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-delivery.hpp>
#include <sim/character-demeanour.hpp>
#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-police.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-transit.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/crime.hpp>
#include <sim/delivery.hpp>
#include <sim/door.hpp>
#include <sim/computer.hpp>
#include <sim/footage.hpp>
#include <sim/household.hpp>
#include <sim/memory-event.hpp>
#include <sim/parcel.hpp>
#include <sim/police.hpp>
#include <sim/speech.hpp>
#include <sim/traffic.hpp>
#include <sim/transit.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>

#include <admin/admin.hpp>
#include <police/police.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// samples in a day, so that the same hour of earlier days can be found
static constexpr usize skImplStatsDay = (
	csim::skCalendarTicksPerDay / csim::skStatsInterval
);

// earlier days compared against, and how many of them it takes
static constexpr usize skImplStatsDaysCompared = 6u;
static constexpr usize skImplStatsDaysNeeded = 2u;

// samples a walker may stand still for before counting as stuck, an hour
static constexpr u32 skImplStatsStuckSamples = 6u;

// people listed for a number at the most
static constexpr usize skImplStatsListedMost = 200u;

static constexpr f32 skImplStatsNone = std::numeric_limits<f32>::quiet_NaN();

// what a number should be within, during some hours of the day
struct ImplStatsRange {
	f32 low;
	f32 high;
	u32 fromHour { 0u };
	u32 toHour { 24u };
};

struct ImplStatsMetric {
	std::string category;
	std::string name;
	std::string unit;
	csim::StatKind kind;
	std::optional<ImplStatsRange> expected;
	// one per sample in a ring shared by every number, none where it wasn't
	//   taken, and for a spread its lowest and highest too
	std::vector<f32> values;
	std::vector<f32> lows;
	std::vector<f32> highs;
	// the total a counter was at when last taken
	std::optional<f64> total;
	// who counts towards it, or each value of a spread with whose it is
	std::vector<entt::entity> members;
	std::vector<std::pair<f32, entt::entity>> spread;
	f32 largest;
	// why it looks wrong, if it does, and how wrong
	std::string flag;
	f32 score;
};

// where someone walking stood, and for how many samples
struct ImplStatsStill {
	csim::ZonePosition position;
	u32 samples;
};

struct ImplStats {
	std::vector<ImplStatsMetric> metrics;
	// by category and name
	std::unordered_map<std::string, usize> index;
	// next slot of the ring, and how many were taken
	usize head;
	usize taken;
	std::optional<csim::CalendarTimestamp> last;
	std::unordered_map<u32, ImplStatsStill> still;
};

static
auto impl_stats() -> ImplStats &
{
	static ImplStats sStats {};
	return sStats;
}

// the slot so many samples before the newest
static
auto impl_stats_slot(usize const back) -> usize
{
	ImplStats const & stats = impl_stats();
	return (stats.head + csim::skStatsHistory - 1u - back) % csim::skStatsHistory;
}

// how a number is recorded, besides its value
struct ImplStatsOptions {
	std::string_view unit {};
	std::optional<ImplStatsRange> expected {};
	std::vector<entt::entity> members {};
};

// returns the number, made the first time it is recorded
static
auto impl_stats_metric(
	std::string_view const category,
	std::string_view const name,
	csim::StatKind const kind,
	ImplStatsOptions & options
) -> ImplStatsMetric &
{
	ImplStats & stats = impl_stats();
	std::string const key = std::format("{}/{}", category, name);
	auto const found = stats.index.find(key);
	if (found != stats.index.end()) {
		ImplStatsMetric & metric = stats.metrics[found->second];
		metric.members = std::move(options.members);
		return metric;
	}
	stats.index.emplace(key, stats.metrics.size());
	return stats.metrics.emplace_back(
		ImplStatsMetric {
			.category = std::string { category },
			.name = std::string { name },
			.unit = std::string { options.unit },
			.kind = kind,
			.expected = options.expected,
			.values = std::vector<f32>(csim::skStatsHistory, skImplStatsNone),
			.lows = std::vector<f32>(csim::skStatsHistory, skImplStatsNone),
			.highs = std::vector<f32>(csim::skStatsHistory, skImplStatsNone),
			.total = std::nullopt,
			.members = std::move(options.members),
			.spread = {},
			.largest = 0.0f,
			.flag = {},
			.score = 0.0f,
		}
	);
}

// records the value of a number at the newest slot
static
auto impl_stats_put(ImplStatsMetric & metric, f32 const value) -> void
{
	usize const slot = impl_stats_slot(0u);
	metric.values[slot] = value;
	if (std::isfinite(value)) { metric.largest = std::max(metric.largest, value); }
}

// records numbers as a sample is taken
struct ImplStatsRecorder {
	// ticks since the sample before
	u64 ticks;

	auto gauge(
		std::string_view const category,
		std::string_view const name,
		f32 const value,
		ImplStatsOptions options = {}
	) -> void
	{
		ImplStatsMetric & metric = impl_stats_metric(
			category, name, csim::StatKind::Gauge, options
		);
		impl_stats_put(metric, value);
	}

	// how much a running total rose, per hour
	auto counter(
		std::string_view const category,
		std::string_view const name,
		f64 const total,
		ImplStatsOptions options = {}
	) -> void
	{
		if (options.unit.empty()) { options.unit = "per hour"; }
		ImplStatsMetric & metric = impl_stats_metric(
			category, name, csim::StatKind::Counter, options
		);
		f32 rate = skImplStatsNone;
		if (metric.total && ticks > 0u && total >= *metric.total) {
			f64 const hour = static_cast<f64>(csim::calendar_hours(1u).ticks);
			rate = static_cast<f32>(
				(total - *metric.total) * hour / static_cast<f64>(ticks)
			);
		}
		metric.total = total;
		impl_stats_put(metric, rate);
	}

	// a value for each of many, kept as their middle, lowest and highest
	auto spread(
		std::string_view const category,
		std::string_view const name,
		std::vector<std::pair<f32, entt::entity>> values,
		ImplStatsOptions options = {}
	) -> void
	{
		ImplStatsMetric & metric = impl_stats_metric(
			category, name, csim::StatKind::Spread, options
		);
		std::ranges::sort(values);
		usize const slot = impl_stats_slot(0u);
		if (values.empty()) {
			impl_stats_put(metric, skImplStatsNone);
		} else {
			impl_stats_put(metric, values[values.size() / 2u].first);
			metric.lows[slot] = values.front().first;
			metric.highs[slot] = values.back().first;
			metric.largest = std::max(metric.largest, values.back().first);
		}
		metric.spread = std::move(values);
	}
};

// calls the function with every value of the enum, in order
template <typename Enum, typename Fn>
static
auto impl_stats_each(Fn const & fn) -> void
{
	for (u32 value = 0u; value < csim::skEnumNameMaxValue; ++value) {
		Enum const each = static_cast<Enum>(value);
		if (csim::enum_name(each).empty()) { return; }
		fn(each);
	}
}

// -----------------------------------------------------------------------------
// -- flags
// -----------------------------------------------------------------------------

// flags the number if it is outside what it should be, far from what it is
//   at this hour on other days, or no longer changing when it used to
static
auto impl_stats_flag(ImplStatsMetric & metric, u32 const hour) -> void
{
	metric.flag.clear();
	metric.score = 0.0f;
	f32 const now = metric.values[impl_stats_slot(0u)];
	if (!std::isfinite(now)) { return; }

	// -- outside what it should be
	if (metric.expected) {
		ImplStatsRange const & range = *metric.expected;
		bool const during = hour >= range.fromHour && hour < range.toHour;
		bool const outside = now < range.low || now > range.high;
		if (during && outside) {
			f32 const width = std::max(range.high - range.low, 1.0f);
			f32 const away = now < range.low ? range.low - now : now - range.high;
			metric.flag = std::format(
				"outside {:.4g} to {:.4g}",
				range.low,
				range.high
			);
			metric.score = 5.0f + 10.0f * away / width;
			return;
		}
	}

	// -- far from the same hour of earlier days
	ImplStats const & stats = impl_stats();
	std::vector<f32> earlier {};
	for (usize day = 1u; day <= skImplStatsDaysCompared; ++day) {
		usize const back = day * skImplStatsDay;
		if (back >= stats.taken) { break; }
		f32 const then = metric.values[impl_stats_slot(back)];
		if (std::isfinite(then)) { earlier.emplace_back(then); }
	}
	if (earlier.size() >= skImplStatsDaysNeeded) {
		f32 sum = 0.0f;
		for (f32 const then : earlier) { sum += then; }
		f32 const mean = sum / static_cast<f32>(earlier.size());
		f32 squares = 0.0f;
		for (f32 const then : earlier) { squares += (then - mean) * (then - mean); }
		f32 const deviation = std::sqrt(squares / static_cast<f32>(earlier.size()));
		f32 const tolerance = std::max(
			{ 3.0f * deviation, 0.35f * std::abs(mean), 2.0f }
		);
		f32 const away = std::abs(now - mean);
		if (away > tolerance) {
			metric.flag = std::format(
				"usually {:.4g} (\xc2\xb1{:.3g}) at this hour",
				mean,
				deviation
			);
			metric.score = away / std::max(deviation, 0.1f * std::abs(mean) + 0.5f);
			return;
		}
	}

	// -- not moving for a day, when it did the day before
	if (stats.taken < 2u * skImplStatsDay) { return; }
	auto const steady = [&](usize const from) {
		f32 const first = metric.values[impl_stats_slot(from)];
		for (usize back = from; back < from + skImplStatsDay; ++back) {
			f32 const then = metric.values[impl_stats_slot(back)];
			bool const same = (
				then == first || (!std::isfinite(then) && !std::isfinite(first))
			);
			if (!same) { return false; }
		}
		return true;
	};
	// nothing happening is often right, but a number frozen above it rarely is
	if (now != 0.0f && steady(0u) && !steady(skImplStatsDay)) {
		metric.flag = std::format("stuck at {:.4g} for a day", now);
		metric.score = 4.0f;
	}
}

// -----------------------------------------------------------------------------
// -- sampling
// -----------------------------------------------------------------------------

// how many characters, and what they are doing and where
static
auto impl_stats_people(
	ImplStatsRecorder & record,
	entt::registry const & registry,
	csim::CalendarTimestamp const now
) -> void
{
	// -- everyone, once
	std::unordered_map<u8, std::vector<entt::entity>> activities {};
	std::unordered_map<u8, std::vector<entt::entity>> purposes {};
	std::vector<entt::entity> talking {};
	std::vector<entt::entity> riding {};
	std::vector<entt::entity> driven {};
	std::vector<entt::entity> outdoors {};
	std::vector<entt::entity> home {};
	std::vector<entt::entity> walking {};
	// crawling along in a line, and those who ever went round one
	std::vector<entt::entity> queued {};
	std::vector<entt::entity> rerouted {};
	u64 reroutes = 0u;
	std::vector<entt::entity> stuck {};
	std::vector<entt::entity> waiting {};
	std::vector<entt::entity> drunk {};
	std::vector<entt::entity> nothingPlanned {};
	std::vector<std::pair<f32, entt::entity>> happiness {};
	std::vector<std::pair<f32, entt::entity>> company {};
	std::vector<std::pair<f32, entt::entity>> intoxication {};
	std::vector<std::pair<f32, entt::entity>> inclination {};
	std::vector<std::pair<f32, entt::entity>> ties {};
	std::vector<std::pair<f32, entt::entity>> pathLength {};
	std::unordered_map<u32, ImplStatsStill> still {};
	ImplStats & stats = impl_stats();
	auto const view = registry.view<
		csim::CharacterComponentPosition const,
		csim::CharacterComponentActivity const
	>();
	usize people = 0u;
	for (auto const [character, position, activity] : view.each()) {
		people += 1u;
		activities[static_cast<u8>(activity.kind)].emplace_back(character);
		csim::ZonePosition const at = position.value;

		// -- where
		bool const inTram = csim::transit_vehicle_of_zone(at.zone).has_value();
		bool const inVehicle = csim::vehicle_of_zone(at.zone).has_value();
		if (inTram) { riding.emplace_back(character); }
		if (inVehicle && !inTram) { driven.emplace_back(character); }
		std::optional<csim::WorldSite> const site = csim::world_site_at(at);
		if (!site && !inVehicle) { outdoors.emplace_back(character); }
		auto const * const household = (
			registry.try_get<csim::CharacterComponentHousehold>(character)
		);
		if (household && site && *site == csim::household_home(household->household)) {
			home.emplace_back(character);
		}

		// -- walking, or stuck where it stands though it should walk on
		auto const * const path = (
			registry.try_get<csim::CharacterComponentPath>(character)
		);
		bool const onTheWay = path && path->cursor < path->steps.size();
		auto const * const movement = (
			registry.try_get<csim::CharacterComponentMovement>(character)
		);
		if (movement && movement->queuedTicks > 0u) {
			queued.emplace_back(character);
		}
		if (movement && movement->reroutesTotal > 0u) {
			rerouted.emplace_back(character);
			reroutes += movement->reroutesTotal;
		}
		if (onTheWay) {
			walking.emplace_back(character);
			pathLength.emplace_back(
				static_cast<f32>(path->steps.size() - path->cursor),
				character
			);
			u32 const id = entt::to_integral(character);
			auto const before = stats.still.find(id);
			u32 samples = 1u;
			if (before != stats.still.end() && before->second.position == at) {
				samples = before->second.samples + 1u;
			}
			still[id] = ImplStatsStill { .position = at, .samples = samples };
			if (samples >= skImplStatsStuckSamples) { stuck.emplace_back(character); }
		}
		auto const * const transit = (
			registry.try_get<csim::CharacterComponentTransit>(character)
		);
		if (transit && transit->waitingSince) { waiting.emplace_back(character); }

		// -- talking, drinking, planning
		auto const * const conversation = (
			registry.try_get<csim::CharacterComponentConversation>(character)
		);
		if (conversation && conversation->conversation.id != 0u) {
			talking.emplace_back(character);
		}
		auto const * const drink = (
			registry.try_get<csim::CharacterComponentIntoxication>(character)
		);
		if (drink) {
			intoxication.emplace_back(static_cast<f32>(drink->level) / 10.0f, character);
			if (drink->level >= 500u) { drunk.emplace_back(character); }
		}
		auto const * const agenda = (
			registry.try_get<csim::CharacterComponentAgenda>(character)
		);
		if (agenda) {
			std::optional<csim::CharacterAgendaEntry> const entry = (
				agenda->agendaAtTimestamp(now)
			);
			if (entry) {
				purposes[static_cast<u8>(entry->purpose)].emplace_back(character);
			} else {
				nothingPlanned.emplace_back(character);
			}
		}

		// -- how they feel, and how many they know
		auto const * const mood = (
			registry.try_get<csim::CharacterComponentMood>(character)
		);
		if (mood) {
			f32 const most = static_cast<f32>(csim::skCharacterMoodMax) / 100.0f;
			happiness.emplace_back(static_cast<f32>(mood->happiness) / most, character);
			company.emplace_back(static_cast<f32>(mood->company) / most, character);
		}
		if (registry.all_of<csim::CharacterComponentBurglar>(character)) {
			inclination.emplace_back(
				static_cast<f32>(csim::character_inclination(registry, character)),
				character
			);
		}
		auto const * const memory = (
			registry.try_get<csim::CharacterComponentMemory>(character)
		);
		if (memory) {
			ties.emplace_back(
				static_cast<f32>(memory->ties().ties().size()),
				character
			);
		}
	}
	stats.still = std::move(still);

	// -- counts
	f32 const total = static_cast<f32>(people);
	auto const share = [&](std::vector<entt::entity> const & of) {
		return total > 0.0f ? 100.0f * static_cast<f32>(of.size()) / total : 0.0f;
	};
	record.gauge("people", "characters", total);

	// -- homes, some standing empty when the population is below full
	std::vector<csim::WorldSite> lived {};
	for (csim::Household const household : csim::households()) {
		lived.emplace_back(csim::household_home(household));
	}
	std::ranges::sort(lived);
	usize homes = 0u;
	usize empty = 0u;
	for (csim::WorldSite const site : csim::world_sites()) {
		if (csim::world_site_kind(site) != csim::WorldSiteKind::Home) {
			continue;
		}
		homes += 1u;
		empty += std::ranges::binary_search(lived, site) ? 0u : 1u;
	}
	record.gauge("people", "households", static_cast<f32>(lived.size()));
	f32 const emptyShare = (
		homes > 0u
		? 100.0f * static_cast<f32>(empty) / static_cast<f32>(homes)
		: 0.0f
	);
	record.gauge("people", "empty homes", emptyShare, { .unit = "%" });
	record.gauge(
		"people", "asleep", share(activities[static_cast<u8>(csim::CharacterActivityKind::Sleeping)]),
		{
			.unit = "%",
			.expected = ImplStatsRange { .low = 50.0f, .high = 100.0f, .fromHour = 1u, .toHour = 5u },
			.members = activities[static_cast<u8>(csim::CharacterActivityKind::Sleeping)],
		}
	);
	impl_stats_each<csim::CharacterActivityKind>(
		[&](csim::CharacterActivityKind const kind) {
			std::vector<entt::entity> & of = activities[static_cast<u8>(kind)];
			record.gauge(
				"activity",
				csim::enum_name(kind),
				static_cast<f32>(of.size()),
				{ .members = of }
			);
		}
	);
	record.gauge("people", "outdoors", share(outdoors), { .unit = "%", .members = outdoors });
	record.gauge("people", "at home", share(home), { .unit = "%", .members = home });
	record.gauge("people", "walking somewhere", static_cast<f32>(walking.size()), { .members = walking });
	record.gauge(
		"people", "stuck walking an hour or more", static_cast<f32>(stuck.size()),
		{ .expected = ImplStatsRange { .low = 0.0f, .high = std::max(2.0f, total * 0.01f) }, .members = stuck }
	);
	record.gauge(
		"people", "queued in a line", static_cast<f32>(queued.size()),
		{ .members = queued }
	);
	record.counter(
		"people", "went round a line", static_cast<f64>(reroutes),
		{ .members = rerouted }
	);
	record.gauge("people", "in a conversation", static_cast<f32>(talking.size()), { .members = talking });
	record.gauge("people", "riding a tram", static_cast<f32>(riding.size()), { .members = riding });
	record.gauge("people", "in a van", static_cast<f32>(driven.size()), { .members = driven });
	record.gauge("people", "waiting at a stop", static_cast<f32>(waiting.size()), { .members = waiting });
	record.gauge("people", "drunk (half or more)", static_cast<f32>(drunk.size()), { .members = drunk });
	record.gauge("people", "nothing on their agenda", static_cast<f32>(nothingPlanned.size()), { .members = nothingPlanned });
	impl_stats_each<csim::CharacterAgendaPurpose>(
		[&](csim::CharacterAgendaPurpose const purpose) {
			std::vector<entt::entity> & of = purposes[static_cast<u8>(purpose)];
			record.gauge(
				"agenda",
				csim::enum_name(purpose),
				static_cast<f32>(of.size()),
				{ .members = of }
			);
		}
	);
	record.spread("mood", "happiness", std::move(happiness), { .unit = "%" });
	record.spread("mood", "company", std::move(company), { .unit = "%" });
	record.spread("mood", "drunkenness", std::move(intoxication), { .unit = "%" });
	record.spread("crime", "inclination", std::move(inclination));
	record.spread("social", "ties each", std::move(ties));
	record.spread("people", "steps left to walk", std::move(pathLength));
}

// every personality trait, as how it is spread
static
auto impl_stats_personality(
	ImplStatsRecorder & record,
	entt::registry const & registry
) -> void
{
	using Trait = u8 csim::CharacterPersonality::*;
	struct Named { char const * name; Trait trait; };
	srat::array<Named, 11> const traits {{
		{ "patience", &csim::CharacterPersonality::patience },
		{ "bluntness", &csim::CharacterPersonality::bluntness },
		{ "outspokenness", &csim::CharacterPersonality::outspokenness },
		{ "tolerance", &csim::CharacterPersonality::tolerance },
		{ "forgiveness", &csim::CharacterPersonality::forgiveness },
		{ "allegiance", &csim::CharacterPersonality::allegiance },
		{ "sociability", &csim::CharacterPersonality::sociability },
		{ "resistance", &csim::CharacterPersonality::resistance },
		{ "cautiousness", &csim::CharacterPersonality::cautiousness },
		{ "loyalty", &csim::CharacterPersonality::loyalty },
		{ "romanticism", &csim::CharacterPersonality::romanticism },
	}};
	auto const view = registry.view<csim::CharacterComponentPersonality const>();
	for (Named const & named : traits) {
		std::vector<std::pair<f32, entt::entity>> values {};
		for (auto const [character, personality] : view.each()) {
			values.emplace_back(
				static_cast<f32>(personality.value.*named.trait),
				character
			);
		}
		record.spread("personality", named.name, std::move(values));
	}
}

// who is at work, against who should be
static
auto impl_stats_work(
	ImplStatsRecorder & record,
	entt::registry const & registry,
	csim::CalendarTimestamp const now
) -> void
{
	struct Count {
		std::vector<entt::entity> due;
		std::vector<entt::entity> there;
		std::vector<entt::entity> missing;
	};
	std::unordered_map<u8, Count> kinds {};
	auto const view = registry.view<
		csim::CharacterComponentJob const,
		csim::CharacterComponentAgenda const,
		csim::CharacterComponentActivity const
	>();
	for (auto const [character, job, agenda, activity] : view.each()) {
		Count & count = kinds[static_cast<u8>(csim::workplace_kind(job.workplace))];
		std::optional<csim::CharacterAgendaEntry> const entry = (
			agenda.agendaAtTimestamp(now)
		);
		bool const due = (
			entry && entry->purpose == csim::CharacterAgendaPurpose::Work
		);
		bool const there = activity.kind == csim::CharacterActivityKind::Working;
		if (due) { count.due.emplace_back(character); }
		if (there) { count.there.emplace_back(character); }
		if (due && !there) { count.missing.emplace_back(character); }
	}
	impl_stats_each<csim::WorkplaceKind>([&](csim::WorkplaceKind const kind) {
		Count & count = kinds[static_cast<u8>(kind)];
		std::string const name { csim::enum_name(kind) };
		record.gauge("work", name + ": due at work", static_cast<f32>(count.due.size()), { .members = count.due });
		record.gauge("work", name + ": working", static_cast<f32>(count.there.size()), { .members = count.there });
		record.gauge(
			"work", name + ": due but not working",
			static_cast<f32>(count.missing.size()),
			{ .members = count.missing }
		);
	});
}

// food, locks and parcels at home
static
auto impl_stats_homes(
	ImplStatsRecorder & record,
	entt::registry const & registry
) -> void
{
	std::vector<std::pair<f32, entt::entity>> food {};
	std::vector<std::pair<f32, entt::entity>> size {};
	usize homes = 0u;
	usize locked = 0u;
	for (csim::Household const household : csim::households()) {
		srat::slice<entt::entity const> const members = (
			csim::household_members(household)
		);
		entt::entity const first = members.empty() ? entt::null : members[0];
		food.emplace_back(static_cast<f32>(csim::household_food(household)), first);
		size.emplace_back(static_cast<f32>(members.size()), first);
		homes += 1u;
		locked += csim::site_locked(csim::household_home(household)) ? 1u : 0u;
	}
	(void)registry;
	record.spread("homes", "food stored", std::move(food));
	record.spread("homes", "people each", std::move(size));
	record.gauge(
		"homes", "locked",
		homes > 0u ? 100.0f * static_cast<f32>(locked) / static_cast<f32>(homes) : 0.0f,
		{ .unit = "%", .expected = ImplStatsRange { .low = 50.0f, .high = 100.0f, .fromHour = 1u, .toHour = 5u } }
	);
	record.counter("homes", "locked doors tried", static_cast<f64>(csim::door_attempts().size()));
}

// talking, arguing and saying things
static
auto impl_stats_social(ImplStatsRecorder & record) -> void
{
	usize talks = 0u;
	usize arguments = 0u;
	for (csim::Conversation const conversation : csim::conversations_active()) {
		bool const argument = (
			csim::conversation_kind(conversation) == csim::ConversationKind::Argument
		);
		(argument ? arguments : talks) += 1u;
	}
	record.gauge("social", "conversations", static_cast<f32>(talks));
	record.gauge("social", "arguments", static_cast<f32>(arguments));
	record.counter("social", "lines spoken", static_cast<f64>(csim::speech_log().size()));
	record.gauge("social", "memory events", static_cast<f32>(csim::memory_events().size()));
}

// thieves and what they did
static
auto impl_stats_crime(
	ImplStatsRecorder & record,
	entt::registry const & registry
) -> void
{
	std::unordered_map<u8, std::vector<entt::entity>> stages {};
	for (
		auto const [character, burglar]
		: registry.view<csim::CharacterComponentBurglar const>().each()
	) {
		stages[static_cast<u8>(burglar.stage)].emplace_back(character);
	}
	impl_stats_each<csim::BurglarStage>([&](csim::BurglarStage const stage) {
		if (stage == csim::BurglarStage::None) { return; }
		std::vector<entt::entity> & of = stages[static_cast<u8>(stage)];
		record.gauge(
			"crime",
			std::format("thieves {}", csim::enum_name(stage)),
			static_cast<f32>(of.size()),
			{ .members = of }
		);
	});
	std::unordered_map<u8, u32> kinds {};
	std::unordered_map<u8, u32> statuses {};
	std::vector<entt::entity> caught {};
	for (csim::Crime const & crime : csim::crimes()) {
		kinds[static_cast<u8>(crime.kind)] += 1u;
		statuses[static_cast<u8>(crime.status)] += 1u;
		if (crime.caughtBy != entt::null) { caught.emplace_back(crime.thief); }
	}
	impl_stats_each<csim::CrimeKind>([&](csim::CrimeKind const kind) {
		record.counter(
			"crime",
			std::format("planned: {}", csim::enum_name(kind)),
			static_cast<f64>(kinds[static_cast<u8>(kind)]),
			{ .unit = "per hour" }
		);
	});
	// under way now, or ended, which only ever adds up
	impl_stats_each<csim::CrimeStatus>([&](csim::CrimeStatus const status) {
		std::string const name = (
			std::format("crimes {}", csim::enum_name(status))
		);
		f32 const count = static_cast<f32>(statuses[static_cast<u8>(status)]);
		bool const current = (
			status == csim::CrimeStatus::Planned
			|| status == csim::CrimeStatus::Underway
		);
		if (current) {
			record.gauge("crime", name, count);
		} else {
			record.counter("crime", name, static_cast<f64>(count));
		}
	});
	record.counter(
		"crime", "thieves caught", static_cast<f64>(caught.size()),
		{ .members = caught }
	);
}

// officers, their cases, and how the judging went
static
auto impl_stats_police(
	ImplStatsRecorder & record,
	entt::registry const & registry,
	csim::CalendarTimestamp const now
) -> void
{
	if (!csim::police_station()) { return; }

	// -- officers, by what they are doing
	std::unordered_map<u8, std::vector<entt::entity>> stages {};
	std::vector<entt::entity> onShift {};
	for (
		csim::logic::PoliceOfficer const & data
		: csim::logic::police_officers()
	) {
		entt::entity const officer = csim::police_entity_of(data.id);
		if (!registry.valid(officer)) { continue; }
		stages[static_cast<u8>(data.stage)].emplace_back(officer);
	}
	auto const officers = (
		registry.view<csim::CharacterComponentOfficer const>()
	);
	for (entt::entity const officer : officers) {
		if (csim::character_officer_on_shift(registry, officer, now)) {
			onShift.emplace_back(officer);
		}
	}
	record.gauge(
		"police",
		"officers on shift",
		static_cast<f32>(onShift.size()),
		{
			.expected = ImplStatsRange { .low = 1.0f, .high = 1000.0f },
			.members = onShift,
		}
	);
	impl_stats_each<csim::logic::PoliceOfficerStage>(
		[&](csim::logic::PoliceOfficerStage const stage) {
			std::vector<entt::entity> & of = stages[static_cast<u8>(stage)];
			record.gauge(
				"police",
				std::format("officers {}", csim::enum_name(stage)),
				static_cast<f32>(of.size()),
				{ .members = of }
			);
		}
	);

	// -- cases, open now or decided, which only ever adds up
	std::unordered_map<u8, u32> statuses {};
	std::vector<std::pair<f32, entt::entity>> waiting {};
	usize leads = 0u;
	for (
		csim::logic::PoliceCase const & policeCase
		: csim::logic::police_cases()
	) {
		statuses[static_cast<u8>(policeCase.status)] += 1u;
		if (csim::logic::police_case_retired(policeCase.status)) { continue; }
		leads += policeCase.leads.size();
		u64 const age = now.tick - policeCase.reported.tick;
		waiting.emplace_back(
			static_cast<f32>(age)
				/ static_cast<f32>(csim::calendar_hours(1u).ticks),
			entt::null
		);
	}
	impl_stats_each<csim::logic::PoliceCaseStatus>(
		[&](csim::logic::PoliceCaseStatus const status) {
			std::string const name = (
				std::format("cases {}", csim::enum_name(status))
			);
			f32 const count = static_cast<f32>(statuses[static_cast<u8>(status)]);
			if (csim::logic::police_case_retired(status)) {
				record.counter("police", name, static_cast<f64>(count));
			} else {
				record.gauge("police", name, count);
			}
		}
	);
	record.gauge("police", "leads open", static_cast<f32>(leads));
	record.spread(
		"police",
		"hours open cases have waited",
		std::move(waiting),
		{ .unit = "h" }
	);

	// -- held, and how the judging went
	std::vector<entt::entity> held {};
	for (csim::PoliceCustody const & custody : csim::police_custody()) {
		if (custody.held) { held.emplace_back(custody.entity); }
	}
	record.gauge(
		"police",
		"held in the cell",
		static_cast<f32>(held.size()),
		{ .members = held }
	);
	csim::logic::PoliceTally const & tally = csim::logic::police_tally();
	csim::PoliceTruthTally const & truth = csim::police_truth_tally();
	record.counter("police", "tips taken", static_cast<f64>(tally.reports));
	record.counter("police", "arrests", static_cast<f64>(tally.arrests));
	record.counter("police", "convicted", static_cast<f64>(tally.convicted));
	record.counter(
		"police",
		"convicted wrongly",
		static_cast<f64>(tally.convicted - truth.convictedRightly)
	);
	record.counter(
		"police",
		"acquitted wrongly",
		static_cast<f64>(truth.acquittedWrongly)
	);
	record.counter("police", "gone cold", static_cast<f64>(tally.cold));

	// -- who each open case points to, and how well it can be described
	std::vector<std::pair<f32, entt::entity>> best {};
	u32 described = 0u;
	for (
		csim::logic::PoliceCase const & policeCase
		: csim::logic::police_cases()
	) {
		if (csim::logic::police_case_retired(policeCase.status)) { continue; }
		best.emplace_back(
			policeCase.candidates.empty()
			? 0.0f
			: static_cast<f32>(policeCase.candidates[0].match),
			entt::null
		);
		described += policeCase.persona.looks().count() >= 4u ? 1u : 0u;
	}
	record.spread(
		"police",
		"best candidate match, open cases",
		std::move(best),
		{ .unit = "%" }
	);
	record.gauge(
		"police",
		"open cases with someone described to ask about",
		static_cast<f32>(described)
	);
	record.counter(
		"police",
		"records answered by city hall",
		static_cast<f64>(csim::logic::admin_answered())
	);
}

// how people come across to anyone watching, and homes nobody lives in
static
auto impl_stats_demeanour(
	ImplStatsRecorder & record,
	entt::registry const & registry
) -> void
{
	// -- everyone, by how they come across
	std::unordered_map<u8, std::vector<entt::entity>> kinds {};
	auto const view = registry.view<csim::CharacterComponentPosition const>();
	for (entt::entity const character : view) {
		csim::CharacterDemeanour const demeanour = (
			csim::character_demeanour(registry, character)
		);
		kinds[static_cast<u8>(demeanour.kind)].emplace_back(character);
	}
	impl_stats_each<csim::CharacterDemeanourKind>(
		[&](csim::CharacterDemeanourKind const kind) {
			if (kind == csim::CharacterDemeanourKind::Calm) { return; }
			std::vector<entt::entity> & of = kinds[static_cast<u8>(kind)];
			record.gauge(
				"demeanour",
				std::format("people {}", csim::enum_name(kind)),
				static_cast<f32>(of.size()),
				{ .members = of }
			);
		}
	);

	// -- homes with nobody living in them
	usize homes = 0u;
	for (csim::WorldSite const site : csim::world_sites()) {
		if (csim::world_site_kind(site) != csim::WorldSiteKind::Home) {
			continue;
		}
		homes += 1u;
	}
	usize const lived = csim::households().size();
	record.gauge(
		"homes",
		"standing empty",
		static_cast<f32>(homes - std::min(homes, lived))
	);
}

// trams, vans and the roads
static
auto impl_stats_vehicles(
	ImplStatsRecorder & record,
	csim::CalendarTimestamp const now
) -> void
{
	// -- trams
	csim::CharactersTransitStats const transit = csim::characters_transit_stats();
	record.counter("transit", "rides", static_cast<f64>(transit.boarded));
	record.counter("transit", "gave up waiting", static_cast<f64>(transit.gaveUp));
	record.counter("transit", "found it full", static_cast<f64>(transit.leftBehind));
	for (csim::TransitLine const line : csim::transit_lines()) {
		csim::TransitLineStatus const status = csim::transit_line_status(line);
		std::string const name = csim::transit_line_info(line).name;
		record.gauge("transit", name + ": running", static_cast<f32>(status.running));
		record.gauge(
			"transit", name + ": short of wanted",
			static_cast<f32>(status.wanted - std::min(status.wanted, status.running))
		);
		record.gauge(
			"transit", name + ": lap",
			static_cast<f32>(status.lap.ticks) / static_cast<f32>(csim::skCalendarTicksPerMinute),
			{ .unit = "min" }
		);
	}

	// -- deliveries
	csim::DeliveryStats const delivery = csim::delivery_stats();
	record.counter("deliveries", "ordered", static_cast<f64>(delivery.ordered));
	record.counter("deliveries", "handed over", static_cast<f64>(delivery.handed));
	record.counter("deliveries", "left outside", static_cast<f64>(delivery.left));
	record.counter("deliveries", "taken back", static_cast<f64>(delivery.returned));
	usize waiting = 0u;
	usize out = 0u;
	usize stopped = 0u;
	for (csim::DeliveryDepot const depot : csim::delivery_depots()) {
		waiting += csim::delivery_orders(depot).size();
		for (csim::Vehicle const van : csim::delivery_depot_vans(depot)) {
			csim::VehicleData const & data = csim::vehicle_data(van);
			if (data.stored) { continue; }
			out += 1u;
			stopped += data.speed == 0u ? 1u : 0u;
		}
	}
	record.gauge("deliveries", "orders waiting", static_cast<f32>(waiting));
	record.gauge("deliveries", "vans out", static_cast<f32>(out));
	record.gauge("deliveries", "vans standing still", static_cast<f32>(stopped));
	std::vector<std::pair<f32, entt::entity>> ages {};
	for (csim::Parcel const parcel : csim::parcels()) {
		u64 const age = now.tick - csim::parcel_data(parcel).placed.tick;
		ages.emplace_back(
			static_cast<f32>(age) / static_cast<f32>(csim::skCalendarTicksPerMinute),
			entt::null
		);
	}
	record.gauge("deliveries", "parcels left outside", static_cast<f32>(ages.size()));
	record.spread("deliveries", "minutes parcels lie", std::move(ages), { .unit = "min" });

	// -- the roads
	record.counter("traffic", "crashes", static_cast<f64>(csim::traffic_contacts().size()));
	usize moving = 0u;
	usize still = 0u;
	for (csim::Vehicle const vehicle : csim::vehicles()) {
		csim::VehicleData const & data = csim::vehicle_data(vehicle);
		if (data.stored) { continue; }
		(data.speed > 0u ? moving : still) += 1u;
	}
	record.gauge("traffic", "vehicles moving", static_cast<f32>(moving));
	record.gauge("traffic", "vehicles standing still", static_cast<f32>(still));
}

// -----------------------------------------------------------------------------
// -- stats
// -----------------------------------------------------------------------------

// computers, and the cctv cameras plugged into them
static
auto impl_stats_computers(ImplStatsRecorder & record) -> void
{
	usize const computers = csim::computers().size();
	usize const cameras = csim::cameras().size();
	f32 quality = 0.0f;
	for (csim::Camera const camera : csim::cameras()) {
		quality += csim::camera_data(camera).quality;
	}
	record.gauge("computers", "computers", static_cast<f32>(computers));
	record.gauge("computers", "cameras", static_cast<f32>(cameras));
	record.gauge(
		"computers", "cameras per computer",
		computers > 0u
			? static_cast<f32>(cameras) / static_cast<f32>(computers)
			: 0.0f,
		{
			.expected = ImplStatsRange {
				.low = 0.0f,
				.high = static_cast<f32>(csim::skCamerasPerBuildingMax),
			},
		}
	);
	record.gauge(
		"computers", "camera quality",
		cameras > 0u ? 100.0f * quality / static_cast<f32>(cameras) : 100.0f,
		{
			.unit = "%",
			.expected = ImplStatsRange { .low = 0.0f, .high = 100.0f },
		}
	);

	// -- what they recorded, and what it takes to keep
	csim::FootageTotals totals = csim::footage_totals();
	record.gauge(
		"computers", "people on camera",
		static_cast<f32>(totals.inView.size()),
		{ .members = std::move(totals.inView) }
	);
	record.counter(
		"computers", "tracks started",
		static_cast<f64>(totals.tracksStarted)
	);
	record.gauge("computers", "tracks kept", static_cast<f32>(totals.tracks));
	record.gauge(
		"computers", "footage samples kept",
		static_cast<f32>(totals.samples)
	);
	record.gauge(
		"computers", "footage memory",
		static_cast<f32>(totals.bytes) / 1024.0f,
		{ .unit = "KiB" }
	);

	// -- what the microphones picked up, and how
	record.counter(
		"computers", "lines heard clearly",
		static_cast<f64>(totals.linesClear)
	);
	record.counter(
		"computers", "lines heard garbled",
		static_cast<f64>(totals.linesGarbled)
	);
	record.counter(
		"computers", "lines only seen said",
		static_cast<f64>(totals.linesTalking)
	);
	record.gauge("computers", "lines kept", static_cast<f32>(totals.lines));

	// -- each camera's footage, to spot one that holds far too much
	std::vector<std::pair<f32, entt::entity>> perCamera {};
	for (csim::Camera const camera : csim::cameras()) {
		perCamera.emplace_back(
			static_cast<f32>(csim::footage_bytes(camera)) / 1024.0f,
			entt::null
		);
	}
	record.spread(
		"computers", "footage per camera",
		std::move(perCamera),
		{ .unit = "KiB" }
	);
}

auto csim::stats_sample(StatsSampleInfo const & sampleInfo) -> void
{
	// -- the next slot
	ImplStats & stats = impl_stats();
	CalendarTimestamp const now = sampleInfo.timestamp;
	u64 const ticks = stats.last ? now.tick - stats.last->tick : 0u;
	stats.last = now;
	stats.head = (stats.head + 1u) % skStatsHistory;
	stats.taken += 1u;
	for (ImplStatsMetric & metric : stats.metrics) {
		usize const slot = impl_stats_slot(0u);
		metric.values[slot] = skImplStatsNone;
		metric.lows[slot] = skImplStatsNone;
		metric.highs[slot] = skImplStatsNone;
	}

	// -- every number
	ImplStatsRecorder record { .ticks = ticks };
	entt::registry const & registry = sampleInfo.registry;
	impl_stats_people(record, registry, now);
	impl_stats_personality(record, registry);
	impl_stats_work(record, registry, now);
	impl_stats_homes(record, registry);
	impl_stats_social(record);
	impl_stats_crime(record, registry);
	impl_stats_police(record, registry, now);
	impl_stats_demeanour(record, registry);
	impl_stats_vehicles(record, now);
	impl_stats_computers(record);

	// -- and what looks wrong
	u32 const hour = calendar_date(now).hour;
	for (ImplStatsMetric & metric : stats.metrics) { impl_stats_flag(metric, hour); }
}

auto csim::stats_clear() -> void
{
	impl_stats() = {};
}

auto csim::stats_count() -> usize
{
	return impl_stats().metrics.size();
}

auto csim::stats_flags() -> std::vector<StatsFlag>
{
	std::vector<StatsFlag> flags {};
	for (ImplStatsMetric const & metric : impl_stats().metrics) {
		if (metric.flag.empty()) { continue; }
		flags.emplace_back(
			StatsFlag {
				.category = metric.category,
				.name = metric.name,
				.value = metric.values[impl_stats_slot(0u)],
				.why = metric.flag,
				.score = metric.score,
			}
		);
	}
	std::ranges::sort(flags, std::greater {}, &StatsFlag::score);
	return flags;
}

// -----------------------------------------------------------------------------
// -- panel
// -----------------------------------------------------------------------------

// returns the number's history, oldest first, without the gaps
static
auto impl_stats_history(std::vector<f32> const & values) -> std::vector<f32>
{
	ImplStats const & stats = impl_stats();
	usize const count = std::min(stats.taken, csim::skStatsHistory);
	std::vector<f32> history {};
	history.reserve(count);
	for (usize back = count; back > 0u; --back) {
		f32 const value = values[impl_stats_slot(back - 1u)];
		if (std::isfinite(value)) { history.emplace_back(value); }
	}
	return history;
}

// writes every number's history to a file, one row per number
static
auto impl_stats_export(char const * const path) -> bool
{
	std::FILE * const file = std::fopen(path, "w");
	if (file == nullptr) { return false; }
	ImplStats const & stats = impl_stats();
	usize const count = std::min(stats.taken, csim::skStatsHistory);
	for (ImplStatsMetric const & metric : stats.metrics) {
		std::fprintf(
			file, "\"%s\",\"%s\",\"%s\"",
			metric.category.c_str(), metric.name.c_str(), metric.unit.c_str()
		);
		for (usize back = count; back > 0u; --back) {
			f32 const value = metric.values[impl_stats_slot(back - 1u)];
			if (std::isfinite(value)) {
				std::fprintf(file, ",%g", static_cast<f64>(value));
			} else {
				std::fprintf(file, ",");
			}
		}
		std::fprintf(file, "\n");
	}
	std::fclose(file);
	return true;
}

// draws a number as a row: its value, a bar, its week and what looks wrong
static
auto impl_stats_row(
	csim::StatsPanelInfo const & panelInfo,
	ImplStatsMetric const & metric,
	bool const withCategory
) -> void
{
	// -- name, which opens whoever counts towards it
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	std::string const label = (
		withCategory
		? std::format("{}: {}", metric.category, metric.name)
		: metric.name
	);
	bool const listed = !metric.members.empty() || !metric.spread.empty();
	bool open = false;
	if (listed) {
		open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanFullWidth);
	} else {
		ImGui::TextUnformatted(label.c_str());
	}

	// -- value now, against the largest seen or what it should be within
	ImGui::TableNextColumn();
	f32 const now = metric.values[impl_stats_slot(0u)];
	if (std::isfinite(now)) {
		ImGui::Text("%.4g %s", static_cast<f64>(now), metric.unit.c_str());
	} else {
		ImGui::TextDisabled("-");
	}
	ImGui::TableNextColumn();
	f32 const top = std::max(
		metric.expected ? metric.expected->high : 0.0f,
		std::max(metric.largest, 1e-3f)
	);
	ImGui::ProgressBar(
		std::isfinite(now) ? std::clamp(now / top, 0.0f, 1.0f) : 0.0f,
		ImVec2(-1.0f, 0.0f),
		""
	);

	// -- the week, and for a spread how many have each value now
	ImGui::TableNextColumn();
	std::vector<f32> const history = impl_stats_history(metric.values);
	if (!history.empty()) {
		ImGui::PlotLines(
			"##week", history.data(), static_cast<int>(history.size()),
			0, nullptr, FLT_MAX, FLT_MAX, ImVec2(-1.0f, 24.0f)
		);
	}
	ImGui::TableNextColumn();
	if (metric.kind == csim::StatKind::Spread && !metric.spread.empty()) {
		f32 const low = metric.spread.front().first;
		f32 const high = metric.spread.back().first;
		srat::array<f32, 16> bins {};
		for (auto const & [value, entity] : metric.spread) {
			f32 const along = high > low ? (value - low) / (high - low) : 0.0f;
			usize const bin = std::min<usize>(
				static_cast<usize>(along * static_cast<f32>(bins.size())),
				bins.size() - 1u
			);
			bins[bin] += 1.0f;
		}
		ImGui::PlotHistogram(
			"##spread", bins.ptr(), static_cast<int>(bins.size()),
			0, nullptr, 0.0f, FLT_MAX, ImVec2(-1.0f, 24.0f)
		);
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip(
				"%zu values from %.4g to %.4g",
				metric.spread.size(),
				static_cast<f64>(low),
				static_cast<f64>(high)
			);
		}
	}

	// -- what looks wrong
	ImGui::TableNextColumn();
	if (!metric.flag.empty()) {
		ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "%s", metric.flag.c_str());
	}

	// -- whoever counts towards it, or the lowest and highest of a spread
	if (!open) { return; }
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	ImGui::PushID(label.c_str());
	if (metric.kind == csim::StatKind::Spread) {
		usize const ends = std::min<usize>(10u, metric.spread.size());
		ImGui::TextDisabled("lowest");
		for (usize index = 0u; index < ends; ++index) {
			auto const & [value, entity] = metric.spread[index];
			if (entity == entt::null) { continue; }
			ImGui::PushID(static_cast<int>(index));
			panelInfo.entityButton(entity);
			ImGui::SameLine();
			ImGui::Text("%.4g", static_cast<f64>(value));
			ImGui::PopID();
		}
		ImGui::TextDisabled("highest");
		for (usize index = 0u; index < ends; ++index) {
			usize const at = metric.spread.size() - 1u - index;
			auto const & [value, entity] = metric.spread[at];
			if (entity == entt::null) { continue; }
			ImGui::PushID(static_cast<int>(at + 100000u));
			panelInfo.entityButton(entity);
			ImGui::SameLine();
			ImGui::Text("%.4g", static_cast<f64>(value));
			ImGui::PopID();
		}
	} else {
		usize const shown = std::min(metric.members.size(), skImplStatsListedMost);
		for (usize index = 0u; index < shown; ++index) {
			if (index % 6u != 0u) { ImGui::SameLine(); }
			ImGui::PushID(static_cast<int>(index));
			panelInfo.entityButton(metric.members[index]);
			ImGui::PopID();
		}
		if (shown < metric.members.size()) {
			ImGui::TextDisabled("and %zu more", metric.members.size() - shown);
		}
	}
	ImGui::PopID();
	ImGui::TreePop();
}

// draws the numbers as a table
static
auto impl_stats_table(
	csim::StatsPanelInfo const & panelInfo,
	std::vector<ImplStatsMetric const *> const & metrics,
	bool const withCategory
) -> void
{
	ImGuiTableFlags const flags = (
		ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV
		| ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY
	);
	if (!ImGui::BeginTable("stats", 6, flags)) { return; }
	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("number", ImGuiTableColumnFlags_WidthStretch, 2.0f);
	ImGui::TableSetupColumn("now", ImGuiTableColumnFlags_WidthStretch, 0.8f);
	ImGui::TableSetupColumn("of most", ImGuiTableColumnFlags_WidthStretch, 0.8f);
	ImGui::TableSetupColumn("week", ImGuiTableColumnFlags_WidthStretch, 1.5f);
	ImGui::TableSetupColumn("spread", ImGuiTableColumnFlags_WidthStretch, 1.0f);
	ImGui::TableSetupColumn("looks wrong", ImGuiTableColumnFlags_WidthStretch, 1.6f);
	ImGui::TableHeadersRow();
	for (ImplStatsMetric const * const metric : metrics) {
		ImGui::PushID(metric);
		impl_stats_row(panelInfo, *metric, withCategory);
		ImGui::PopID();
	}
	ImGui::EndTable();
}

auto csim::stats_panel(StatsPanelInfo const & panelInfo) -> void
{
	if (!ImGui::Begin("Stats")) {
		ImGui::End();
		return;
	}
	ImplStats const & stats = impl_stats();
	usize const days = stats.taken / skImplStatsDay;
	ImGui::Text(
		"%zu numbers, %zu samples (%zu days), one every %llu ticks",
		stats.metrics.size(),
		stats.taken,
		days,
		static_cast<unsigned long long>(skStatsInterval)
	);
	ImGui::SameLine();
	if (ImGui::SmallButton("export csv")) {
		bool const written = impl_stats_export("stats.csv");
		ImGui::OpenPopup(written ? "exported" : "export failed");
	}
	if (ImGui::BeginPopup("exported")) {
		ImGui::TextUnformatted("wrote stats.csv");
		ImGui::EndPopup();
	}
	if (ImGui::BeginPopup("export failed")) {
		ImGui::TextUnformatted("could not write stats.csv");
		ImGui::EndPopup();
	}
	if (stats.metrics.empty()) {
		ImGui::TextDisabled("nothing sampled yet, let the world run a little");
		ImGui::End();
		return;
	}

	// -- what looks wrong first, then each category
	if (ImGui::BeginTabBar("stats-tabs")) {
		std::vector<ImplStatsMetric const *> flagged {};
		for (ImplStatsMetric const & metric : stats.metrics) {
			if (!metric.flag.empty()) { flagged.emplace_back(&metric); }
		}
		std::ranges::sort(flagged, std::greater {}, &ImplStatsMetric::score);
		std::string const suspicious = std::format(
			"looks wrong ({})###suspicious",
			flagged.size()
		);
		if (ImGui::BeginTabItem(suspicious.c_str())) {
			if (flagged.empty()) { ImGui::TextDisabled("nothing stands out"); }
			impl_stats_table(panelInfo, flagged, true);
			ImGui::EndTabItem();
		}
		std::vector<std::string> categories {};
		for (ImplStatsMetric const & metric : stats.metrics) {
			if (!std::ranges::contains(categories, metric.category)) {
				categories.emplace_back(metric.category);
			}
		}
		for (std::string const & category : categories) {
			if (!ImGui::BeginTabItem(category.c_str())) { continue; }
			std::vector<ImplStatsMetric const *> of {};
			for (ImplStatsMetric const & metric : stats.metrics) {
				if (metric.category == category) { of.emplace_back(&metric); }
			}
			impl_stats_table(panelInfo, of, false);
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
}
