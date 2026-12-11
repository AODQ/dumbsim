#include <sim/house-belief.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how long seeing someone somewhere says anything about where they are
static constexpr csim::CalendarDuration skImplHouseBeliefTrust = (
	csim::calendar_minutes(30u)
);

// longest between seeing someone leave and return, or return and leave, for
//   them to have stayed
static constexpr csim::CalendarDuration skImplHouseBeliefOutLongest = (
	csim::calendar_hours(14u)
);
static constexpr csim::CalendarDuration skImplHouseBeliefHomeLongest = (
	csim::calendar_hours(4u)
);

// days after which something seen doesn't matter anymore
static constexpr u64 skImplHouseBeliefDays = 12u;

static constexpr usize skImplHouseBeliefMax = 256u;

// how much something seen that day, or only guessed, or on others counts
static constexpr u32 skImplHouseBeliefToday = 100u;
static constexpr u32 skImplHouseBeliefTodayGuessed = 20u;
static constexpr u32 skImplHouseBeliefWeekday = 3u;
static constexpr u32 skImplHouseBeliefOther = 2u;

// -----------------------------------------------------------------------------
// -- house belief residents
// -----------------------------------------------------------------------------

auto csim::HouseBelief::residentAdd(entt::entity const resident) -> bool
{
	if (std::ranges::contains(implResidents, resident)) { return false; }
	implResidents.emplace_back(resident);
	return true;
}

auto csim::HouseBelief::residents() const -> std::vector<entt::entity> const &
{
	return implResidents;
}

auto csim::HouseBelief::sightings() const -> std::vector<HouseSighting> const &
{
	return implSightings;
}

// -----------------------------------------------------------------------------
// -- house belief record
// -----------------------------------------------------------------------------

auto csim::HouseBelief::implLast(
	entt::entity const resident
) -> HouseSighting *
{
	for (usize index = implSightings.size(); index > 0u; --index) {
		HouseSighting & sighting = implSightings[index - 1u];
		bool const seen = (
			sighting.source == HouseSource::Seen
			|| sighting.source == HouseSource::Peeked
		);
		if (seen && sighting.resident == resident) { return &sighting; }
	}
	return nullptr;
}

auto csim::HouseBelief::implAdd(HouseSighting const & sighting) -> void
{
	// -- which ends whatever was seen before
	HouseSighting * const last = implLast(sighting.resident);
	if (last && sighting.source != HouseSource::Told) {
		last->to = std::max(std::min(last->to, sighting.from), last->from);
	}
	if (implSightings.size() >= skImplHouseBeliefMax) {
		implSightings.erase(implSightings.begin());
	}
	implSightings.emplace_back(sighting);
}

auto csim::HouseBelief::recordLeft(
	entt::entity const resident,
	CalendarTimestamp const now
) -> void
{
	// -- home until now
	residentAdd(resident);
	HouseSighting * const last = implLast(resident);
	bool const stayed = (
		last
		&& last->presence == HousePresence::Home
		&& now <= last->from + skImplHouseBeliefHomeLongest
	);
	if (stayed) { last->to = now; }

	// -- and gone since
	implAdd(
		HouseSighting {
			.resident = resident,
			.presence = HousePresence::Out,
			.source = HouseSource::Seen,
			.from = now,
			.to = now + skImplHouseBeliefTrust,
		}
	);
}

auto csim::HouseBelief::recordEntered(
	entt::entity const resident,
	CalendarTimestamp const now
) -> void
{
	// -- out until now
	residentAdd(resident);
	HouseSighting * const last = implLast(resident);
	bool const stayed = (
		last
		&& last->presence == HousePresence::Out
		&& now <= last->from + skImplHouseBeliefOutLongest
	);
	if (stayed) { last->to = now; }

	// -- and home since
	implAdd(
		HouseSighting {
			.resident = resident,
			.presence = HousePresence::Home,
			.source = HouseSource::Seen,
			.from = now,
			.to = now + skImplHouseBeliefTrust,
		}
	);
}

