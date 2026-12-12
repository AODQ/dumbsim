#include <sim/memory-event.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static constexpr u32 skImplMemoryEventMaxCount = 1u << 16u;

using ImplMemoryEventPool = // (
	srat::HandlePool<csim::MemoryEvent, csim::MemoryEventCreateInfo>
; // )

static
auto impl_memory_event_pool() -> ImplMemoryEventPool &
{
	static ImplMemoryEventPool sPool = (
		ImplMemoryEventPool::create(skImplMemoryEventMaxCount, "memory-event")
	);
	return sPool;
}

// every live event, in the order they happened
static
auto impl_memory_events() -> std::vector<csim::MemoryEvent> &
{
	static std::vector<csim::MemoryEvent> sEvents {};
	return sEvents;
}

// -----------------------------------------------------------------------------
// -- memory action
// -----------------------------------------------------------------------------

auto csim::memory_action_category(
	MemoryAction const action
) -> MemoryActionCategory
{
	switch (action) {
		case MemoryAction::Conversation:
		case MemoryAction::Argument:
		case MemoryAction::Opinion:
		case MemoryAction::Cohabitation:
		case MemoryAction::Friction:
		case MemoryAction::StoodUp:
		case MemoryAction::Lateness:
		case MemoryAction::Upbringing:
		case MemoryAction::History:
		case MemoryAction::ContactShared:
		case MemoryAction::Invited:
		case MemoryAction::Flirt:
		case MemoryAction::Proposal:
		case MemoryAction::BreakUp:
		case MemoryAction::Cheating:
		case MemoryAction::Rebuff:
		case MemoryAction::Interruption:
		case MemoryAction::Banter:
		case MemoryAction::Taste:
		case MemoryAction::Impression:
		case MemoryAction::Lie:
		case MemoryAction::Cult:
		case MemoryAction::Drunk:
		case MemoryAction::PassedOut:
		case MemoryAction::Presence:
		case MemoryAction::Worship:
		case MemoryAction::Victory:
		case MemoryAction::Defeat:
		case MemoryAction::Reconciliation:
		case MemoryAction::Stare:
		case MemoryAction::Stalk:
		case MemoryAction::Prowl:
			return MemoryActionCategory::Social;
		case MemoryAction::Punch:
			return MemoryActionCategory::Assault;
		case MemoryAction::Stab:
		case MemoryAction::ShotWithGun:
			return MemoryActionCategory::Murder;
		case MemoryAction::Theft:
		case MemoryAction::BreakIn:
			return MemoryActionCategory::Theft;
	}
	return MemoryActionCategory::Social;
}

auto csim::memory_action_valence(
	MemoryAction const action
) -> MemoryActionValence
{
	switch (action) {
		case MemoryAction::Conversation:
		case MemoryAction::Opinion:
		case MemoryAction::Cohabitation:
			return MemoryActionValence::Neutral;
		case MemoryAction::Reconciliation:
		case MemoryAction::Victory:
		case MemoryAction::ContactShared:
		case MemoryAction::Invited:
			return MemoryActionValence::Good;
		case MemoryAction::Upbringing:
		case MemoryAction::History:
		case MemoryAction::Flirt:
		case MemoryAction::Proposal:
		case MemoryAction::Rebuff:
		case MemoryAction::Banter:
		case MemoryAction::Taste:
		case MemoryAction::Impression:
		case MemoryAction::Presence:
		case MemoryAction::Worship:
			return MemoryActionValence::Neutral;
		case MemoryAction::Defeat:
		case MemoryAction::StoodUp:
		case MemoryAction::Lateness:
		case MemoryAction::BreakUp:
		case MemoryAction::Cheating:
			return MemoryActionValence::Bad;
		case MemoryAction::Argument:
		case MemoryAction::Friction:
		case MemoryAction::Interruption:
		case MemoryAction::Lie:
		case MemoryAction::Cult:
		case MemoryAction::Drunk:
		case MemoryAction::PassedOut:
		case MemoryAction::Stare:
		case MemoryAction::Stalk:
		case MemoryAction::Prowl:
		case MemoryAction::Punch:
		case MemoryAction::Stab:
		case MemoryAction::ShotWithGun:
		case MemoryAction::Theft:
		case MemoryAction::BreakIn:
			return MemoryActionValence::Bad;
	}
	return MemoryActionValence::Neutral;
}

