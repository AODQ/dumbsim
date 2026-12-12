#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>

// -----------------------------------------------------------------------------
// -- door
// -----------------------------------------------------------------------------
// doors closing off a site, which those with a key lock and unlock

namespace csim
{
	struct Door {
		u64 id;

		auto operator<=>(Door const &) const = default;
	};

	struct DoorData {
		ZonePosition tile;
		// what it closes off
		WorldSite site;
		bool lockable;
		bool locked;
	};

	// finds every door of every site, once the world is built, homes locked
	auto doors_create() -> void;

	auto doors_clear() -> void;

	// every door, in the order found
	[[nodiscard]]
	auto doors() -> srat::slice<Door const>;

	[[nodiscard]]
	auto door_data(Door const door) -> DoorData const &;

	// returns the door on the tile, if any
	[[nodiscard]]
	auto door_at(ZonePosition const & position) -> std::optional<Door>;

	// returns every door of the site
	[[nodiscard]]
	auto site_doors(WorldSite const site) -> srat::slice<Door const>;

	// returns true if every lockable door of the site is locked
	[[nodiscard]]
	auto site_locked(WorldSite const site) -> bool;

	auto door_lock_set(Door const door, bool const locked) -> void;

	// locks or unlocks every lockable door of the site
	auto site_lock_set(WorldSite const site, bool const locked) -> void;

	// returns true if the character carries a key to the site
	[[nodiscard]]
	auto character_has_key(
		entt::registry const & registry,
		entt::entity const character,
		WorldSite const site
	) -> bool;

	// someone finding a door locked
	struct DoorAttempt {
		Door door;
		entt::entity character;
		CalendarTimestamp timestamp;
	};

	// every time anyone found a door locked, oldest first
	[[nodiscard]]
	auto door_attempts() -> srat::slice<DoorAttempt const>;

	struct DoorPassInfo {
		entt::registry & registry;
		entt::entity character;
		ZonePosition from;
		ZonePosition to;
		CalendarTimestamp timestamp;
	};

	// returns true if the character may step from one tile to the next,
	//   unlocking a door it has the key to and noting it when it can't
	[[nodiscard]]
	auto door_pass(DoorPassInfo const & passInfo) -> bool;

	// lets the character lock up behind it, or not, once through a door
	auto door_passed(DoorPassInfo const & passInfo) -> void;
}