auto csim::HouseBelief::recordPresence(
	entt::entity const resident,
	HousePresence const presence,
	HouseSource const source,
	CalendarTimestamp const now
) -> void
{
	// -- more of the same
	residentAdd(resident);
	HouseSighting * const last = implLast(resident);
	CalendarDuration const longest = (
		presence == HousePresence::Out
		? skImplHouseBeliefOutLongest
		: skImplHouseBeliefHomeLongest
	);
	bool const same = (
		last
		&& source != HouseSource::Guessed
		&& last->presence == presence
		&& now <= last->from + longest
	);
	if (same) {
		last->to = now + skImplHouseBeliefTrust;
		return;
	}

	// -- guessed already
	bool const guessed = source == HouseSource::Guessed && std::ranges::any_of(
		implSightings,
		[&](HouseSighting const & sighting) {
			return (
				sighting.resident == resident
				&& sighting.source == HouseSource::Guessed
				&& sighting.from <= now
				&& now < sighting.to
			);
		}
	);
	if (guessed) { return; }

	// -- or something new
	implAdd(
		HouseSighting {
			.resident = resident,
			.presence = presence,
			.source = source,
			.from = now,
			.to = now + skImplHouseBeliefTrust,
		}
	);
}

auto csim::HouseBelief::recordTold(
	entt::entity const resident,
	CalendarTimestamp const from,
	CalendarTimestamp const to
) -> void
{
	residentAdd(resident);
	implAdd(
		HouseSighting {
			.resident = resident,
			.presence = HousePresence::Out,
			.source = HouseSource::Told,
			.from = from,
			.to = to,
		}
	);
}

// -----------------------------------------------------------------------------
// -- house belief expectation
// -----------------------------------------------------------------------------

auto csim::HouseBelief::expectedAt(
	entt::entity const resident,
	CalendarTimestamp const at
) const -> HouseExpectation
{
	// -- whatever was seen at that time of day
	struct Tally { u32 weight; u32 days; HouseSource source; };
	srat::array<Tally, 4> tallies {};
	u64 const weekDays = skCalendarDaysPerWeek;
	for (HouseSighting const & sighting : implSightings) {
		if (sighting.resident != resident || at < sighting.from) { continue; }
		u64 const days = (at - sighting.from).ticks / skCalendarTicksPerDay;
		bool const fits = (
			days <= skImplHouseBeliefDays
			&& at < sighting.to + calendar_days(days)
		);
		if (!fits) { continue; }
		bool const sure = (
			sighting.source == HouseSource::Seen
			|| sighting.source == HouseSource::Peeked
		);
		u32 const today = (
			sure ? skImplHouseBeliefToday : skImplHouseBeliefTodayGuessed
		);
		u32 const before = (
			days % weekDays == 0u
			? skImplHouseBeliefWeekday
			: skImplHouseBeliefOther
		);
		Tally & tally = tallies[static_cast<usize>(sighting.presence)];
		tally.weight += days == 0u ? today : sure ? before : 1u;
		tally.days += 1u;
		tally.source = sighting.source;
	}

	// -- whichever it was the most
	HouseExpectation expected {};
	u32 most = 0u;
	for (usize index = 1u; index < tallies.size(); ++index) {
		Tally const & tally = tallies[index];
		if (tally.weight == 0u || tally.weight < most) { continue; }
		bool const tied = tally.weight == most;
		most = tally.weight;
		expected = HouseExpectation {
			.presence = (
				tied
				? HousePresence::Unknown
				: static_cast<HousePresence>(index)
			),
			.source = tally.source,
			.days = tally.days,
		};
	}
	return expected;
}

auto csim::HouseBelief::outlookAt(
	CalendarTimestamp const at
) const -> HouseOutlook
{
	HouseOutlook outlook {};
	for (entt::entity const resident : implResidents) {
		switch (expectedAt(resident, at).presence) {
			case HousePresence::Unknown: outlook.unknown += 1u; break;
			case HousePresence::Home: outlook.home += 1u; break;
			case HousePresence::Asleep: outlook.asleep += 1u; break;
			case HousePresence::Out: outlook.out += 1u; break;
		}
	}
	return outlook;
}
