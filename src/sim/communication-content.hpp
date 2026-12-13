#pragma once

#include <sim/bond.hpp>
#include <sim/calendar.hpp>
#include <sim/memory-report.hpp>
#include <sim/memory-tie.hpp>
#include <sim/memory-whereabouts.hpp>
#include <sim/public-hours.hpp>
#include <sim/transit.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- communication content
// -----------------------------------------------------------------------------
// what is being communicated, independent of whether it is spoken in person or
//   sent through a comms channel

namespace csim
{
	enum struct CommunicationKind : u8 {
		// -- social
		Greet,
		SmallTalk,
		// passes on something seen or heard about
		Gossip,
		// says what someone thinks of someone else
		Opinion,
		// makes up with the addressee
		Apologize,
		Farewell,
		// would rather not talk to the addressee
		Rebuff,
		Argue,
		// asks the addressee something
		Question,
		// what the addressee of a question has to say
		Answer,
		// brings up where the speaker was
		Account,
		// asks the addressee to join a cult
		Recruit,
		// tells the addressee when the cult meets
		Gathering,
		// calls out the addressee
		Shout,
		// tells the addressee to stop staring
		Confront,
		// flirts with the addressee
		Flirt,
		// flirts back at whoever flirted
		FlirtBack,
		// turns down whoever flirted
		Spurn,
		// asks the addressee to take things as far as the romance stage
		Propose,
		// says yes to whoever proposed
		ProposalYes,
		// says no to whoever proposed
		ProposalNo,
		// ends things with the addressee
		BreakUp,
		// passes on who is seeing whom, in the report
		RomanceGossip,
		// asks the addressee whether it is seeing the one in the report
		Accuse,
		// says it isn't, which may be a lie
		Deny,
		// says it is, and leaves
		Admit,
		// says it is, and asks to be forgiven
		Confess,

		// -- requests
		// asks the addressee to step out of the sender's way
		MakeWay,
		// asking for help, money or a favor
		Request,

		// -- plans
		// join the sender at a place and time
		Invitation,
		// agrees to a plan
		Accept,
		// turns down a plan
		Decline,
		// work done in exchange for a reward
		Offer,
		// asks a depot to deliver to the place
		Order,

		// -- information
		// news, gossip or warnings
		Announcement,
		// a reply to an earlier communication
		Response,
		// how long a vehicle leaving the depot should take for its lap
		TransitLap,
		// when a building is open to the public
		Hours,

		// -- police
		// tells the police about a crime, over the tip line
		PoliceReport,
		// one officer telling its partner something over the radio
		Radio,
		// an officer and whoever it talks to, out loud, in the police's kind
		Police,

		// -- city hall
		// asks city hall's records line something, and its answer
		RecordsRequest,
		RecordsAnswer,
	};

	// a place and a window of time, for plans
	struct CommunicationPlan {
		ZoneRegion region;
		CalendarTimestamp start;
		CalendarTimestamp end;

		auto operator<=>(CommunicationPlan const &) const = default;
	};

	// what the first actor of a report thinks of the second, or of something
	//   else
	struct CommunicationOpinion {
		MemoryTieKind kind;
		i8 strength;
		// what it is about, unless it is a person
		MemorySubject about {};

		auto operator<=>(CommunicationOpinion const &) const = default;
	};

	// about how long a lap of the line takes
	struct CommunicationTransitLap {
		TransitLine line;
		CalendarDuration time;

		auto operator<=>(CommunicationTransitLap const &) const = default;
	};

	enum struct CommunicationAnswer : u8 {
		Told,
		// doesn't know or remember
		Ignorant,
		// none of your business
		Refused,
	};

	// something asked, and what was answered
	struct CommunicationQuestion {
		MemoryTopic topic {};
		CommunicationAnswer answer {};
		// what the favorite or faith is
		MemorySubject subject {};
		// isn't true, only for debugging and the liar itself
		bool lie { false };

		auto operator<=>(CommunicationQuestion const &) const = default;
	};

	enum struct CommunicationPoliceKind : u8 {
		// seen happening right now
		Live,
		// found out about afterwards
		Past,
		// naming who the teller thinks did it
		Accusation,
		// between officers
		Radio,

		// -- out loud, an officer and whoever it talks to
		Knock,
		AskId,
		ShowId,
		RefuseId,
		// what was seen about the place around the time
		AskSeen,
		Saw,
		SawNothing,
		// where the one asked, or the one named, was at the time
		AskWhere,
		Where,
		DontKnow,
		WontSay,
		// what the one named looks like, and who they are close to
		AskDescribe,
		Describe,
		AskRelatives,
		Relatives,
		// who looks like the looks, and whether anyone like them was seen
		AskWhoLike,
		Named,
		AskSeenLike,
	};

	// what the police are told, and what officers tell each other
	struct CommunicationPolice {
		CommunicationPoliceKind kind {};
		// the case it is about, for the radio
		u32 caseId { UINT32_MAX };
		// the note on the case that was said, for the radio
		u32 note { UINT32_MAX };
		// the crime it is really about, only for debugging
		u32 debugCrime { UINT32_MAX };
		// the teller won't give a name
		bool anonymous { false };
		// how many more people than the one named, out loud
		u8 others { 0u };
		// what the teller made out of the looks of whoever did it, and how
		//   sure of them it is, apart from how sure it is of who it was, the
		//   first actor of the report, when named
		CharacterTraits looks {};
		u8 looksConfidence { 0u };
		u8 suspectedConfidence { 0u };
		bool faceSeen { false };

		auto operator<=>(CommunicationPolice const &) const = default;
	};

	struct CommunicationContent {
		CommunicationKind kind;
		// only for plan kinds, empty otherwise
		CommunicationPlan plan;
		// only for gossip and opinions, empty otherwise
		MemoryReport report {};
		// only for opinions, empty otherwise
		CommunicationOpinion opinion {};
		// only for laps, empty otherwise
		CommunicationTransitLap lap {};
		// only for hours, empty otherwise
		PublicHours hours {};
		// only for questions and answers, which tell whose whereabouts and when
		//   in the report
		CommunicationQuestion question {};
		// only for proposals and their answers, how far things are to go
		RomanceStage romance {};
		// only for orders, where to deliver
		WorldSite site {};
		// only for police reports and the radio
		CommunicationPolice police {};

		auto operator<=>(CommunicationContent const &) const = default;
	};
}
