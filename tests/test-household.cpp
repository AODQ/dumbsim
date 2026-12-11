#include <sim/household.hpp>

#include <doctest/doctest.h>

#include <vector>

static
auto test_household_create(u32 const food) -> csim::Household
{
	return csim::household_create(
		csim::HouseholdCreateInfo {
			.name = "test",
			.home = { 1u },
			.channel = {},
			.food = food,
		}
	);
}

static
auto test_leader_choose(u64 const tick) -> void
{
	csim::households_leader_choose(
		csim::HouseholdsLeaderChooseInfo {
			.timestamp = { tick },
			.worldSeed = 1u,
		}
	);
}

TEST_CASE("household [food is stored up to the maximum and taken]") {
	// arrange
	csim::Household const household = test_household_create(8u);

	// act
	u32 const stored = csim::household_food_store(household, 5u);

	// check
	CHECK(stored == 2u);
	CHECK(csim::household_food(household) == csim::skHouseholdFoodMax);
	for (u32 index = 0u; index < csim::skHouseholdFoodMax; ++index) {
		CHECK(csim::household_food_take(household));
	}
	CHECK_FALSE(csim::household_food_take(household));
	CHECK(csim::household_food(household) == 0u);

	csim::household_destroy(household);
}

TEST_CASE("household [a leader is chosen at once, then once a day]") {
	// arrange
	csim::Household const household = test_household_create(0u);
	for (u32 member = 1u; member <= 4u; ++member) {
		csim::household_member_add(household, entt::entity { member });
	}
	CHECK(csim::household_leader(household) == entt::entity { entt::null });

	// act
	// -- chosen mid-day when missing, then kept until the next day
	test_leader_choose(100u);
	entt::entity const first = csim::household_leader(household);
	test_leader_choose(200u);
	entt::entity const kept = csim::household_leader(household);

	// -- chosen again at the start of each day
	std::vector<entt::entity> leaders {};
	for (u64 day = 1u; day <= 10u; ++day) {
		test_leader_choose(day * csim::skCalendarTicksPerDay);
		leaders.emplace_back(csim::household_leader(household));
	}

	// check
	CHECK(first != entt::entity { entt::null });
	CHECK(kept == first);
	bool const changed = (
		std::ranges::any_of(
			leaders,
			[&](entt::entity const leader) { return leader != leaders[0]; }
		)
	);
	CHECK(changed);
	srat::slice<entt::entity const> const members = (
		csim::household_members(household)
	);
	for (entt::entity const leader : leaders) {
		CHECK(std::ranges::contains(members, leader));
	}

	csim::household_destroy(household);
}
