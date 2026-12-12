#pragma once

#include <sim/calendar.hpp>
#include <sim/comms.hpp>
#include <sim/path.hpp>
#include <sim/vehicle.hpp>
#include <sim/workplace.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- delivery streets
// -----------------------------------------------------------------------------
// where vans can drive, and where they stop to drop things off at a place

namespace csim
{
	// where a van pulls up for a place
	struct DeliveryStop {
		// top left tile of the van
		i32v2 at;
		// the sidewalk beside it, to get in and out from
		ZoneRegion curb;
	};

	// finds where vans fit on the roads of the zone, and a stop for every
	//   site, once the world is built
	auto delivery_streets_create(Zone const zone) -> void;

	auto delivery_streets_clear() -> void;

	// returns the zone vans drive in, or a zero id when there is none
	[[nodiscard]]
	auto delivery_streets_zone() -> Zone;

	// returns where a van pulls up for the site, if anywhere
	[[nodiscard]]
	auto delivery_stop_of_site(
		WorldSite const site
	) -> std::optional<DeliveryStop>;

	// returns where to leave things at the site: outside its door for a home,
	//   inside for anywhere else
	[[nodiscard]]
	auto delivery_drop_region(WorldSite const site) -> ZoneRegion;

	// returns the shortest way along the roads from one place a van stands to
	//   another, both ends included, or nothing when there is none
	// keeps clear of vans standing at the given places
	[[nodiscard]]
	auto delivery_route(
		i32v2 const from,
		i32v2 const to,
		srat::slice<i32v2 const> const avoid = {}
	) -> std::vector<i32v2>;
}

// -----------------------------------------------------------------------------
// -- delivery depot
// -----------------------------------------------------------------------------
// where orders come in, and vans wait to take them out

namespace csim
{
	struct DeliveryDepot {
		u64 id;

		auto operator<=>(DeliveryDepot const &) const = default;
	};

	struct DeliveryDepotCreateInfo {
		std::string name;
		Workplace workplace;
		// where vans come out onto the street, and go back in
		DeliveryStop garage;
		u32 vans;
		// where orders are posted to it, a zero id for none
		CommsChannel orders {};
	};

	// creates it with every van inside
	[[nodiscard]]
	auto delivery_depot_create(
		DeliveryDepotCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> DeliveryDepot;

	// forgets every depot and its orders, with nobody in any van
	auto delivery_depots_clear() -> void;

	// every depot, in creation order
	[[nodiscard]]
	auto delivery_depots() -> srat::slice<DeliveryDepot const>;

	[[nodiscard]]
	auto delivery_depot_info(
		DeliveryDepot const depot
	) -> DeliveryDepotCreateInfo const &;

	[[nodiscard]]
	auto delivery_depot_of_workplace(
		Workplace const workplace
	) -> std::optional<DeliveryDepot>;

	// returns the depot closest to the site, if any
	[[nodiscard]]
	auto delivery_depot_nearest(
		WorldSite const site
	) -> std::optional<DeliveryDepot>;

	[[nodiscard]]
	auto delivery_depot_vans(
		DeliveryDepot const depot
	) -> srat::slice<Vehicle const>;

	// hands the driver a van waiting in the depot, if any
	[[nodiscard]]
	auto delivery_van_claim(
		DeliveryDepot const depot,
		entt::entity const driver
	) -> std::optional<Vehicle>;

	// puts the van away in its depot, free for anyone
	auto delivery_van_release(Vehicle const van) -> void;

	// returns who has the van, or entt::null
	[[nodiscard]]
	auto delivery_van_driver(Vehicle const van) -> entt::entity;

	// returns the van the zone is the inside of, if any
	[[nodiscard]]
	auto delivery_van_of_zone(Zone const zone) -> std::optional<Vehicle>;

	// returns true if nothing stands where the van would come out
	[[nodiscard]]
	auto delivery_garage_clear(DeliveryDepot const depot) -> bool;

	// sends the van along the way, to stop at its end
	auto delivery_van_drive(
		Vehicle const van,
		std::vector<i32v2> const & route
	) -> void;

	// returns true once the van stands still at the end of its way
	[[nodiscard]]
	auto delivery_van_arrived(Vehicle const van) -> bool;

	// returns the top left tile of the van where it stands
	[[nodiscard]]
	auto delivery_van_position(Vehicle const van) -> i32v2;

	// sends the van a way to the place around every other vehicle on the
	//   road, returns false when there is none
	auto delivery_van_detour(Vehicle const van, i32v2 const to) -> bool;
}

// -----------------------------------------------------------------------------
// -- delivery orders
// -----------------------------------------------------------------------------
// things asked for, waiting at a depot to be taken out

namespace csim
{
	struct DeliveryOrder {
		WorldSite to;
		CalendarTimestamp placed;
	};

	auto delivery_order_place(
		DeliveryDepot const depot,
		DeliveryOrder const & order
	) -> void;

	// places every order posted to the depot's channel since it last looked
	auto delivery_orders_receive(DeliveryDepot const depot) -> void;

	// puts orders taken out back, to go out first next time
	auto delivery_orders_return(
		DeliveryDepot const depot,
		std::vector<DeliveryOrder> const & orders
	) -> void;

	// orders not yet taken out, oldest first
	[[nodiscard]]
	auto delivery_orders(
		DeliveryDepot const depot
	) -> srat::slice<DeliveryOrder const>;

	// takes out up to as many of the oldest orders, ordered by the way to take
	//   them, each next the closest to the last
	[[nodiscard]]
	auto delivery_orders_take(
		DeliveryDepot const depot,
		u32 const count
	) -> std::vector<DeliveryOrder>;

	// since the start of the game
	struct DeliveryStats {
		u64 ordered;
		// to someone at the door, or left outside it
		u64 handed;
		u64 left;
		// taken back, having found no way to the door
		u64 returned;
	};

	[[nodiscard]]
	auto delivery_stats() -> DeliveryStats &;
}
