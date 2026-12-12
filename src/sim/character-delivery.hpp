#pragma once

#include <sim/calendar.hpp>
#include <sim/delivery.hpp>
#include <sim/schedule.hpp>
#include <sim/vehicle.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   DeliveryDepot, Parcel, Vehicle, Occupant, Conversation,
//   CharacterComponentCourier, CharacterComponentAgenda,
//   CharacterComponentInventory, CharacterComponentPosition,
//   CharacterComponentTrail, CharacterComponentPath,
//   CharacterComponentMovement, CharacterComponentIntent,
//   CharacterComponentConversation, CharacterComponentComms
// reads
//   Tile, Household, Workplace, CommsMessage, CharacterComponentJob,
//   CharacterComponentActivity, CharacterComponentHousehold

// -----------------------------------------------------------------------------
// -- character delivery
// -----------------------------------------------------------------------------
// people ordering things, couriers driving them round in vans, and whoever
//   lives there taking them in

namespace csim
{
	enum struct CourierStage : u8 {
		// at the depot, or off work
		Idle,
		// walking out to the van
		ToVan,
		Driving,
		// walking up to a door, and back to the van
		ToDoor,
		ToVanBack,
	};

	struct CharacterComponentCourier {
		CourierStage stage { CourierStage::Idle };
		std::optional<Vehicle> van {};
		// still to drop off, in order, the first being the next
		std::vector<DeliveryOrder> orders {};
		// the sidewalk beside the van where it last pulled up
		ZoneRegion curb {};
		// when the stage began
		CalendarTimestamp since {};
		// where the van stood when it last moved, and when that was
		i32v2 vanAt {};
		CalendarTimestamp vanMoved {};
		// cut the round short, finding no way on
		bool headedBack {};
		// the day it last came back from a round on, if any
		std::optional<u64> roundDay {};
	};

	struct CharactersDeliveryInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u64 worldSeed;
	};

	// takes in orders posted to each depot's channel, and has households,
	//   and someone at each store, order things by phone now and then
	auto characters_delivery_order(
		CharactersDeliveryInfo const & deliveryInfo
	) -> void;

	// takes every courier through its round
	auto characters_delivery_run(
		CharactersDeliveryInfo const & deliveryInfo
	) -> void;

	// has people take in what was left for them outside their door
	auto characters_parcels_collect(
		CharactersDeliveryInfo const & deliveryInfo
	) -> void;

	auto characters_delivery_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
