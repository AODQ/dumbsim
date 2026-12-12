#include <sim/crime-plan.hpp>

#include <doctest/doctest.h>

using Kind = csim::CrimePlanStepKind;

TEST_CASE("crime plan [a parcel is grabbed from outside, never broken in for]") {
	// arrange
	csim::CrimePlanMakeInfo const bold {
		.target = csim::CrimePlanTarget::Parcel,
		.cautiousness = 10u,
		.inclination = 80u,
	};
	csim::CrimePlanMakeInfo careful = bold;
	careful.cautiousness = 90u;

	// act
	csim::CrimePlan const quick = csim::crime_plan_make(bold);
	csim::CrimePlan const wary = csim::crime_plan_make(careful);

	// assert
	for (csim::CrimePlan const & plan : { quick, wary }) {
		CHECK(csim::crime_plan_has(plan, Kind::Approach));
		CHECK(csim::crime_plan_has(plan, Kind::Take));
		CHECK_FALSE(csim::crime_plan_has(plan, Kind::Enter));
		CHECK_FALSE(csim::crime_plan_has(plan, Kind::TryDoor));
		CHECK_FALSE(csim::crime_plan_has(plan, Kind::FindHome));
		CHECK(plan.steps.back().next == csim::skCrimePlanDone);
	}

	// -- only the careful look round first
	CHECK_FALSE(csim::crime_plan_has(quick, Kind::LookAround));
	CHECK(csim::crime_plan_has(wary, Kind::LookAround));
}
