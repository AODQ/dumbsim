#pragma once

#include <sim/calendar.hpp>
#include <sim/communication-content.hpp>
#include <sim/conversation.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- speech
// -----------------------------------------------------------------------------
// things said out loud, heard by anyone close enough
// actions posted during a tick are heard on the next tick

namespace csim
{
	struct SpeechAction {
		CommunicationContent content;
		entt::entity speaker;
		// who the action is directed at, or entt::null
		// everyone in range hears it regardless
		entt::entity addressee;
		// zero when not part of a conversation
		Conversation conversation;
		ZonePosition position;
		// hearing distance, in tiles
		u32 range;
		CalendarTimestamp timestamp;
		// how long it takes to say
		CalendarDuration duration;
	};

	struct SpeechPostInfo {
		SpeechAction action;
		// index of the posting worker, from executor_worker_index
		u32 worker;
	};

	auto speech_post(SpeechPostInfo const & postInfo) -> void;

	// moves every queued action into the log
	auto speech_commit() -> void;

	// every committed action, ordered by timestamp
	// only valid until the next commit
	[[nodiscard]]
	auto speech_log() -> srat::slice<SpeechAction const>;

	// committed actions posted at the timestamp
	// only valid until the next commit
	[[nodiscard]]
	auto speech_log_at(
		CalendarTimestamp const timestamp
	) -> srat::slice<SpeechAction const>;

	// removes every committed and queued action
	auto speech_clear() -> void;

	// returns the actions the listener heard on the tick before the timestamp
	[[nodiscard]]
	auto speech_heard(
		ZonePosition const & listener,
		CalendarTimestamp const timestamp
	) -> std::vector<SpeechAction>;

	// returns the log indices of those actions, listening in on one person in
	//   particular from further away if any
	[[nodiscard]]
	auto speech_heard_indices(
		ZonePosition const & listener,
		CalendarTimestamp const timestamp,
		entt::entity const watched = entt::null
	) -> std::vector<u32>;

	// returns true if the action carries to the listener, with nothing solid
	//   in between
	[[nodiscard]]
	auto speech_audible(
		SpeechAction const & action,
		ZonePosition const & listener
	) -> bool;

	// adds the system committing speech to the schedule, after every system
	// that speaks
	auto speech_schedule_add(Schedule const schedule) -> void;
}
