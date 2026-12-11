#include <sim/house-belief.hpp>

#include <doctest/doctest.h>

using Presence = csim::HousePresence;
using Source = csim::HouseSource;

static constexpr entt::entity skTestResident { 1u };

// returns the time of day on the day
static
auto test_time(u64 const day, u64 const hour) -> csim::CalendarTimestamp
{
	return csim::CalendarTimestamp {
		csim::calendar_days(day).ticks + csim::calendar_hours(hour).ticks
	};
}

static
auto test_presence(
	csim::HouseBelief const & belief,
	csim::CalendarTimestamp const at
) -> Presence
{
	return belief.expectedAt(skTestResident, at).presence;
}

TEST_CASE("house belief [seeing someone leave only says so much]") {
	csim::HouseBelief belief {};
	belief.recordLeft(skTestResident, test_time(0u, 8u));
	CHECK(test_presence(belief, test_time(0u, 8u)) == Presence::Out);
	CHECK(test_presence(belief, test_time(0u, 9u)) == Presence::Unknown);
	CHECK(test_presence(belief, test_time(0u, 7u)) == Presence::Unknown);
}

TEST_CASE("house belief [unless they were seen returning as well]") {
	csim::HouseBelief belief {};
	belief.recordLeft(skTestResident, test_time(0u, 8u));
	belief.recordEntered(skTestResident, test_time(0u, 17u));
	CHECK(test_presence(belief, test_time(0u, 12u)) == Presence::Out);
	CHECK(test_presence(belief, test_time(0u, 17u)) == Presence::Home);

	// -- which goes for other days
	CHECK(test_presence(belief, test_time(1u, 12u)) == Presence::Out);
	CHECK(test_presence(belief, test_time(1u, 20u)) == Presence::Unknown);

	// -- though not forever
	CHECK(test_presence(belief, test_time(20u, 12u)) == Presence::Unknown);
}

TEST_CASE("house belief [being gone overnight is not assumed]") {
	csim::HouseBelief belief {};
	belief.recordLeft(skTestResident, test_time(0u, 8u));
	belief.recordEntered(skTestResident, test_time(1u, 8u));
	CHECK(test_presence(belief, test_time(0u, 20u)) == Presence::Unknown);
}

TEST_CASE("house belief [seeing is believing over hearing]") {
	csim::HouseBelief belief {};
	belief.recordTold(skTestResident, test_time(1u, 9u), test_time(1u, 17u));
	CHECK(test_presence(belief, test_time(1u, 12u)) == Presence::Out);
	belief.recordPresence(
		skTestResident,
		Presence::Home,
		Source::Peeked,
		test_time(1u, 12u)
	);
	CHECK(test_presence(belief, test_time(1u, 12u)) == Presence::Home);
}

TEST_CASE("house belief [a guess gives way to anything seen]") {
	csim::HouseBelief belief {};
	belief.recordPresence(
		skTestResident,
		Presence::Asleep,
		Source::Guessed,
		test_time(0u, 2u)
	);
	CHECK(test_presence(belief, test_time(1u, 2u)) == Presence::Asleep);
	belief.recordLeft(skTestResident, test_time(1u, 2u));
	CHECK(test_presence(belief, test_time(2u, 2u)) == Presence::Out);
}

TEST_CASE("house belief [counts everyone it knows of]") {
	csim::HouseBelief belief {};
	entt::entity const other { 2u };
	CHECK(belief.residentAdd(other));
	CHECK_FALSE(belief.residentAdd(other));
	belief.recordLeft(skTestResident, test_time(0u, 8u));
	csim::HouseOutlook const outlook = belief.outlookAt(test_time(0u, 8u));
	CHECK(outlook.out == 1u);
	CHECK(outlook.unknown == 1u);
	CHECK(outlook.home == 0u);
}
