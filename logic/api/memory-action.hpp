#pragma once

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- memory action
// -----------------------------------------------------------------------------
// what happened, as a tree of action, category and valence

namespace csim
{
	enum struct MemoryAction : u8 {
		// -- social
		Conversation,
		Argument,
		// saying what one thinks
		Opinion,
		// living together
		Cohabitation,
		// getting on someone's nerves
		Friction,
		Upbringing,
		// how it has been between people since before anything is remembered
		History,
		// giving someone a way to message directly
		ContactShared,
		// making plans to meet up, or turning them down
		Invited,
		// flirting, and how it went
		Flirt,
		// asking to take things further, and the answer
		Proposal,
		// ending things
		BreakUp,
		// being found out carrying on with someone else
		Cheating,
		// not wanting to talk
		Rebuff,
		// starting to talk to someone busy on the phone
		Interruption,
		// something said in passing
		Banter,
		// liking the same things, or not
		Taste,
		// how someone came across at first
		Impression,
		Victory,
		Defeat,
		Reconciliation,
		// not being there for someone
		StoodUp,
		// not being at work in time
		Lateness,
		// not telling the truth
		Lie,
		// being somewhere
		Presence,
		Worship,
		// being in a cult
		Cult,
		// being seen drunk out of one's mind, or passed out from it
		Drunk,
		PassedOut,
		// staring at someone
		Stare,
		// following someone about, and hanging about a house
		Stalk,
		Prowl,
		// -- violence
		Punch,
		Stab,
		ShotWithGun,
		// -- property
		Theft,
		BreakIn,
	};

	enum struct MemoryActionCategory : u8 {
		Social,
		Assault,
		Murder,
		Theft,
	};

	enum struct MemoryActionValence : u8 {
		Good,
		Neutral,
		Bad,
	};
}
