#include <sim/crime-plan.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// cautiousness from which thieves look around, peek in, and keep an eye on a
//   house for days first
static constexpr u32 skImplCrimePlanLooks = 30u;
static constexpr u32 skImplCrimePlanPeeks = 40u;
static constexpr u32 skImplCrimePlanCases = 50u;

// inclination from which those who don't keep an eye on a house first pick its
//   lock, and how sure they must be for it
static constexpr u32 skImplCrimePlanPicks = 70u;
static constexpr u8 skImplCrimePlanPickSure = 80u;

// how sure someone ordinary must be to go ahead, and anyone at the least and
//   the most
static constexpr i32 skImplCrimePlanNeededUsual = 70;
static constexpr i32 skImplCrimePlanNeededLeast = 15;
static constexpr i32 skImplCrimePlanNeededMost = 95;

// how sure a resident out, asleep or unaccounted for makes the thief
static constexpr u32 skImplCrimePlanOut = 100u;
static constexpr u32 skImplCrimePlanAsleep = 85u;
static constexpr u32 skImplCrimePlanUnknown = 35u;

// adds a step leading to the one after it, or nowhere when it fails
static
auto impl_crime_plan_add(
	csim::CrimePlan & plan,
	csim::CrimePlanStepKind const kind,
	u8 const confidence = 0u
) -> void
{
	u8 const next = static_cast<u8>(plan.steps.size() + 1u);
	plan.steps.emplace_back(
		csim::CrimePlanStep {
			.kind = kind,
			.next = next,
			.otherwise = csim::skCrimePlanAbandon,
			.confidence = confidence,
		}
	);
}

// returns the index of the step of the kind
static
auto impl_crime_plan_index(
	csim::CrimePlan const & plan,
	csim::CrimePlanStepKind const kind
) -> u8
{
	auto const it = std::ranges::find(plan.steps, kind, &csim::CrimePlanStep::kind);
	return static_cast<u8>(it - plan.steps.begin());
}

// -----------------------------------------------------------------------------
// -- crime plan
// -----------------------------------------------------------------------------

auto csim::crime_plan_make(CrimePlanMakeInfo const & makeInfo) -> CrimePlan
{
	using Kind = CrimePlanStepKind;
	CrimePlan plan {};
	u32 const cautious = makeInfo.cautiousness;

	// -- sure enough to go ahead, the bolder the less
	i32 const needed = (
		skImplCrimePlanNeededUsual
		+ (static_cast<i32>(cautious) - 50)
		- (static_cast<i32>(makeInfo.inclination) - 50)
	);
	plan.needed = static_cast<u8>(
		std::clamp(needed, skImplCrimePlanNeededLeast, skImplCrimePlanNeededMost)
	);

	// -- in a store, unseen
	if (makeInfo.target == CrimePlanTarget::Store) {
		impl_crime_plan_add(plan, Kind::Approach);
		impl_crime_plan_add(plan, Kind::LookAround);
		impl_crime_plan_add(plan, Kind::Take);
		impl_crime_plan_add(plan, Kind::Leave);
		plan.steps.back().next = skCrimePlanDone;
		plan.current = 0u;
		return plan;
	}

	// -- outside a door, with a look round first by the careful
	if (makeInfo.target == CrimePlanTarget::Parcel) {
		impl_crime_plan_add(plan, Kind::Approach);
		if (cautious >= skImplCrimePlanLooks) {
			impl_crime_plan_add(plan, Kind::LookAround);
		}
		impl_crime_plan_add(plan, Kind::Take);
		impl_crime_plan_add(plan, Kind::Leave);
		plan.steps.back().next = skCrimePlanDone;
		plan.current = 0u;
		return plan;
	}

	// -- or in a home, found and watched first by the careful
	bool const cases = cautious >= skImplCrimePlanCases;
	if (makeInfo.target == CrimePlanTarget::Home) {
		impl_crime_plan_add(plan, Kind::FindHome);
		if (cases) { impl_crime_plan_add(plan, Kind::Case); }
	}
	impl_crime_plan_add(plan, Kind::Approach);
	if (cautious >= skImplCrimePlanLooks) {
		impl_crime_plan_add(plan, Kind::LookAround);
	}
	if (cautious >= skImplCrimePlanPeeks) { impl_crime_plan_add(plan, Kind::Peek); }

	// -- trying the door, and picking its lock if it is locked
	bool const picks = (
		cases || makeInfo.inclination >= skImplCrimePlanPicks
	);
	impl_crime_plan_add(plan, Kind::TryDoor);
	if (picks) {
		impl_crime_plan_add(
			plan,
			Kind::PickLock,
			cases ? u8 { 0u } : skImplCrimePlanPickSure
		);
	}
	impl_crime_plan_add(plan, Kind::Enter);
	impl_crime_plan_add(plan, Kind::Take);
	impl_crime_plan_add(plan, Kind::Leave);
	plan.steps.back().next = skCrimePlanDone;

	// -- an open door needs no picking
	u8 const tries = impl_crime_plan_index(plan, Kind::TryDoor);
	u8 const enters = impl_crime_plan_index(plan, Kind::Enter);
	plan.steps[tries].next = enters;
	if (picks) { plan.steps[tries].otherwise = static_cast<u8>(tries + 1u); }
	plan.current = 0u;
	return plan;
}

auto csim::crime_plan_step(CrimePlan const & plan) -> CrimePlanStep const *
{
	if (plan.current >= plan.steps.size()) { return nullptr; }
	return &plan.steps[plan.current];
}

auto csim::crime_plan_has(
	CrimePlan const & plan,
	CrimePlanStepKind const kind
) -> bool
{
	return std::ranges::contains(plan.steps, kind, &CrimePlanStep::kind);
}

auto csim::crime_plan_advance(
	CrimePlan & plan,
	bool const worked,
	u32 const confidence,
	CalendarTimestamp const now
) -> void
{
	CrimePlanStep const * const step = crime_plan_step(plan);
	if (!step) { return; }
	plan.current = worked ? step->next : step->otherwise;
	plan.since = now;
	plan.ticks = 0u;

	// -- steps it isn't sure enough for count as failed
	while (plan.current < plan.steps.size()) {
		CrimePlanStep const & next = plan.steps[plan.current];
		if (confidence >= next.confidence) { return; }
		plan.current = next.otherwise;
	}
}

auto csim::crime_plan_confidence(
	HouseBelief const & belief,
	CalendarTimestamp const at
) -> u32
{
	std::vector<entt::entity> const & residents = belief.residents();
	if (residents.empty()) { return skImplCrimePlanUnknown; }
	HouseOutlook const outlook = belief.outlookAt(at);
	if (outlook.home > 0u) { return 0u; }
	u32 const total = (
		outlook.out * skImplCrimePlanOut
		+ outlook.asleep * skImplCrimePlanAsleep
		+ outlook.unknown * skImplCrimePlanUnknown
	);
	return total / static_cast<u32>(residents.size());
}
