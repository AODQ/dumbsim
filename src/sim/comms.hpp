#pragma once

#include <sim/calendar.hpp>
#include <sim/communication-content.hpp>
#include <sim/schedule.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <source_location>
#include <string_view>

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

	// what a channel is for, so the interface can filter channels
	enum struct CommsChannelKind : u8 {
		// a public or business channel, such as trams or public hours
		Service,
		// a household's family channel
		Home,
		// a direct conversation between two characters
		Direct,
		// two officers talking in each other's ear
		Radio,
	};

	struct CommsChannelCreateInfo {
		// copied, as shown to characters and in the interface
		char const * name;
		CommsChannelKind kind = CommsChannelKind::Service;
		// anyone may post to it, such as a business taking orders, while only
		//   members read it
		bool open { false };
	};

	[[nodiscard]]
	auto comms_channel_create(
		CommsChannelCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> CommsChannel;

	auto comms_channel_destroy(CommsChannel const channel) -> void;

	[[nodiscard]]
	auto comms_channel_valid(CommsChannel const channel) -> bool;

	[[nodiscard]]
	auto comms_channel_name(CommsChannel const channel) -> std::string_view;

	[[nodiscard]]
	auto comms_channel_kind(CommsChannel const channel) -> CommsChannelKind;

	// returns true if anyone may post to it, member or not
	[[nodiscard]]
	auto comms_channel_open(CommsChannel const channel) -> bool;

	// every live channel, in creation order
	[[nodiscard]]
	auto comms_channels() -> srat::slice<CommsChannel const>;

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
	// index of a message within its channel
	using CommsMessageIndex = u32;

	static constexpr CommsMessageIndex skCommsMessageSentinel = UINT32_MAX;

	struct CommsMessage {
		CommunicationContent content;
		entt::entity sender;
		// timestamp the message was posted on
		CalendarTimestamp timestamp;
		// message being replied to, or skCommsMessageSentinel
		CommsMessageIndex replyTo;
	};
}

// -----------------------------------------------------------------------------
// -- comms post
// -----------------------------------------------------------------------------
// posting only queues a message, which keeps posting safe from any worker,
// committing then moves every queued message into its channel

namespace csim
{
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

	// adds the commit system to the schedule, to run at the end of the tick
	auto comms_schedule_add(Schedule const schedule) -> void;
}

// -----------------------------------------------------------------------------
// -- comms read
// -----------------------------------------------------------------------------
// returned slices are only valid until the next commit

namespace csim
{
	// returns every committed message, the channel's full log
	[[nodiscard]]
	auto comms_channel_messages(
		CommsChannel const channel
	) -> srat::slice<CommsMessage const>;

	// returns the committed messages the member hasn't read yet, leaving them
	// unread
	[[nodiscard]]
	auto comms_channel_unread(
		CommsChannel const channel,
		entt::entity const member
	) -> srat::slice<CommsMessage const>;

	// returns the committed messages the member hasn't read yet, and marks
	// them as read
	auto comms_channel_read(
		CommsChannel const channel,
		entt::entity const member
	) -> srat::slice<CommsMessage const>;
}
