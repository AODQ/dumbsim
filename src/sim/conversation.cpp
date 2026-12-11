#include <sim/conversation.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplConversationData {
	csim::ConversationKind kind;
	csim::MemoryEvent event;
	csim::CalendarTimestamp started;
	csim::ConversationFootprint footprint;
	// in joining order
	std::vector<entt::entity> participants;
	// index into participants of whose turn it is
	usize turnIndex;
	u32 turnCount;
	// when the next turn may begin
	csim::CalendarTimestamp turnDue;
	std::optional<csim::ConversationQuestion> question {};
	bool rumorAsked { false };
};

static constexpr u32 skImplConversationMaxCount = 1u << 14u;

using ImplConversationPool = // (
	srat::HandlePool<csim::Conversation, ImplConversationData>
; // )

static
auto impl_conversation_pool() -> ImplConversationPool &
{
	static ImplConversationPool sPool = (
		ImplConversationPool::create(skImplConversationMaxCount, "conversation")
	);
	return sPool;
}

// every live conversation, in creation order
static
auto impl_conversations_active() -> std::vector<csim::Conversation> &
{
	static std::vector<csim::Conversation> sActive {};
	return sActive;
}

static
auto impl_conversation_data(
	csim::Conversation const conversation
) -> ImplConversationData &
{
	ImplConversationData * const data = (
		impl_conversation_pool().get(conversation)
	);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- conversation
// -----------------------------------------------------------------------------

auto csim::conversation_create(
	ConversationCreateInfo const & createInfo,
	std::source_location const loc
) -> Conversation
{
	Conversation const conversation = impl_conversation_pool().allocate(
		ImplConversationData {
			.kind = ConversationKind::Talk,
			.event = { 0u },
			.started = createInfo.timestamp,
			.footprint = createInfo.footprint,
			.participants = {},
			.turnIndex = 0u,
			.turnCount = 0u,
			.turnDue = createInfo.firstTurnDue,
		},
		loc
	);
	impl_conversations_active().emplace_back(conversation);
	return conversation;
}

auto csim::conversation_destroy(Conversation const conversation) -> void
{
	std::erase_if(
		impl_conversations_active(),
		[conversation](Conversation const active) {
			return active.id == conversation.id;
		}
	);
	impl_conversation_pool().free(conversation);
}

auto csim::conversation_valid(Conversation const conversation) -> bool
{
	return impl_conversation_pool().valid(conversation);
}

auto csim::conversations_active() -> srat::slice<Conversation const>
{
	std::vector<Conversation> const & active = impl_conversations_active();
	if (active.empty()) { return {}; }
	return { active.data(), active.size() };
}

auto csim::conversation_started(
	Conversation const conversation
) -> CalendarTimestamp
{
	return impl_conversation_data(conversation).started;
}

auto csim::conversation_kind(
	Conversation const conversation
) -> ConversationKind
{
	return impl_conversation_data(conversation).kind;
}

auto csim::conversation_kind_set(
	Conversation const conversation,
	ConversationKind const kind
) -> void
{
	impl_conversation_data(conversation).kind = kind;
}

auto csim::conversation_event(
	Conversation const conversation
) -> MemoryEvent
{
	return impl_conversation_data(conversation).event;
}

auto csim::conversation_event_set(
	Conversation const conversation,
	MemoryEvent const event
) -> void
{
	impl_conversation_data(conversation).event = event;
}

auto csim::conversation_footprint(
	Conversation const conversation
) -> ConversationFootprint
{
	return impl_conversation_data(conversation).footprint;
}

auto csim::conversation_footprint_set(
	Conversation const conversation,
	ConversationFootprint const & footprint
) -> void
{
	impl_conversation_data(conversation).footprint = footprint;
}

auto csim::conversation_center_doubled(
	Conversation const conversation
) -> i32v2
{
	ImplConversationData const & data = impl_conversation_data(conversation);
	return data.footprint.bounds.min + data.footprint.bounds.max;
}

// -----------------------------------------------------------------------------
// -- conversation participants
// -----------------------------------------------------------------------------

auto csim::conversation_enter(
	Conversation const conversation,
	entt::entity const character
) -> void
{
	ImplConversationData & data = impl_conversation_data(conversation);
	SRAT_ASSERT(!std::ranges::contains(data.participants, character));
	data.participants.emplace_back(character);
}

auto csim::conversation_exit(
	Conversation const conversation,
	entt::entity const character
) -> void
{
	ImplConversationData & data = impl_conversation_data(conversation);

	// -- remove, keeping the joining order of the rest
	auto const it = std::ranges::find(data.participants, character);
	SRAT_ASSERT(it != data.participants.end());
	usize const index = static_cast<usize>(it - data.participants.begin());
	data.participants.erase(it);

	// -- keep the turn with the same participant
	if (index < data.turnIndex) { data.turnIndex -= 1u; }
	if (data.turnIndex >= data.participants.size()) { data.turnIndex = 0u; }
}

auto csim::conversation_participants(
	Conversation const conversation
) -> srat::slice<entt::entity const>
{
	std::vector<entt::entity> const & participants = (
		impl_conversation_data(conversation).participants
	);
	if (participants.empty()) { return {}; }
	return { participants.data(), participants.size() };
}

// -----------------------------------------------------------------------------
// -- conversation turns
// -----------------------------------------------------------------------------

auto csim::conversation_question(
	Conversation const conversation
) -> std::optional<ConversationQuestion>
{
	return impl_conversation_data(conversation).question;
}

auto csim::conversation_question_set(
	Conversation const conversation,
	std::optional<ConversationQuestion> const & question
) -> void
{
	impl_conversation_data(conversation).question = question;
}

auto csim::conversation_rumor_asked(Conversation const conversation) -> bool
{
	return impl_conversation_data(conversation).rumorAsked;
}

auto csim::conversation_rumor_asked_set(
	Conversation const conversation
) -> void
{
	impl_conversation_data(conversation).rumorAsked = true;
}

auto csim::conversation_turn_speaker(
	Conversation const conversation
) -> entt::entity
{
	ImplConversationData const & data = impl_conversation_data(conversation);
	if (data.participants.empty()) { return entt::null; }
	return data.participants[data.turnIndex];
}

auto csim::conversation_turn_advance(
	Conversation const conversation,
	CalendarTimestamp const due
) -> void
{
	ImplConversationData & data = impl_conversation_data(conversation);
	SRAT_ASSERT(!data.participants.empty());
	data.turnIndex = (data.turnIndex + 1u) % data.participants.size();
	data.turnCount += 1u;
	data.turnDue = due;
}

auto csim::conversation_turn_restart(
	Conversation const conversation,
	entt::entity const speaker,
	CalendarTimestamp const due
) -> void
{
	ImplConversationData & data = impl_conversation_data(conversation);
	auto const it = std::ranges::find(data.participants, speaker);
	SRAT_ASSERT(it != data.participants.end());
	data.turnIndex = static_cast<usize>(it - data.participants.begin());
	data.turnCount = 0u;
	data.turnDue = due;
}

auto csim::conversation_turn_count(Conversation const conversation) -> u32
{
	return impl_conversation_data(conversation).turnCount;
}

auto csim::conversation_turn_due(
	Conversation const conversation
) -> CalendarTimestamp
{
	return impl_conversation_data(conversation).turnDue;
}
