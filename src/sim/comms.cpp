#include <sim/comms.hpp>

#include <core/core-multi-vector.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplCommsChannelData {
	char const * debugName;
	// REVIEW each member and their first unread message, in order of joining
	csim::MultiVector<entt::entity, csim::CommsMessageIndex> members;
	std::vector<csim::CommsMessage> messages;
};

static constexpr u32 skImplCommsChannelMaxCount = 1u << 14u;

using ImplCommsChannelPool = // (
	srat::HandlePool<csim::CommsChannel, ImplCommsChannelData>
; // )

static
auto impl_comms_channel_pool() -> ImplCommsChannelPool &
{
	static ImplCommsChannelPool sPool = (
		ImplCommsChannelPool::create(
			skImplCommsChannelMaxCount,
			"comms-channel"
		)
	);
	return sPool;
}

static
auto impl_comms_channel_data(
	csim::CommsChannel const channel
) -> ImplCommsChannelData &
{
	ImplCommsChannelData * const data = (
		impl_comms_channel_pool().get(channel)
	);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// REVIEW returns the member's row within the channel, or the member count if
// REVIEW the entity isn't a member
static
auto impl_comms_channel_member_index(
	ImplCommsChannelData const & data,
	entt::entity const member
) -> usize
{
	srat::slice<entt::entity const> const members = (
		data.members.column<entt::entity>()
	);
	auto const it = std::ranges::find(members, member);
	return static_cast<usize>(it - members.begin());
}

// -----------------------------------------------------------------------------
// -- comms channel
// -----------------------------------------------------------------------------

auto csim::comms_channel_create(
	CommsChannelCreateInfo const & createInfo,
	std::source_location const loc
) -> CommsChannel
{
	return impl_comms_channel_pool().allocate(
		ImplCommsChannelData {
			.debugName = createInfo.debugName,
			.members = {},
			.messages = {},
		},
		loc
	);
}

auto csim::comms_channel_destroy(CommsChannel const channel) -> void
{
	impl_comms_channel_pool().free(channel);
}

auto csim::comms_channel_valid(CommsChannel const channel) -> bool
{
	return impl_comms_channel_pool().valid(channel);
}

auto csim::comms_channel_member_add(
	CommsChannel const channel,
	entt::entity const member
) -> void
{
	ImplCommsChannelData & data = impl_comms_channel_data(channel);
	SRAT_ASSERT(
		impl_comms_channel_member_index(data, member) == data.members.size()
	);
	data.members.emplaceBack(
		member,
		static_cast<CommsMessageIndex>(data.messages.size())
	);
}

auto csim::comms_channel_member_remove(
	CommsChannel const channel,
	entt::entity const member
) -> void
{
	ImplCommsChannelData & data = impl_comms_channel_data(channel);
	usize const index = impl_comms_channel_member_index(data, member);
	SRAT_ASSERT(index < data.members.size());
	data.members.erase(index);
}

auto csim::comms_channel_member_contains(
	CommsChannel const channel,
	entt::entity const member
) -> bool
{
	ImplCommsChannelData const & data = impl_comms_channel_data(channel);
	return impl_comms_channel_member_index(data, member) < data.members.size();
}

auto csim::comms_channel_members(
	CommsChannel const channel
) -> srat::slice<entt::entity const>
{
	ImplCommsChannelData const & data = impl_comms_channel_data(channel);
	return data.members.column<entt::entity>();
}

// -----------------------------------------------------------------------------
// -- comms post
// -----------------------------------------------------------------------------

struct ImplCommsPending {
	csim::CommsChannel channel;
	csim::CommsMessage message;
};

using ImplCommsPendingQueues = // (
	srat::array<std::vector<ImplCommsPending>, csim::skCommsWorkerMax>
; // )

// REVIEW one queue per worker, each only touched by its own worker until
// REVIEW committed
static
auto impl_comms_pending_queues() -> ImplCommsPendingQueues &
{
	static ImplCommsPendingQueues sQueues {};
	return sQueues;
}

// REVIEW returns true if `a` is committed before `b`
static
auto impl_comms_pending_before(
	ImplCommsPending const & a,
	ImplCommsPending const & b
) -> bool
{
	// -- REVIEW compare message contents
	csim::CommsMessage const & ma = a.message;
	csim::CommsMessage const & mb = b.message;
	if (ma.timestamp != mb.timestamp) { return ma.timestamp < mb.timestamp; }
	u32 const senderA = entt::to_integral(ma.sender);
	u32 const senderB = entt::to_integral(mb.sender);
	if (senderA != senderB) { return senderA < senderB; }
	if (ma.kind != mb.kind) { return ma.kind < mb.kind; }
	if (ma.replyTo != mb.replyTo) { return ma.replyTo < mb.replyTo; }
	for (usize index = 0u; index < ma.payload.size(); ++index) {
		if (ma.payload[index] != mb.payload[index]) {
			return ma.payload[index] < mb.payload[index];
		}
	}

	// -- REVIEW identical messages to different channels
	// REVIEW their order only matters per channel, any total order is fine
	return a.channel.id < b.channel.id;
}

auto csim::comms_post(CommsPostInfo const & postInfo) -> void
{
	SRAT_ASSERT(postInfo.worker < skCommsWorkerMax);
	impl_comms_pending_queues()[postInfo.worker].emplace_back(
		ImplCommsPending {
			.channel = postInfo.channel,
			.message = postInfo.message,
		}
	);
}

auto csim::comms_commit() -> void
{
	// -- REVIEW gather every queue
	ImplCommsPendingQueues & queues = impl_comms_pending_queues();
	std::vector<ImplCommsPending> pending;
	for (std::vector<ImplCommsPending> & queue : queues) {
		pending.insert(pending.end(), queue.begin(), queue.end());
		queue.clear();
	}

	// -- REVIEW append in a worker independent order
	std::ranges::sort(pending, impl_comms_pending_before);
	for (ImplCommsPending const & post : pending) {
		if (!comms_channel_valid(post.channel)) { continue; }
		impl_comms_channel_data(post.channel).messages.emplace_back(
			post.message
		);
	}
}

// -----------------------------------------------------------------------------
// -- comms read
// -----------------------------------------------------------------------------

auto csim::comms_channel_messages(
	CommsChannel const channel
) -> srat::slice<CommsMessage const>
{
	std::vector<CommsMessage> const & messages = (
		impl_comms_channel_data(channel).messages
	);
	if (messages.empty()) { return {}; }
	return { messages.data(), messages.size() };
}

auto csim::comms_channel_read(
	CommsChannel const channel,
	entt::entity const member
) -> srat::slice<CommsMessage const>
{
	ImplCommsChannelData & data = impl_comms_channel_data(channel);
	usize const index = impl_comms_channel_member_index(data, member);
	SRAT_ASSERT(index < data.members.size());

	// -- REVIEW everything from the cursor, then move it to the end
	CommsMessageIndex & cursor = (
		data.members.column<CommsMessageIndex>()[index]
	);
	usize const begin = cursor;
	usize const end = data.messages.size();
	cursor = static_cast<CommsMessageIndex>(end);
	if (begin == end) { return {}; }
	return { data.messages.data() + begin, end - begin };
}
