#include <sim/comms.hpp>

#include <doctest/doctest.h>

#include <vector>

static
auto test_channel_create() -> csim::CommsChannel
{
	return csim::comms_channel_create(
		csim::CommsChannelCreateInfo { .name = "test" }
	);
}

static
auto test_message(
	u32 const sender,
	u64 const tick,
	csim::CommunicationKind const kind = csim::CommunicationKind::Announcement
) -> csim::CommsMessage
{
	return csim::CommsMessage {
		.content = { .kind = kind, .plan = {} },
		.sender = entt::entity { sender },
		.timestamp = { tick },
		.replyTo = csim::skCommsMessageSentinel,
	};
}

static
auto test_post(
	csim::CommsChannel const channel,
	csim::CommsMessage const & message,
	u32 const worker
) -> void
{
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = channel,
			.message = message,
			.worker = worker,
		}
	);
}

// returns `tick * 100 + sender` of each message
static
auto test_keys(
	srat::slice<csim::CommsMessage const> const messages
) -> std::vector<u64>
{
	std::vector<u64> keys;
	for (csim::CommsMessage const & message : messages) {
		keys.emplace_back(
			message.timestamp.tick * 100u + entt::to_integral(message.sender)
		);
	}
	return keys;
}

// -----------------------------------------------------------------------------
// -- channel
// -----------------------------------------------------------------------------

TEST_CASE("comms [channel lifetime]") {
	csim::CommsChannel const channel = test_channel_create();
	CHECK(csim::comms_channel_valid(channel));
	csim::comms_channel_destroy(channel);
	CHECK_FALSE(csim::comms_channel_valid(channel));
}

TEST_CASE("comms [members keep the order they joined]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	entt::entity const a { 3u };
	entt::entity const b { 1u };
	entt::entity const c { 2u };

	// act
	csim::comms_channel_member_add(channel, a);
	csim::comms_channel_member_add(channel, b);
	csim::comms_channel_member_add(channel, c);
	csim::comms_channel_member_remove(channel, b);

	// check
	srat::slice<entt::entity const> const members = (
		csim::comms_channel_members(channel)
	);
	REQUIRE(members.size() == 2u);
	CHECK(members[0] == a);
	CHECK(members[1] == c);
	CHECK(csim::comms_channel_member_contains(channel, a));
	CHECK_FALSE(csim::comms_channel_member_contains(channel, b));

	csim::comms_channel_destroy(channel);
}

// -----------------------------------------------------------------------------
// -- post and commit
// -----------------------------------------------------------------------------

TEST_CASE("comms [posts are only visible once committed]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();

	// act
	test_post(channel, test_message(1u, 0u), 0u);

	// check
	CHECK(csim::comms_channel_messages(channel).empty());
	csim::comms_commit();
	CHECK(
		test_keys(csim::comms_channel_messages(channel))
		== std::vector<u64> { 1u }
	);

	csim::comms_channel_destroy(channel);
}

TEST_CASE("comms [commit order doesn't depend on the posting worker]") {
	// arrange
	// same posts, spread across workers differently per channel
	std::vector<csim::CommsMessage> const posts {
		test_message(2u, 5u),
		test_message(1u, 5u),
		test_message(1u, 4u),
		test_message(4u, 5u),
		test_message(3u, 3u),
	};
	csim::CommsChannel const first = test_channel_create();
	csim::CommsChannel const second = test_channel_create();

	// act
	for (usize index = 0u; index < posts.size(); ++index) {
		test_post(first, posts[index], 0u);
		test_post(second, posts[index], static_cast<u32>(index % 4u));
	}
	csim::comms_commit();

	// check
	std::vector<u64> const expected { 303u, 401u, 501u, 502u, 504u };
	CHECK(test_keys(csim::comms_channel_messages(first)) == expected);
	CHECK(test_keys(csim::comms_channel_messages(second)) == expected);

	csim::comms_channel_destroy(first);
	csim::comms_channel_destroy(second);
}

TEST_CASE("comms [same sender and tick are ordered by content]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	test_post(
		channel,
		test_message(1u, 0u, csim::CommunicationKind::Farewell),
		1u
	);
	test_post(
		channel,
		test_message(1u, 0u, csim::CommunicationKind::Greet),
		0u
	);

	// act
	csim::comms_commit();

	// check
	srat::slice<csim::CommsMessage const> const messages = (
		csim::comms_channel_messages(channel)
	);
	REQUIRE(messages.size() == 2u);
	CHECK(messages[0].content.kind == csim::CommunicationKind::Greet);
	CHECK(messages[1].content.kind == csim::CommunicationKind::Farewell);

	csim::comms_channel_destroy(channel);
}

TEST_CASE("comms [posts to a destroyed channel are dropped]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	test_post(channel, test_message(1u, 0u), 0u);
	csim::comms_channel_destroy(channel);

	// act
	csim::comms_commit();

	// check
	CHECK_FALSE(csim::comms_channel_valid(channel));
}

// -----------------------------------------------------------------------------
// -- read
// -----------------------------------------------------------------------------

TEST_CASE("comms [reading returns unread messages once]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	entt::entity const reader { 9u };
	csim::comms_channel_member_add(channel, reader);
	test_post(channel, test_message(1u, 0u), 0u);
	test_post(channel, test_message(1u, 1u), 0u);
	csim::comms_commit();

	// check
	CHECK(
		test_keys(csim::comms_channel_read(channel, reader))
		== std::vector<u64> { 1u, 101u }
	);
	CHECK(csim::comms_channel_read(channel, reader).empty());

	// act
	test_post(channel, test_message(1u, 2u), 0u);
	csim::comms_commit();

	// check
	CHECK(
		test_keys(csim::comms_channel_read(channel, reader))
		== std::vector<u64> { 201u }
	);

	csim::comms_channel_destroy(channel);
}

TEST_CASE("comms [new members only read what follows]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	test_post(channel, test_message(1u, 0u), 0u);
	csim::comms_commit();
	entt::entity const late { 4u };

	// act
	csim::comms_channel_member_add(channel, late);
	test_post(channel, test_message(1u, 1u), 0u);
	csim::comms_commit();

	// check
	CHECK(
		test_keys(csim::comms_channel_read(channel, late))
		== std::vector<u64> { 101u }
	);
	CHECK(csim::comms_channel_messages(channel).size() == 2u);

	csim::comms_channel_destroy(channel);
}

TEST_CASE("comms [members read independently]") {
	// arrange
	csim::CommsChannel const channel = test_channel_create();
	entt::entity const eager { 1u };
	entt::entity const slow { 2u };
	csim::comms_channel_member_add(channel, eager);
	csim::comms_channel_member_add(channel, slow);
	test_post(channel, test_message(3u, 0u), 0u);
	csim::comms_commit();

	// act
	// copied, as slices are only valid until the next commit
	std::vector<u64> const eagerRead = (
		test_keys(csim::comms_channel_read(channel, eager))
	);
	test_post(channel, test_message(3u, 1u), 0u);
	csim::comms_commit();

	// check
	CHECK(eagerRead == std::vector<u64> { 3u });
	CHECK(
		test_keys(csim::comms_channel_read(channel, slow))
		== std::vector<u64> { 3u, 103u }
	);
	CHECK(
		test_keys(csim::comms_channel_read(channel, eager))
		== std::vector<u64> { 103u }
	);

	csim::comms_channel_destroy(channel);
}
