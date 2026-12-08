#pragma once

#include <sim/calendar.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <source_location>

// -----------------------------------------------------------------------------
// -- comms channel
// -----------------------------------------------------------------------------
// a channel is a remote group conversation that characters post messages to
// and read from, such as a family, a friend group or a public board
//
// messages posted during a tick become readable once committed, and are kept
// as a permanent log

namespace csim
{
	struct CommsChannel { u64 id; };

	struct CommsChannelCreateInfo {
		char const * debugName;
	};

	[[nodiscard]]
	auto comms_channel_create(
		CommsChannelCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> CommsChannel;

	auto comms_channel_destroy(CommsChannel const channel) -> void;

	[[nodiscard]]
	auto comms_channel_valid(CommsChannel const channel) -> bool;

	// adds a member who reads from the channel's next committed message
	auto comms_channel_member_add(
		CommsChannel const channel,
		entt::entity const member
	) -> void;

	auto comms_channel_member_remove(
		CommsChannel const channel,
		entt::entity const member
	) -> void;

	[[nodiscard]]
	auto comms_channel_member_contains(
		CommsChannel const channel,
		entt::entity const member
	) -> bool;

	// returns every member, in the order they joined
	[[nodiscard]]
	auto comms_channel_members(
		CommsChannel const channel
	) -> srat::slice<entt::entity const>;
}

// -----------------------------------------------------------------------------
// -- comms message
// -----------------------------------------------------------------------------

namespace csim
{
	enum struct CommsMessageKind : u8 {
		// join the sender at a place and time
		Invitation,
		// work done in exchange for a reward
		Offer,
		// asking for help, money or a favor
		Request,
		// news, gossip or warnings
		Announcement,
		// a reply to an earlier message in the same channel
		Response,
	};

	// index of a message within its channel
	using CommsMessageIndex = u32;

	static constexpr CommsMessageIndex skCommsMessageSentinel = UINT32_MAX;

	struct CommsMessage {
		CommsMessageKind kind;
		entt::entity sender;
		// timestamp the message was posted on
		CalendarTimestamp timestamp;
		// message being replied to, or skCommsMessageSentinel
		CommsMessageIndex replyTo;
		// kind specific contents
		srat::array<u64, 4> payload;
	};
}

// -----------------------------------------------------------------------------
// -- comms post
// -----------------------------------------------------------------------------
// posting only queues a message, which keeps posting safe from any worker,
// committing then moves every queued message into its channel

namespace csim
{
	// workers at or above this can't post
	static constexpr u32 skCommsWorkerMax = 64u;

	struct CommsPostInfo {
		CommsChannel channel;
		CommsMessage message;
		// index of the posting worker, from executor_worker_index
		u32 worker;
	};

	auto comms_post(CommsPostInfo const & postInfo) -> void;

	// moves every queued message into its channel, ordered by tick, sender
	// and contents so the order never depends on which worker posted
	auto comms_commit() -> void;
}

// -----------------------------------------------------------------------------
// -- comms read
// -----------------------------------------------------------------------------

namespace csim
{
	// returns every committed message, the channel's full log
	[[nodiscard]]
	auto comms_channel_messages(
		CommsChannel const channel
	) -> srat::slice<CommsMessage const>;

	// returns the committed messages the member hasn't read yet, and marks
	// them as read
	auto comms_channel_read(
		CommsChannel const channel,
		entt::entity const member
	) -> srat::slice<CommsMessage const>;
}
