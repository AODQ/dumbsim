#pragma once

#include <sim/calendar.hpp>
#include <sim/character-gossip.hpp>
#include <sim/communication-content.hpp>
#include <sim/comms.hpp>
#include <sim/schedule.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentContacts, CharacterComponentMemory, CommsChannel,
//   CharacterComponentAgenda, Venue, CharacterAppointment and bonds, only in
//   the exchange, meetings and friendships, which run alone
// reads
//   SpeechAction, CharacterComponentMemory, CharacterComponentPersonality

// -----------------------------------------------------------------------------
// -- character contacts
// -----------------------------------------------------------------------------
// people a character can message directly, each through a channel only the
//   two of them are in
//
// asking for someone's contact is a question asked in person, which they may
//   turn down, and either way both think differently of each other after

namespace csim
{
	struct CharacterContact {
		entt::entity who;
		// only the two of them are in it
		CommsChannel channel;
		CalendarTimestamp since;
	};

	struct CharacterComponentContacts {
		std::vector<CharacterContact> list;

		// returns the contact for the other, if they are one
		[[nodiscard]]
		auto find(entt::entity const other) const -> CharacterContact const *;
	};

	// returns true if the channel is a direct one between two contacts
	[[nodiscard]]
	auto character_contacts_direct(
		entt::registry const & registry,
		entt::entity const character,
		CommsChannel const channel
	) -> bool;

	// gives the two each other's contact, through a channel of their own,
	//   unless they have it already
	// creates a channel, so only while nothing else runs
	auto character_contacts_add(
		entt::registry & registry,
		entt::entity const a,
		entt::entity const b,
		CalendarTimestamp const now
	) -> void;

	// destroys every channel between contacts and forgets them, for when the
	//   characters are about to go
	auto characters_contacts_clear(entt::registry & registry) -> void;

	// returns whom in the conversation the speaker asks for their contact, the
	//   one it likes or fancies most, if it feels like asking anyone
	[[nodiscard]]
	auto character_contact_ask_pick(
		CharacterGossipPickInfo const & pickInfo
	) -> entt::entity;

	// returns true if the character gives the asker its contact, the more
	//   readily the better it likes them and the more sociable it is
	[[nodiscard]]
	auto character_contact_willing(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const asker
	) -> bool;

	// returns a contact the character messages, if it feels like it, the
	//   better liked the more likely
	[[nodiscard]]
	auto character_contact_chat_pick(
		entt::registry const & registry,
		entt::entity const character,
		CalendarTimestamp const timestamp,
		u64 const worldSeed
	) -> std::optional<CharacterContact>;

	struct CharacterContactInvite {
		CharacterContact contact;
		CommunicationPlan plan;
	};

	// returns a contact to invite out and when and where, if the character
	//   feels like it and has nothing arranged, the better liked the likelier
	[[nodiscard]]
	auto character_contact_invite_pick(
		entt::registry const & registry,
		entt::entity const character,
		CalendarTimestamp const timestamp,
		u64 const worldSeed
	) -> std::optional<CharacterContactInvite>;

	// returns true if the character, being free, goes out with a contact
	//   inviting it, the more readily the better it likes them
	[[nodiscard]]
	auto character_contact_accepts(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const inviter
	) -> bool;

	struct CharactersContactsInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
	};

	// swaps contacts between everyone who was given one on the last tick, and
	//   lets both sides of every answer, yes or no, think differently of each
	//   other
	auto characters_contacts_exchange(
		CharactersContactsInfo const & contactsInfo
	) -> void;

	// settles the plans contacts agreed to over the last tick, with seats for
	//   them and the inviter expecting the other there, and lets an inviter
	//   turned down mind
	auto characters_contacts_meet(
		CharactersContactsInfo const & contactsInfo
	) -> void;

	// makes friends of the two if they like each other enough and know each
	//   other well, and ends their friendship if it went sour
	auto character_friendship_update(
		entt::registry & registry,
		entt::entity const a,
		entt::entity const b,
		CalendarTimestamp const now
	) -> void;

	// makes friends of contacts who like each other enough and know each
	//   other well, and ends friendships gone sour, once a day
	auto characters_contacts_friendships(
		CharactersContactsInfo const & contactsInfo
	) -> void;

	// adds the exchange, meetings and friendships to the schedule
	auto characters_contacts_schedule_add(Schedule const schedule) -> void;
}
