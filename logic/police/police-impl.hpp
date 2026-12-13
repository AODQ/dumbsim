#pragma once

#include <police/police.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- police state
// -----------------------------------------------------------------------------
// shared between the police sources only

namespace csim::logic
{
	// what a question on the records line was asked for
	enum struct ImplPoliceWaitKind : u8 {
		// who lives, and who works, at the scene
		SceneResidents,
		SceneStaff,
		// the person of the name
		Person,
		// who lives where someone says they were, to ask about them
		AlibiResidents,
		// someone an officer knows who fits the persona
		Acquaintance,
	};

	// a question waiting on the records line
	struct ImplPoliceWait {
		u32 ticket;
		u32 caseId;
		ImplPoliceWaitKind kind;
		// who it is about, if anyone
		u32 person { skPoliceNone };
		// what is already known of their looks
		CharacterTraits looks {};
	};

	struct ImplPoliceState {
		std::vector<ImplPoliceWait> waits {};
		std::vector<PolicePerson> people {};
		std::vector<PoliceCase> cases {};
		std::vector<PoliceOfficer> officers {};
		// the case each pair works, by pair index
		std::vector<u32> pairCases {};
		PoliceTally tally {};
		// how many live in town, from the station, 0 until first heard
		u32 population { 0u };
	};

	[[nodiscard]]
	auto impl_police() -> ImplPoliceState &;

	// counts someone held running from a scene
	auto impl_police_tally_arrest() -> void;

	// returns true if the person lives or works at the scene, as far as the
	//   case knows
	[[nodiscard]]
	auto impl_police_belongs_there(
		PoliceCase const & policeCase,
		u32 const person
	) -> bool;
}
