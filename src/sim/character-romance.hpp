#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/conversation.hpp>
#include <sim/memory-persona.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentRomance, CharacterComponentMemory and bonds, only while
//   settling flirts, which runs alone
// reads
//   SpeechAction, CharacterComponentHearing, CharacterComponentMemory,
//   CharacterComponentPersonality, CharacterComponentConversation

// -----------------------------------------------------------------------------
// -- character romance
// -----------------------------------------------------------------------------
// who could fall for whom, and how easily, and flirting with them
//
// word of who is seeing whom gets around in conversation, believed as much
//   as the teller is trusted, and whoever comes to believe its partner is
//   seeing someone else confronts them, who denies it, truthfully or not,
//   admits it and leaves, or confesses and asks to be forgiven
//
// a flirt is said in conversation to someone the speaker fancies, who flirts
//   back if it fancies them too and spurns them otherwise, which is held back
//   by being committed to someone else, the more so the more loyal, and never
//   done in front of a partner

namespace csim
{
	struct CharacterComponentMemory;

	// chemistry is at most this, either way
	static constexpr i32 skCharacterChemistryMax = 40;

	// returns true if the one could ever be attracted to the other, which for
	//   now is anyone of the other sex
	[[nodiscard]]
	auto character_romance_possible(
		entt::registry const & registry,
		entt::entity const from,
		entt::entity const to
	) -> bool;

	// returns how attracted the one is to the other for no reason but who they
	//   are, which attraction settles back to, from -40 to 40
	// always the same, and not the same both ways
	// 0 when the one could never be attracted to the other
	[[nodiscard]]
	auto character_chemistry(
		entt::registry const & registry,
		entt::entity const from,
		entt::entity const to
	) -> i32;

	struct CharacterRomanceMeetInfo {
		entt::registry const & registry;
		entt::entity character;
		entt::entity other;
		// whoever the character takes the other to be
		MemoryPersona persona;
		CalendarTimestamp timestamp;
	};

	// lets the character feel the chemistry it has with someone it meets for
	//   the first time, which its attraction to them settles back to
	auto character_romance_meet(
		CharacterRomanceMeetInfo const & meetInfo,
		CharacterComponentMemory & memory
	) -> void;

	// the last flirt with someone
	struct CharacterFlirt {
		entt::entity who;
		CalendarTimestamp at;
		// flirted back
		bool returned;
	};

	// the last time someone was asked to take things further
	struct CharacterProposal {
		entt::entity who;
		RomanceStage stage;
		CalendarTimestamp at;
		bool accepted;
	};

	// the last time someone was accused of seeing someone else
	struct CharacterAccusation {
		entt::entity who;
		CalendarTimestamp at;
	};

	struct CharacterComponentRomance {
		// with each person flirted with, the last time
		std::vector<CharacterFlirt> flirts;
		// to each person proposed to, the last time
		std::vector<CharacterProposal> proposals;
		// of each person accused, the last time
		std::vector<CharacterAccusation> accusations;

		[[nodiscard]]
		auto flirt(entt::entity const other) const -> CharacterFlirt const *;

		auto flirtRecord(CharacterFlirt const & flirt) -> void;

		[[nodiscard]]
		auto proposal(
			entt::entity const other
		) const -> CharacterProposal const *;

		auto proposalRecord(CharacterProposal const & proposal) -> void;

		[[nodiscard]]
		auto accusation(
			entt::entity const other
		) const -> CharacterAccusation const *;

		auto accusationRecord(CharacterAccusation const & accusation) -> void;

		// forgets every last flirt, proposal and accusation, so that history
		//   made up when building the world holds nobody back
		auto forget() -> void;
	};

	// returns the furthest the character wants to go with the other, if
	//   anywhere, which may skip stages
	// attraction alone makes for flings, the less romantic the sooner, while
	//   the liking and respect built up over time make for something lasting,
	//   so that a long friendship can go straight to marriage
	// committed to someone else, it takes much more attraction, the more so
	//   the more loyal, and never goes past dating or a fling
	[[nodiscard]]
	auto character_romance_desire(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other
	) -> std::optional<RomanceStage>;

	struct CharacterProposalPick {
		entt::entity who;
		RomanceStage stage;
	};

	// returns whom in the conversation the speaker asks to take things
	//   further, and how far, if it wants more than they have
	[[nodiscard]]
	auto character_propose_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<CharacterProposalPick>;

	// returns how the character answers being asked to go that far
	[[nodiscard]]
	auto character_propose_answer(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const proposer,
		RomanceStage const stage
	) -> CommunicationKind;

	// returns whom in the conversation the speaker flirts with, if it fancies
	//   anyone enough and feels like it, or entt::null
	[[nodiscard]]
	auto character_flirt_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> entt::entity;

	// returns how the character answers someone flirting with it, flirting
	//   back or spurning them
	[[nodiscard]]
	auto character_flirt_answer(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const flirter
	) -> CommunicationKind;

	// returns how content the character is with someone, from its respect
	//   above all, liking and attraction, less how irritated it is
	[[nodiscard]]
	auto character_romance_satisfaction(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other
	) -> i32;

	// returns whom in the conversation the speaker breaks up with, someone
	//   past flirting it is so unhappy with that its loyalty no longer holds,
	//   or entt::null
	[[nodiscard]]
	auto character_breakup_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> entt::entity;

	// returns who the speaker tells its conversation is seeing whom, an
	//   affair above all, if it feels like passing anything on
	[[nodiscard]]
	auto character_romance_gossip_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<CommunicationContent>;

	// returns the accusation the speaker puts to its partner in the
	//   conversation, having come to believe they are seeing someone else
	[[nodiscard]]
	auto character_accuse_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<ConversationQuestion>;

	// returns how the accused answers: denying it, truthfully or not,
	//   admitting it and leaving, or confessing and asking to be forgiven
	[[nodiscard]]
	auto character_accuse_answer(
		entt::registry const & registry,
		entt::entity const accused,
		entt::entity const accuser,
		CommunicationContent const & accusation
	) -> CommunicationContent;

	struct CharactersRomanceInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
	};

	// lets the speaker and whoever it says it to take in a line of romance,
	//   along with anyone who heard it if it carried, a line said with no
	//   range carrying to nobody else
	auto character_romance_said(
		entt::registry & registry,
		SpeechAction const & action,
		CalendarTimestamp const now
	) -> void;

	// lets everyone flirting and proposing on the last tick, and anyone who
	//   heard it go well, take in how it went
	auto characters_romance_settle(
		CharactersRomanceInfo const & romanceInfo
	) -> void;

	// ends flirting neither of the two wants anything more from after a few
	//   days of it, once a night
	auto characters_romance_fade(
		CharactersRomanceInfo const & romanceInfo
	) -> void;

	// adds settling flirts and proposals, and fading, to the schedule
	auto characters_romance_schedule_add(Schedule const schedule) -> void;
}
