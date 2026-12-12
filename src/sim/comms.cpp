#include <sim/comms.hpp>

#include <core/core-multi-vector.hpp>
#include <core/core-post-log.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplCommsChannelData {
	std::string name;
	csim::CommsChannelKind kind;
	bool open;
	// members and their first unread message, in joining order
	csim::MultiVector<entt::entity, csim::CommsMessageIndex> members;
	std::vector<csim::CommsMessage> messages;
};

static constexpr u32 skImplCommsChannelMaxCount = 1u << 16u;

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

// every live channel, in creation order
static
auto impl_comms_channels() -> std::vector<csim::CommsChannel> &
{
	static std::vector<csim::CommsChannel> sChannels {};
	return sChannels;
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

// returns the member's row, or the member count if not a member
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
	CommsChannel const channel = impl_comms_channel_pool().allocate(
		ImplCommsChannelData {
			.name = createInfo.name,
			.kind = createInfo.kind,
			.open = createInfo.open,
			.members = {},
			.messages = {},
		},
		loc
	);
	impl_comms_channels().emplace_back(channel);
	return channel;
}

auto csim::comms_channel_destroy(CommsChannel const channel) -> void
{
	std::erase_if(
		impl_comms_channels(),
		[channel](CommsChannel const live) { return live.id == channel.id; }
	);
	impl_comms_channel_pool().free(channel);
}

auto csim::comms_channel_name(CommsChannel const channel) -> std::string_view
{
	return impl_comms_channel_data(channel).name;
}

auto csim::comms_channel_kind(
	CommsChannel const channel
) -> CommsChannelKind
{
	return impl_comms_channel_data(channel).kind;
}

auto csim::comms_channel_open(CommsChannel const channel) -> bool
{
	return impl_comms_channel_data(channel).open;
}

auto csim::comms_channels() -> srat::slice<CommsChannel const>
{
	std::vector<CommsChannel> const & channels = impl_comms_channels();
	if (channels.empty()) { return {}; }
	return { channels.data(), channels.size() };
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

// every message posted to any channel
static
auto impl_comms_post_log() -> csim::PostLog<ImplCommsPending> &
{
	static csim::PostLog<ImplCommsPending> sLog {};
	return sLog;
}

// returns true if `a` commits before `b`
static
auto impl_comms_pending_before(
	ImplCommsPending const & a,
	ImplCommsPending const & b
) -> bool
{
	// -- compare message contents
	csim::CommsMessage const & ma = a.message;
	csim::CommsMessage const & mb = b.message;
	if (ma.timestamp != mb.timestamp) { return ma.timestamp < mb.timestamp; }
	u32 const senderA = entt::to_integral(ma.sender);
	u32 const senderB = entt::to_integral(mb.sender);
	if (senderA != senderB) { return senderA < senderB; }
	if (ma.content != mb.content) { return ma.content < mb.content; }
	if (ma.replyTo != mb.replyTo) { return ma.replyTo < mb.replyTo; }

	// -- tie break on channel
	return a.channel.id < b.channel.id;
}

auto csim::comms_post(CommsPostInfo const & postInfo) -> void
{
	impl_comms_post_log().post(
		postInfo.worker,
		ImplCommsPending {
			.channel = postInfo.channel,
			.message = postInfo.message,
		}
	);
}

auto csim::comms_commit() -> void
{
	// -- commit in order, then hand each message to its channel
	srat::slice<ImplCommsPending const> const committed = (
		impl_comms_post_log().commit(impl_comms_pending_before)
	);
	for (ImplCommsPending const & post : committed) {
		if (!comms_channel_valid(post.channel)) { continue; }
		impl_comms_channel_data(post.channel).messages.emplace_back(
			post.message
		);
	}
}

auto csim::comms_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 2> const sections {{
		schedule_section_write<CommsChannel>(),
		schedule_section_write<CommsMessage>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "comms-commit",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const &) { comms_commit(); },
		}
	);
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

auto csim::comms_channel_unread(
	CommsChannel const channel,
	entt::entity const member
) -> srat::slice<CommsMessage const>
{
	ImplCommsChannelData const & data = impl_comms_channel_data(channel);
	usize const index = impl_comms_channel_member_index(data, member);
	SRAT_ASSERT(index < data.members.size());
	usize const begin = data.members.column<CommsMessageIndex>()[index];
	usize const end = data.messages.size();
	if (begin == end) { return {}; }
	return { data.messages.data() + begin, end - begin };
}

auto csim::comms_channel_read(
	CommsChannel const channel,
	entt::entity const member
) -> srat::slice<CommsMessage const>
{
	ImplCommsChannelData & data = impl_comms_channel_data(channel);
	usize const index = impl_comms_channel_member_index(data, member);
	SRAT_ASSERT(index < data.members.size());

	// -- return unread messages and mark them read
	CommsMessageIndex & cursor = (
		data.members.column<CommsMessageIndex>()[index]
	);
	usize const begin = cursor;
	usize const end = data.messages.size();
	cursor = static_cast<CommsMessageIndex>(end);
	if (begin == end) { return {}; }
	return { data.messages.data() + begin, end - begin };
}
