#pragma once

#include <sim/character-burglary.hpp>
#include <sim/character-crime-talk.hpp>
#include <sim/crime-investigation.hpp>
#include <sim/crime.hpp>
#include <sim/schedule.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// one system, serial: inclinations drift, thieves go about it, and victims
//   find out and think about who did it

// -----------------------------------------------------------------------------
// -- character crime
// -----------------------------------------------------------------------------
// crime as a whole

namespace csim
{
	// adds the crime system to the schedule
	auto characters_crime_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
