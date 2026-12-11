#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/faith.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- cult
// -----------------------------------------------------------------------------
// secret circles within a faith, competing with each other for members

namespace csim
{
	struct Cult {
		u64 id;

		auto operator<=>(Cult const &) const = default;
	};

	struct CultMeeting {
		CalendarTimestamp start;
		CalendarTimestamp end;
	};

	// something that happened to a cult, only for debugging
	struct CultNews {
		CalendarTimestamp timestamp;
		std::string text;
		entt::entity member;
		entt::entity other;
	};

	struct CultData {
		std::string name;
		Faith faith;
		// where it meets
		ZoneRegion church;
		entt::entity leader;
		// in joining order, the leader first
		std::vector<entt::entity> members;
		CultMeeting meeting;
		std::vector<CultNews> news;
	};

	struct CultCreateInfo {
		entt::registry & registry;
		std::string name;
		// believes in the faith, and worships where the cult will meet
		entt::entity leader;
		u64 worldSeed;
	};

	auto cult_create(CultCreateInfo const & createInfo) -> Cult;

	// every cult, in creation order
	[[nodiscard]]
	auto cults() -> std::vector<Cult>;

	[[nodiscard]]
	auto cult_data(Cult const cult) -> CultData const &;

	// drops every cult
	auto cults_clear() -> void;
}

// -----------------------------------------------------------------------------
// -- character cult
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharacterComponentCult {
		// zero when not in any
		Cult cult { 0u };
		// how much the leader favors it, and how much it cares, up to 100
		u8 rank { 0u };
		u8 devotion { 0u };
		entt::entity recruiter { entt::null };
		CalendarTimestamp joined {};

		// -- meetings

		// the next one it knows of
		std::optional<CultMeeting> meeting {};
		// whether it means to go, once decided
		std::optional<bool> attends {};
		bool skipsWork { false };
		// who it told about it
		std::vector<entt::entity> told {};

		// -- recruiting

		// who it is trying to win over
		entt::entity target { entt::null };
		CalendarTimestamp targetSince {};
		// when it next looks for someone, and goes after them
		CalendarTimestamp nextTarget {};
		CalendarTimestamp nextFollow {};
		// given up on
		std::vector<entt::entity> tried {};

		// -- who it knows to be in its cult, and in another
		std::vector<entt::entity> fellows {};
		std::vector<entt::entity> rivals {};
	};

	// returns true if the character is trying to win the other over
	[[nodiscard]]
	auto character_cult_after(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other
	) -> bool;

	// returns true if the character knows the other well enough to ask it to
	//   join
	[[nodiscard]]
	auto character_cult_ready(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other
	) -> bool;

	struct CultLine {
		CommunicationContent content;
		entt::entity addressee;
	};

	// returns something for the speaker to say about its cult, if it is among
	//   the right people
	[[nodiscard]]
	auto character_cult_line_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> std::optional<CultLine>;

	struct CharacterCultInviteInfo {
		entt::registry & registry;
		entt::entity recruiter;
		entt::entity target;
		CalendarTimestamp timestamp;
	};

	// lets the target make up its mind about joining
	auto character_cult_invite(
		CharacterCultInviteInfo const & inviteInfo
	) -> void;

	// adds the cult systems to the schedule
	auto characters_cult_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
