#pragma once

#include <sim/conversation.hpp>
#include <sim/zone.hpp>

#include <srat/core-math.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- conversation space
// -----------------------------------------------------------------------------
// room for conversations to stand in

namespace csim
{
	// returns the side length of a group's footprint, in tiles
	[[nodiscard]]
	auto conversation_space_side(
		u32 const participantCount,
		bool const comfortable
	) -> i32;

	struct ConversationSpaceFindInfo {
		Zone zone;
		// twice the position to place the footprint around, exact between tiles
		i32v2 centerDoubled;
		u32 participantCount;
		// a conversation whose footprint may be reused
		Conversation ignore;
	};

	// returns a free footprint for the group near the center
	[[nodiscard]]
	auto conversation_space_find(
		ConversationSpaceFindInfo const & findInfo
	) -> std::optional<ConversationFootprint>;

	struct ConversationSpacePairFindInfo {
		Zone zone;
		// twice the position to stand around, exact between tiles
		i32v2 centerDoubled;
		// a conversation whose footprint may be reused
		Conversation ignore;
	};

	// returns a free footprint of two neighbouring tiles near the center
	[[nodiscard]]
	auto conversation_space_pair_find(
		ConversationSpacePairFindInfo const & findInfo
	) -> std::optional<ConversationFootprint>;

	// returns the conversation reserving the position, or a zero handle
	[[nodiscard]]
	auto conversation_space_reserved(
		ZonePosition const & position
	) -> Conversation;

	// returns the nearest free tile no conversation reserves
	[[nodiscard]]
	auto conversation_space_nearest_unreserved(
		ZonePosition const & position
	) -> std::optional<ZonePosition>;

	// returns where participants can stand, clockwise
	[[nodiscard]]
	auto conversation_space_spots(
		ConversationFootprint const & footprint
	) -> std::vector<ZonePosition>;
}
