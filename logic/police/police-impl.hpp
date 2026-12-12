#pragma once

#include <police/police.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- police state
// -----------------------------------------------------------------------------
// shared between the police sources only

namespace csim::logic
{
	struct ImplPoliceState {
		std::vector<PolicePerson> people {};
		std::vector<PoliceCase> cases {};
		std::vector<PoliceOfficer> officers {};
		// the case each pair works, by pair index
		std::vector<u32> pairCases {};
		PoliceTally tally {};
	};

	[[nodiscard]]
	auto impl_police() -> ImplPoliceState &;

	// counts someone held running from a scene
	auto impl_police_tally_arrest() -> void;
}
