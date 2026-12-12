#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>
#include <sim/transit.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   TransitDemand, TransitVehicle, Vehicle, Occupant, Conversation,
//   CharacterComponentTransit, CharacterComponentPosition,
//   CharacterComponentTrail, CharacterComponentPath,
//   CharacterComponentMovement, CharacterComponentConversation
// reads
//   Tile, CommsChannel, CharacterComponentAgenda, CharacterComponentJob
// in order
//   character-transit-count, transit-lines-run, traffic-drive,
//   character-transit-board

// -----------------------------------------------------------------------------
// -- character transit
// -----------------------------------------------------------------------------
// characters riding instead of walking all the way

namespace csim
{
	struct CharacterComponentTransit {
		// where the trip leads, with a zero id when not going anywhere
		ZoneRegion goal {};
		// rides left to take, the first being the next or the one under way
		std::vector<TransitRide> rides {};
		// when it started waiting at a stop, if it is
		std::optional<CalendarTimestamp> waitingSince {};
		CalendarTimestamp waitsUntil {};
		// walks everywhere until then, having given up waiting
		CalendarTimestamp walksUntil {};
	};

	// returns true if the character doesn't feel like taking public transport
	//   to the region that day
	[[nodiscard]]
	auto character_transit_walks(
		entt::entity const character,
		ZoneRegion const region,
		CalendarTimestamp const timestamp
	) -> bool;

	// returns where the character should walk to on its way to the region, or
	//   nothing if it should stay where it is, waiting or riding
	// keeps track of its trip along the way
	[[nodiscard]]
	auto character_transit_direct(
		entt::registry & registry,
		entt::entity const character,
		ZoneRegion const region,
		CalendarTimestamp const timestamp
	) -> std::optional<ZoneRegion>;

	// returns where the character is walking to for now, on its way to the
	//   region
	[[nodiscard]]
	auto character_transit_target(
		entt::registry const & registry,
		entt::entity const character,
		ZoneRegion const region
	) -> ZoneRegion;

	// returns true if the character has time to spare, waiting or riding
	[[nodiscard]]
	auto character_transit_idle(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// since the start of the game
	struct CharactersTransitStats {
		u64 boarded;
		u64 gaveUp;
		u64 leftBehind;
	};

	[[nodiscard]]
	auto characters_transit_stats() -> CharactersTransitStats;

	auto characters_transit_stats_clear() -> void;

	// returns where everyone waiting and riding wants to get on and off
	[[nodiscard]]
	auto characters_transit_demand(
		entt::registry const & registry
	) -> TransitDemand;

	struct CharactersTransitBoardInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// lets people off and on vehicles standing at stops
	auto characters_transit_board(
		CharactersTransitBoardInfo const & boardInfo
	) -> void;

	auto characters_transit_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
