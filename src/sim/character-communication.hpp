#pragma once

#include <sim/calendar.hpp>
#include <sim/public-hours.hpp>
#include <sim/communication-content.hpp>
#include <sim/comms.hpp>
#include <sim/executor.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- character communication
// -----------------------------------------------------------------------------
// how a character reacts to communication directed at it, whether spoken in
//   person or read from a comms channel

namespace csim
{
	enum struct CharacterCommunicationMedium : u8 {
		Spoken,
		Channel,
	};

	struct CharacterCommunicationReactInfo {
		entt::registry & registry;
		entt::entity character;
		CommunicationContent content;
		entt::entity sender;
		CharacterCommunicationMedium medium;
		// where the sender spoke from, for spoken communication
		ZonePosition senderPosition;
		// where the communication came from, for channel communication
		CommsChannel channel;
		CommsMessageIndex message;
		CalendarTimestamp timestamp;
		u64 worldSeed;
		// index of the reacting worker, from executor_worker_index
		u32 worker;
	};

	// what the character wants to write back to a message read in a channel
	struct CharacterCommunicationReply {
		CommunicationContent content;
		CommsMessageIndex replyTo;
	};

	// reacts to a single communication, only ever changing the character's
	// own state and posting spoken replies
	// returns what to write back, for channel communication, which takes time
	//   on the phone, so is left for the caller to write
	auto character_communication_react(
		CharacterCommunicationReactInfo const & reactInfo
	) -> std::optional<CharacterCommunicationReply>;
}

// -----------------------------------------------------------------------------
// -- character phone
// -----------------------------------------------------------------------------
// reading and writing messages takes a few ticks each, one after the other,
//   while the character can still walk about but sees and hears far less
//
// a session starts when the character checks its channels, with a read for
//   each channel holding something unread and a write for anything it wants
//   to say. messages that arrive meanwhile are read before the phone goes
//   away, so others can keep a back and forth going

namespace csim
{
	enum struct CharacterPhoneStepKind : u8 {
		Read,
		Write,
	};

	struct CharacterPhoneStep {
		CharacterPhoneStepKind kind;
		CommsChannel channel;
		// what is written, unused for reads
		CommunicationContent content;
		CommsMessageIndex replyTo;
	};

	// how the step under way turned out
	enum struct CharacterPhoneOutcome : u8 {
		// still under way
		Pending,
		Done,
		// -- the step can't be done, and is dropped
		// the channel no longer exists
		ChannelGone,
		// the character is no longer in the channel
		NotMember,
		// -- the phone goes away and every step left is dropped
		// someone started talking to the character
		Interrupted,
		// fell asleep or passed out
		Unconscious,
		// on the phone for long enough
		TimedOut,
	};

	// ticks it takes to read one channel, and to write one message
	static constexpr CalendarDuration skCharacterPhoneReadTime { 2u };
	static constexpr CalendarDuration skCharacterPhoneWriteTime { 4u };

	// longest the phone stays out
	static constexpr CalendarDuration skCharacterPhoneSessionMax { 20u };

	// how much of sight and hearing is left while on the phone, in percent
	static constexpr i32 skCharacterPhoneSightPercent = 50;
	static constexpr i32 skCharacterPhoneHearingPercent = 20;

	// how phone use went so far, for debugging and balancing
	struct CharacterPhoneTally {
		u32 sessions;
		u32 reads;
		u32 writes;
		// steps that couldn't be done
		u32 failures;
		u32 interruptions;
		u32 timeouts;
		u64 ticks;
	};
}

// -----------------------------------------------------------------------------
// -- character comms
// -----------------------------------------------------------------------------
// characters checking their comms channels every so often


namespace csim
{
	struct CharacterComponentComms {
		// when the character next checks its channels
		CalendarTimestamp nextCheck;
		// the hours of buildings it has read about, one for each
		std::vector<PublicHours> hours;

		// -- phone
		// steps left, the first under way, empty while the phone is away
		std::vector<CharacterPhoneStep> steps {};
		// messages other systems have the character write, which take the
		//   phone out at once if it is away
		std::vector<CharacterPhoneStep> outbox {};
		// when the step under way is done
		CalendarTimestamp stepDone {};
		// when the phone goes away, whatever is left
		CalendarTimestamp sessionEnd {};
		// who interrupted it, held against them once they are known
		entt::entity interrupter { entt::null };
		CalendarTimestamp interruptedAt {};
		// how the last step that wasn't pending turned out
		CharacterPhoneOutcome outcome { CharacterPhoneOutcome::Pending };
		CharacterPhoneTally tally {};
	};

	// has the character write the message on its phone, as soon as it can
	// returns false when it has no phone
	auto character_phone_send(
		entt::registry & registry,
		entt::entity const character,
		CommsChannel const channel,
		CommunicationContent const & content
	) -> bool;

	// returns true if the character is on its phone
	[[nodiscard]]
	auto character_phone_busy(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// returns the percentage of a distance that a character on the phone
	//   notices things within, 100 for anyone else
	[[nodiscard]]
	auto character_phone_sight_percent(
		entt::registry const & registry,
		entt::entity const character
	) -> i32;

	[[nodiscard]]
	auto character_phone_hearing_percent(
		entt::registry const & registry,
		entt::entity const character
	) -> i32;

	struct CharactersCommsReadInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// starts a phone session for every character due a check, and moves every
	//   session on by a tick
	auto characters_comms_read(
		CharactersCommsReadInfo const & readInfo
	) -> void;

	// adds the comms reading system to the schedule
	auto characters_comms_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
