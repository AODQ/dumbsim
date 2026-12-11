#include <sim/household.hpp>

#include <sim/sampler.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplHouseholdData {
	std::string name;
	csim::WorldSite home;
	csim::CommsChannel channel;
	// in joining order
	std::vector<entt::entity> members;
	entt::entity leader;
	u32 food;
};

static constexpr u32 skImplHouseholdMaxCount = 1u << 14u;

using ImplHouseholdPool = // (
	srat::HandlePool<csim::Household, ImplHouseholdData>
; // )

static
auto impl_household_pool() -> ImplHouseholdPool &
{
	static ImplHouseholdPool sPool = (
		ImplHouseholdPool::create(skImplHouseholdMaxCount, "household")
	);
	return sPool;
}

// every live household, in creation order
static
auto impl_households() -> std::vector<csim::Household> &
{
	static std::vector<csim::Household> sHouseholds {};
	return sHouseholds;
}

static
auto impl_household_data(
	csim::Household const household
) -> ImplHouseholdData &
{
	ImplHouseholdData * const data = impl_household_pool().get(household);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- household
// -----------------------------------------------------------------------------

auto csim::household_create(
	HouseholdCreateInfo const & createInfo,
	std::source_location const loc
) -> Household
{
	SRAT_ASSERT(createInfo.food <= skHouseholdFoodMax);
	Household const household = impl_household_pool().allocate(
		ImplHouseholdData {
			.name = createInfo.name,
			.home = createInfo.home,
			.channel = createInfo.channel,
			.members = {},
			.leader = entt::null,
			.food = createInfo.food,
		},
		loc
	);
	impl_households().emplace_back(household);
	return household;
}

auto csim::household_destroy(Household const household) -> void
{
	std::erase_if(
		impl_households(),
		[household](Household const live) { return live.id == household.id; }
	);
	impl_household_pool().free(household);
}

auto csim::household_valid(Household const household) -> bool
{
	return impl_household_pool().valid(household);
}

auto csim::households() -> srat::slice<Household const>
{
	std::vector<Household> const & live = impl_households();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::household_name(Household const household) -> std::string_view
{
	return impl_household_data(household).name;
}

auto csim::household_home(Household const household) -> WorldSite
{
	return impl_household_data(household).home;
}

auto csim::household_bed_area(Household const household) -> ZoneRegion
{
	std::optional<ZoneRegion> const bedroom = (
		world_site_area_of_role(
			household_home(household),
			WorldSiteAreaRole::Bedroom
		)
	);
	return bedroom.value_or(household_home_area(household));
}

auto csim::household_home_area(Household const household) -> ZoneRegion
{
	srat::slice<WorldSiteArea const> const areas = (
		world_site_areas(impl_household_data(household).home)
	);
	SRAT_ASSERT(areas.size() > 0u);
	return areas[0].region;
}

auto csim::household_channel(Household const household) -> CommsChannel
{
	return impl_household_data(household).channel;
}

// -----------------------------------------------------------------------------
// -- household members
// -----------------------------------------------------------------------------

auto csim::household_member_add(
	Household const household,
	entt::entity const member
) -> void
{
	ImplHouseholdData & data = impl_household_data(household);
	SRAT_ASSERT(!std::ranges::contains(data.members, member));
	data.members.emplace_back(member);
}

auto csim::household_members(
	Household const household
) -> srat::slice<entt::entity const>
{
	std::vector<entt::entity> const & members = (
		impl_household_data(household).members
	);
	if (members.empty()) { return {}; }
	return { members.data(), members.size() };
}

auto csim::household_leader(Household const household) -> entt::entity
{
	return impl_household_data(household).leader;
}

// -----------------------------------------------------------------------------
// -- household food
// -----------------------------------------------------------------------------

auto csim::household_food(Household const household) -> u32
{
	return impl_household_data(household).food;
}

// food there is room for, per member
static constexpr u32 skImplHouseholdFoodPerMember = 4u;

auto csim::household_food_max(Household const household) -> u32
{
	u32 const members = static_cast<u32>(household_members(household).size());
	return std::max(
		skHouseholdFoodMax,
		members * skImplHouseholdFoodPerMember
	);
}

auto csim::household_food_store(
	Household const household,
	u32 const count
) -> u32
{
	ImplHouseholdData & data = impl_household_data(household);
	u32 const stored = std::min(
		count,
		household_food_max(household) - data.food
	);
	data.food += stored;
	return stored;
}

auto csim::household_food_take(Household const household) -> bool
{
	ImplHouseholdData & data = impl_household_data(household);
	if (data.food == 0u) { return false; }
	data.food -= 1u;
	return true;
}

// -----------------------------------------------------------------------------
// -- household leader
// -----------------------------------------------------------------------------

auto csim::households_leader_choose(
	HouseholdsLeaderChooseInfo const & chooseInfo
) -> void
{
	u64 const tick = chooseInfo.timestamp.tick;
	std::vector<Household> const & live = impl_households();
	for (usize order = 0u; order < live.size(); ++order) {
		// -- once a day, or when there is none yet
		ImplHouseholdData & data = impl_household_data(live[order]);
		bool const newDay = tick % skCalendarTicksPerDay == 0u;
		bool const missing = data.leader == entt::null;
		if (!newDay && !missing) { continue; }
		if (data.members.empty()) { continue; }

		// -- pick a member at random
		// keyed by creation order, as handle ids depend on allocation history
		SampleStream stream = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = chooseInfo.worldSeed,
				.time = tick,
				.entity = order,
				.tag = hash_tag("household-leader"),
			}
		);
		u32 const index = (
			stream.nextU32Range(
				0u,
				static_cast<u32>(data.members.size())
			)
		);
		data.leader = data.members[index];
	}
}

auto csim::households_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 1> const sections {{
		schedule_section_write<Household>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "household-leader-choose",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				households_leader_choose(
					HouseholdsLeaderChooseInfo {
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
