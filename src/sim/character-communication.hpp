#pragma once

#include <sim/calendar.hpp>
#include <sim/public-hours.hpp>
#include <sim/communication-content.hpp>
#include <sim/comms.hpp>
#include <sim/executor.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>

#include <entt/entity/registry.hpp>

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

	// reacts to a single communication, only ever changing the character's
	// own state and posting replies
	auto character_communication_react(
		CharacterCommunicationReactInfo const & reactInfo
	) -> void;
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
	};

	struct CharactersCommsReadInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// lets every character due a check read and react to its channels
	auto characters_comms_read(
		CharactersCommsReadInfo const & readInfo
	) -> void;

	// adds the comms reading system to the schedule
	auto characters_comms_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