auto csim::memory_action_notability(MemoryAction const action) -> u8
{
	switch (action) {
		case MemoryAction::Conversation: return 5u;
		case MemoryAction::Argument: return 60u;
		case MemoryAction::Opinion: return 5u;
		case MemoryAction::Cohabitation: return 5u;
		case MemoryAction::Friction: return 5u;
		case MemoryAction::StoodUp: return 50u;
		case MemoryAction::Lateness: return 20u;
		case MemoryAction::Upbringing: return 5u;
		case MemoryAction::History: return 5u;
		case MemoryAction::ContactShared: return 10u;
		case MemoryAction::Invited: return 10u;
		case MemoryAction::Flirt: return 30u;
		case MemoryAction::Proposal: return 50u;
		case MemoryAction::BreakUp: return 60u;
		case MemoryAction::Cheating: return 80u;
		case MemoryAction::Impression: return 5u;
		case MemoryAction::Taste: return 5u;
		case MemoryAction::Banter: return 5u;
		case MemoryAction::Rebuff: return 5u;
		case MemoryAction::Interruption: return 5u;
		case MemoryAction::Lie: return 60u;
		case MemoryAction::Cult: return 70u;
		case MemoryAction::Drunk: return 45u;
		case MemoryAction::PassedOut: return 70u;
		case MemoryAction::Stare: return 5u;
		case MemoryAction::Stalk: return 100u;
		case MemoryAction::Prowl: return 90u;
		case MemoryAction::Presence: return 5u;
		case MemoryAction::Worship: return 5u;
		case MemoryAction::Victory: return 30u;
		case MemoryAction::Defeat: return 30u;
		case MemoryAction::Reconciliation: return 40u;
		case MemoryAction::Theft: return 120u;
		case MemoryAction::BreakIn: return 140u;
		case MemoryAction::Punch: return 160u;
		case MemoryAction::Stab: return 250u;
		case MemoryAction::ShotWithGun: return 250u;
	}
	return 0u;
}

// -----------------------------------------------------------------------------
// -- memory event
// -----------------------------------------------------------------------------

auto csim::memory_event_create(
	MemoryEventCreateInfo const & createInfo,
	std::source_location const loc
) -> MemoryEvent
{
	SRAT_ASSERT(createInfo.actorCount <= skMemoryEventActorsMax);
	MemoryEvent const event = (
		impl_memory_event_pool().allocate(createInfo, loc)
	);
	impl_memory_events().emplace_back(event);
	return event;
}

auto csim::memory_event_valid(MemoryEvent const event) -> bool
{
	return impl_memory_event_pool().valid(event);
}

auto csim::memory_event_info(
	MemoryEvent const event
) -> MemoryEventCreateInfo const &
{
	MemoryEventCreateInfo const * const info = (
		impl_memory_event_pool().get(event)
	);
	SRAT_ASSERT(info != nullptr);
	return *info;
}

auto csim::memory_event_destroy(MemoryEvent const event) -> void
{
	std::erase(impl_memory_events(), event);
	impl_memory_event_pool().free(event);
}

auto csim::memory_events() -> srat::slice<MemoryEvent const>
{
	std::vector<MemoryEvent> const & events = impl_memory_events();
	if (events.empty()) { return {}; }
	return { events.data(), events.size() };
}

auto csim::memory_events_clear() -> void
{
	for (MemoryEvent const event : impl_memory_events()) {
		impl_memory_event_pool().free(event);
	}
	impl_memory_events().clear();
}
