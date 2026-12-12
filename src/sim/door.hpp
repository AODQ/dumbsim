#pragma once

#include <sim/calendar.hpp>
#include <sim/path.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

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
		// what it closes off, the first of every site it leads into
		WorldSite site;
		std::vector<WorldSite> sites;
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

	// what decides whether someone heading somewhere plans around it
	struct DoorRouteInfo {
		entt::registry const * registry;
		entt::entity character;
		// where it is headed
		std::optional<WorldSite> destination;
		// where it is, which it can leave and come back to
		std::optional<WorldSite> origin;
		CalendarTimestamp timestamp;
	};

	// returns true if the destination posts that it is closed, which anyone
	//   but those inside or with a key plans around
	[[nodiscard]]
	auto door_route_shut(DoorRouteInfo const & routeInfo) -> bool;

	// returns a route filter leaving out locked doors it would only pass
	//   through and can't open, the info outliving the route search
	[[nodiscard]]
	auto door_route_filter(DoorRouteInfo const & routeInfo) -> PathDoorFilter;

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
	//   unlocking a door it is inside of or has the key to, and noting it when
	//   it can't
	[[nodiscard]]
	auto door_pass(DoorPassInfo const & passInfo) -> bool;

	// lets the character lock up behind it, or not, once through a door
	auto door_passed(DoorPassInfo const & passInfo) -> void;

	// lets people lock up before going to sleep or forget to, managers open up
	//   and lock up, and those who found a door locked go somewhere else
	auto doors_upkeep(
		entt::registry & registry,
		CalendarTimestamp const now
	) -> void;

	// adds the door system to the schedule
	auto doors_schedule_add(Schedule const schedule) -> void;
}
