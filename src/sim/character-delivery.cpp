#include <sim/character-delivery.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/house.hpp>
#include <sim/household.hpp>
#include <sim/parcel.hpp>
#include <sim/sampler.hpp>
#include <sim/workplace.hpp>

#include <algorithm>
#include <cstdlib>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance in a day of a household ordering something, and of a store's manager
//   ordering stock, and the hours orders come in between
static constexpr f32 skImplDeliveryOrderChance = 0.1f;
static constexpr f32 skImplDeliveryStockChance = 0.6f;
static constexpr u32 skImplDeliveryOrderFrom = 8u;
static constexpr u32 skImplDeliveryOrderUntil = 20u;

// orders a courier takes out at once
static constexpr u32 skImplDeliveryLoad = 20u;

// how long the courier's round is planned ahead for, and how long it tries to
//   reach a door before taking the order back
static constexpr csim::CalendarDuration skImplDeliveryWindow = (
	csim::calendar_hours(3u)
);
static constexpr csim::CalendarDuration skImplDeliveryDoorPatience = (
	csim::calendar_hours(1u)
);

// how long a van stands stuck before its driver finds another way
static constexpr csim::CalendarDuration skImplDeliveryStuck { 20u };

// hour from which a courier back from a round goes home if nothing waits
static constexpr u32 skImplDeliveryDoneFrom = 14u;

// how long fetching something from outside the door is planned for
static constexpr csim::CalendarDuration skImplDeliveryFetchLength { 20u };

static
auto impl_delivery_position(
	entt::registry const & registry,
	entt::entity const character
) -> csim::ZonePosition
{
	return registry.get<csim::CharacterComponentPosition>(character).value;
}

static
auto impl_delivery_awake(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	return !csim::character_activity_unconscious(
		registry.get<csim::CharacterComponentActivity>(character).kind
	);
}

// returns true if the position is on the tile or right next to it
static
auto impl_delivery_beside(
	csim::ZonePosition const & position,
	csim::ZonePosition const & tile
) -> bool
{
	return (
		position.zone.id == tile.zone.id
		&& std::abs(position.position.x - tile.position.x) <= 1
		&& std::abs(position.position.y - tile.position.y) <= 1
	);
}

// everyone things for the site are for: who lives there, or works there
static
auto impl_delivery_recipients(
	csim::WorldSite const site
) -> srat::slice<entt::entity const>
{
	std::optional<csim::Household> const household = (
		csim::house_household(site)
	);
	if (household) { return csim::household_members(*household); }
	std::optional<csim::Workplace> const workplace = (
		csim::workplace_of_site(site)
	);
	if (workplace) { return csim::workplace_workers(*workplace); }
	return {};
}

// -----------------------------------------------------------------------------
// -- ordering
// -----------------------------------------------------------------------------

// returns who orders for the site from its phone: whoever runs the household,
//   or the first worker of a store with a phone, null if nobody
static
auto impl_delivery_orderer(
	entt::registry const & registry,
	csim::WorldSite const site
) -> entt::entity
{
	std::optional<csim::Household> const household = csim::house_household(site);
	if (household) { return csim::household_leader(*household); }
	std::optional<csim::Workplace> const workplace = (
		csim::workplace_of_site(site)
	);
	if (!workplace) { return entt::null; }
	for (entt::entity const worker : csim::workplace_workers(*workplace)) {
		if (registry.all_of<csim::CharacterComponentComms>(worker)) {
			return worker;
		}
	}
	return entt::null;
}

auto csim::characters_delivery_order(
	CharactersDeliveryInfo const & deliveryInfo
) -> void
{
	// -- take in what was ordered by phone
	CalendarTimestamp const now = deliveryInfo.timestamp;
	if (delivery_depots().empty()) { return; }
	for (DeliveryDepot const depot : delivery_depots()) {
		delivery_orders_receive(depot);
	}

	// -- and have people order on the hour
	if (now.tick % calendar_hours(1u).ticks != 0u) { return; }
	u32 const hour = calendar_date(now).hour;
	u64 const day = calendar_day_index(now);
	for (WorldSite const site : world_sites()) {
		// -- a household with someone to order, or a store
		f32 chance = 0.0f;
		std::optional<Household> const household = house_household(site);
		std::optional<Workplace> const workplace = workplace_of_site(site);
		if (household && household_leader(*household) != entt::null) {
			chance = skImplDeliveryOrderChance;
		} else if (
			workplace && workplace_kind(*workplace) == WorkplaceKind::Store
		) {
			chance = skImplDeliveryStockChance;
		}
		if (chance <= 0.0f) { continue; }

		// -- once a day at the most, at an hour of its own
		SampleStream stream = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = deliveryInfo.worldSeed,
				.time = day,
				.entity = site.id,
				.tag = hash_tag("delivery-order"),
			}
		);
		u32 const at = stream.nextU32Range(
			skImplDeliveryOrderFrom,
			skImplDeliveryOrderUntil
		);
		if (at != hour || !stream.nextChance(chance)) { continue; }
		std::optional<DeliveryDepot> const depot = delivery_depot_nearest(site);
		if (!depot) { continue; }

		// -- by phone, from whoever orders for the place
		CommsChannel const channel = delivery_depot_info(*depot).orders;
		if (channel.id == 0u || !comms_channel_valid(channel)) { continue; }
		entt::entity const orderer = (
			impl_delivery_orderer(deliveryInfo.registry, site)
		);
		if (orderer == entt::null) { continue; }
		(void)character_phone_send(
			deliveryInfo.registry,
			orderer,
			channel,
			CommunicationContent {
				.kind = CommunicationKind::Order,
				.plan = {},
				.site = site,
			}
		);
	}
}

// -----------------------------------------------------------------------------
// -- couriers
// -----------------------------------------------------------------------------

// what a courier goes by for a tick
struct ImplCourier {
	csim::CharactersDeliveryInfo const & info;
	entt::entity character;
	csim::CharacterComponentCourier & courier;
	csim::DeliveryDepot depot;
	csim::ZonePosition position;
	csim::SampleStream & stream;
};

// returns true if the courier is due at the depot now
static
auto impl_courier_at_work(ImplCourier const & courier) -> bool
{
	entt::registry const & registry = courier.info.registry;
	auto const & agenda = (
		registry.get<csim::CharacterComponentAgenda>(courier.character)
	);
	auto const & job = (
		registry.get<csim::CharacterComponentJob>(courier.character)
	);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(courier.info.timestamp)
	);
	return (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Work
		&& entry->region == job.desks
	);
}

// sends the courier on foot to the region, for as long as the round may take
static
auto impl_courier_go(
	ImplCourier const & courier,
	csim::ZoneRegion const region,
	csim::CourierStage const stage
) -> void
{
	csim::CalendarTimestamp const now = courier.info.timestamp;
	csim::CalendarTimestamp const end = now + skImplDeliveryWindow;
	auto & agenda = (
		courier.info.registry.get<csim::CharacterComponentAgenda>(
			courier.character
		)
	);
	agenda.clear(now, end);
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Deliver,
			.region = region,
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
	courier.courier.stage = stage;
	courier.courier.since = now;
}

// keeps the courier headed for the region, once the planned round ran out
static
auto impl_courier_keep_going(
	ImplCourier const & courier,
	csim::ZoneRegion const region
) -> void
{
	auto const & agenda = (
		courier.info.registry.get<csim::CharacterComponentAgenda>(
			courier.character
		)
	);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(courier.info.timestamp)
	);
	bool const going = (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Deliver
		&& entry->region == region
	);
	if (going) { return; }
	csim::CalendarTimestamp const since = courier.courier.since;
	impl_courier_go(courier, region, courier.courier.stage);
	courier.courier.since = since;
}

// moves the courier onto a free tile of the region, returns false when there
//   is none
static
auto impl_courier_place(
	ImplCourier const & courier,
	csim::ZoneRegion const region
) -> bool
{
	std::optional<csim::ZonePosition> const tile = (
		csim::zone_region_free_tile_pick(region, courier.stream)
	);
	if (!tile) { return false; }
	entt::registry & registry = courier.info.registry;
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(
			courier.character
		)
	);
	if (conversation && conversation->conversation.id != 0u) {
		csim::character_conversation_exit(registry, courier.character);
	}
	csim::character_place(registry, courier.character, *tile);
	return true;
}

// drops the first order, and any others for the same place
static
auto impl_courier_orders_pop(ImplCourier const & courier) -> void
{
	std::vector<csim::DeliveryOrder> & orders = courier.courier.orders;
	csim::WorldSite const site = orders.front().to;
	std::erase_if(
		orders,
		[site](csim::DeliveryOrder const & order) { return order.to == site; }
	);
}

// returns where the van goes next from where it stands: the next place it can
//   reach, or back to the depot, dropping orders for places it can't
static
auto impl_courier_route(
	ImplCourier const & courier,
	i32v2 const from
) -> std::vector<i32v2>
{
	auto & inventory = (
		courier.info.registry.get<csim::CharacterComponentInventory>(
			courier.character
		)
	);
	while (!courier.courier.orders.empty()) {
		csim::WorldSite const site = courier.courier.orders.front().to;
		std::optional<csim::DeliveryStop> const stop = (
			csim::delivery_stop_of_site(site)
		);
		std::vector<i32v2> route = (
			stop ? csim::delivery_route(from, stop->at) : std::vector<i32v2> {}
		);
		if (!route.empty()) { return route; }
		u32 const count = inventory.countOf(csim::ItemKind::Package, site.id);
		(void)inventory.take(csim::ItemKind::Package, count, site.id);
		csim::delivery_stats().returned += count;
		impl_courier_orders_pop(courier);
	}
	return csim::delivery_route(
		from,
		csim::delivery_depot_info(courier.depot).garage.at
	);
}

// hands back to the depot whatever the courier still has to drop off
static
auto impl_courier_orders_return(ImplCourier const & courier) -> void
{
	auto & inventory = (
		courier.info.registry.get<csim::CharacterComponentInventory>(
			courier.character
		)
	);
	for (csim::DeliveryOrder const & order : courier.courier.orders) {
		(void)inventory.take(csim::ItemKind::Package, 1u, order.to.id);
	}
	csim::delivery_orders_return(courier.depot, courier.courier.orders);
	courier.courier.orders.clear();
}

// finds the stuck van a way around everything in its way: on to where it
//   was going, or else to the next place it can reach, or else back
static
auto impl_courier_detour(ImplCourier const & courier) -> bool
{
	// -- where it was going
	csim::Vehicle const van = *courier.courier.van;
	csim::VehicleData const & data = csim::vehicle_data(van);
	if (csim::delivery_van_detour(van, data.route.tiles.back())) { return true; }

	// -- the next place it can reach, the others put off until after
	std::vector<csim::DeliveryOrder> & orders = courier.courier.orders;
	for (usize index = 1u; index < orders.size(); ++index) {
		std::optional<csim::DeliveryStop> const stop = (
			csim::delivery_stop_of_site(orders[index].to)
		);
		if (!stop || !csim::delivery_van_detour(van, stop->at)) { continue; }
		std::rotate(
			orders.begin(),
			orders.begin() + static_cast<std::ptrdiff_t>(index),
			orders.end()
		);
		return true;
	}

	// -- or back to the depot
	bool const back = csim::delivery_van_detour(
		van,
		csim::delivery_depot_info(courier.depot).garage.at
	);
	courier.courier.headedBack = back;
	return back;
}

// gets the courier into its van and drives on from where it stands
static
auto impl_courier_drive_on(ImplCourier const & courier) -> void
{
	csim::Vehicle const van = *courier.courier.van;
	csim::VehicleData const & data = csim::vehicle_data(van);
	i32v2 const from = data.route.tiles[
		std::min<usize>(data.cursor, data.route.tiles.size() - 1u)
	];
	std::vector<i32v2> const route = impl_courier_route(courier, from);
	if (route.empty()) { return; }
	if (!impl_courier_place(courier, data.insideRegion)) { return; }
	csim::delivery_van_drive(van, route);
	courier.courier.stage = csim::CourierStage::Driving;
	courier.courier.since = courier.info.timestamp;
}

// at the depot: loads up and heads out when anything waits, or goes home
//   once done for the day
static
auto impl_courier_idle(ImplCourier const & courier) -> void
{
	// -- at work, in the depot
	entt::registry & registry = courier.info.registry;
	auto const & job = (
		registry.get<csim::CharacterComponentJob>(courier.character)
	);
	if (!impl_courier_at_work(courier)) { return; }
	if (!csim::zone_region_contains(job.desks, courier.position)) { return; }

	// -- nothing waits, so done for the day once it went out today
	csim::CalendarTimestamp const now = courier.info.timestamp;
	if (csim::delivery_orders(courier.depot).empty()) {
		u64 const day = csim::calendar_day_index(now);
		bool const done = (
			courier.courier.roundDay == day
			&& csim::calendar_date(now).hour >= skImplDeliveryDoneFrom
		);
		if (done) {
			registry.get<csim::CharacterComponentAgenda>(courier.character)
				.endEntryInProgress(now);
		}
		return;
	}

	// -- or loads the van with the oldest orders
	std::optional<csim::Vehicle> const van = (
		csim::delivery_van_claim(courier.depot, courier.character)
	);
	if (!van) { return; }
	courier.courier.van = van;
	courier.courier.orders = (
		csim::delivery_orders_take(courier.depot, skImplDeliveryLoad)
	);
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(courier.character)
	);
	for (csim::DeliveryOrder const & order : courier.courier.orders) {
		inventory.add(csim::ItemKind::Package, 1u, order.to.id);
	}
	impl_courier_go(
		courier,
		csim::delivery_depot_info(courier.depot).garage.curb,
		csim::CourierStage::ToVan
	);
}

// at the curb outside the depot: brings the van out once the way is clear
static
auto impl_courier_to_van(ImplCourier const & courier) -> void
{
	csim::DeliveryDepotCreateInfo const & depot = (
		csim::delivery_depot_info(courier.depot)
	);
	impl_courier_keep_going(courier, depot.garage.curb);
	if (!csim::zone_region_contains(depot.garage.curb, courier.position)) {
		return;
	}
	if (!csim::delivery_garage_clear(courier.depot)) { return; }
	impl_courier_drive_on(courier);
}

// in the van: gets out where it pulls up, or puts it away back at the depot
static
auto impl_courier_driving(ImplCourier const & courier) -> void
{
	// -- on the way, finding another if stuck a while
	csim::Vehicle const van = *courier.courier.van;
	csim::CalendarTimestamp const now = courier.info.timestamp;
	i32v2 const at = csim::delivery_van_position(van);
	bool const moved = (
		at != courier.courier.vanAt || courier.courier.since == now
	);
	if (moved) {
		courier.courier.vanAt = at;
		courier.courier.vanMoved = now;
	}
	if (!csim::delivery_van_arrived(van)) {
		bool const stuck = now >= courier.courier.vanMoved + skImplDeliveryStuck;
		if (stuck && impl_courier_detour(courier)) {
			courier.courier.vanMoved = now;
		}
		return;
	}
	entt::registry & registry = courier.info.registry;

	// -- back, early or with everything dropped off
	csim::DeliveryDepotCreateInfo const & depot = (
		csim::delivery_depot_info(courier.depot)
	);
	if (courier.courier.orders.empty() || courier.courier.headedBack) {
		if (!impl_courier_place(courier, depot.garage.curb)) { return; }
		impl_courier_orders_return(courier);
		courier.courier.headedBack = false;
		csim::delivery_van_release(van);
		courier.courier.van.reset();
		courier.courier.stage = csim::CourierStage::Idle;
		courier.courier.since = now;
		courier.courier.roundDay = csim::calendar_day_index(now);
		auto & agenda = (
			registry.get<csim::CharacterComponentAgenda>(courier.character)
		);
		std::optional<csim::CharacterAgendaEntry> const entry = (
			agenda.agendaAtTimestamp(now)
		);
		if (entry && entry->purpose == csim::CharacterAgendaPurpose::Deliver) {
			agenda.endEntryInProgress(now);
		}
		return;
	}

	// -- or out to the door
	csim::WorldSite const site = courier.courier.orders.front().to;
	std::optional<csim::DeliveryStop> const stop = (
		csim::delivery_stop_of_site(site)
	);
	if (!stop || !impl_courier_place(courier, stop->curb)) { return; }
	courier.courier.curb = stop->curb;
	impl_courier_go(
		courier,
		csim::delivery_drop_region(site),
		csim::CourierStage::ToDoor
	);
}

// hands everything for the place to someone there awake, or leaves it outside
static
auto impl_courier_drop(ImplCourier const & courier) -> void
{
	// -- what it has for the place
	entt::registry & registry = courier.info.registry;
	csim::WorldSite const site = courier.courier.orders.front().to;
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(courier.character)
	);
	u32 const count = inventory.countOf(csim::ItemKind::Package, site.id);
	(void)inventory.take(csim::ItemKind::Package, count, site.id);

	// -- to whoever comes to the door
	for (entt::entity const recipient : impl_delivery_recipients(site)) {
		bool const there = (
			csim::world_site_contains(
				site,
				impl_delivery_position(registry, recipient)
			)
			&& impl_delivery_awake(registry, recipient)
		);
		if (!there) { continue; }
		registry.get<csim::CharacterComponentInventory>(recipient).add(
			csim::ItemKind::Package,
			count,
			site.id
		);
		csim::delivery_stats().handed += count;
		return;
	}

	// -- or outside it
	for (u32 index = 0u; index < count; ++index) {
		(void)csim::parcel_place(
			csim::ParcelData {
				.to = site,
				.tile = courier.position,
				.placed = courier.info.timestamp,
			}
		);
	}
	csim::delivery_stats().left += count;
}

// walking up to the door: drops off once there, or gives up after a while
static
auto impl_courier_to_door(ImplCourier const & courier) -> void
{
	csim::WorldSite const site = courier.courier.orders.front().to;
	csim::ZoneRegion const door = csim::delivery_drop_region(site);
	impl_courier_keep_going(courier, door);
	bool const there = csim::zone_region_contains(door, courier.position);
	csim::CalendarTimestamp const now = courier.info.timestamp;
	if (!there && now < courier.courier.since + skImplDeliveryDoorPatience) {
		return;
	}
	if (there) {
		impl_courier_drop(courier);
	} else {
		auto & inventory = (
			courier.info.registry.get<csim::CharacterComponentInventory>(
				courier.character
			)
		);
		u32 const count = inventory.countOf(csim::ItemKind::Package, site.id);
		(void)inventory.take(csim::ItemKind::Package, count, site.id);
		csim::delivery_stats().returned += count;
	}
	impl_courier_orders_pop(courier);
	impl_courier_go(
		courier,
		courier.courier.curb,
		csim::CourierStage::ToVanBack
	);
}

// back at the curb: gets in and drives on
static
auto impl_courier_to_van_back(ImplCourier const & courier) -> void
{
	impl_courier_keep_going(courier, courier.courier.curb);
	if (!csim::zone_region_contains(courier.courier.curb, courier.position)) {
		return;
	}
	impl_courier_drive_on(courier);
}

auto csim::characters_delivery_run(
	CharactersDeliveryInfo const & deliveryInfo
) -> void
{
	// -- every courier, in id order
	entt::registry & registry = deliveryInfo.registry;
	std::vector<entt::entity> couriers {};
	for (
		entt::entity const character
		: registry.view<CharacterComponentCourier>()
	) {
		couriers.emplace_back(character);
	}
	std::ranges::sort(couriers);
	for (entt::entity const character : couriers) {
		auto const & job = registry.get<CharacterComponentJob>(character);
		std::optional<DeliveryDepot> const depot = (
			delivery_depot_of_workplace(job.workplace)
		);
		if (!depot) { continue; }
		SampleStream stream = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = deliveryInfo.worldSeed,
				.time = deliveryInfo.timestamp.tick,
				.entity = entt::to_integral(character),
				.tag = hash_tag("courier"),
			}
		);
		ImplCourier const courier {
			.info = deliveryInfo,
			.character = character,
			.courier = registry.get<CharacterComponentCourier>(character),
			.depot = *depot,
			.position = impl_delivery_position(registry, character),
			.stream = stream,
		};
		switch (courier.courier.stage) {
			case CourierStage::Idle: impl_courier_idle(courier); break;
			case CourierStage::ToVan: impl_courier_to_van(courier); break;
			case CourierStage::Driving: impl_courier_driving(courier); break;
			case CourierStage::ToDoor: impl_courier_to_door(courier); break;
			case CourierStage::ToVanBack:
				impl_courier_to_van_back(courier);
				break;
		}
	}
}

// -----------------------------------------------------------------------------
// -- taking things in
// -----------------------------------------------------------------------------

// has the household's leader, at home and awake with nothing pressing, go out
//   to fetch it
static
auto impl_parcel_fetch(
	csim::CharactersDeliveryInfo const & deliveryInfo,
	csim::WorldSite const site
) -> void
{
	entt::registry & registry = deliveryInfo.registry;
	std::optional<csim::Household> const household = (
		csim::house_household(site)
	);
	if (!household) { return; }
	entt::entity const leader = csim::household_leader(*household);
	if (leader == entt::null) { return; }
	bool const home = (
		csim::world_site_contains(site, impl_delivery_position(registry, leader))
		&& impl_delivery_awake(registry, leader)
	);
	if (!home) { return; }
	csim::CalendarTimestamp const now = deliveryInfo.timestamp;
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(leader);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	bool const busy = (
		entry && !csim::character_agenda_purpose_casual(entry->purpose)
	);
	if (busy) { return; }
	csim::CalendarTimestamp const end = now + skImplDeliveryFetchLength;
	agenda.clearCasual(now, end);
	if (agenda.overlaps(now, end)) { return; }
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Fetch,
			.region = csim::delivery_drop_region(site),
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
}

auto csim::characters_parcels_collect(
	CharactersDeliveryInfo const & deliveryInfo
) -> void
{
	entt::registry & registry = deliveryInfo.registry;
	std::vector<Parcel> const lying { parcels().begin(), parcels().end() };
	for (Parcel const parcel : lying) {
		// -- anyone it is for right by it takes it in
		ParcelData const data = parcel_data(parcel);
		bool taken = false;
		for (entt::entity const recipient : impl_delivery_recipients(data.to)) {
			bool const by = (
				impl_delivery_beside(
					impl_delivery_position(registry, recipient),
					data.tile
				)
				&& impl_delivery_awake(registry, recipient)
			);
			if (!by) { continue; }
			registry.get<CharacterComponentInventory>(recipient).add(
				ItemKind::Package,
				1u,
				data.to.id
			);
			parcel_take(parcel);
			taken = true;
			break;
		}

		// -- or someone goes out for it
		if (!taken) { impl_parcel_fetch(deliveryInfo, data.to); }
	}
}

// -----------------------------------------------------------------------------
// -- schedule
// -----------------------------------------------------------------------------

auto csim::characters_delivery_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- orders, read from the depots' channels and handed to people's phones
	srat::array<ScheduleSection, 5> const orderSections {{
		schedule_section_read<Household>(),
		schedule_section_read<Workplace>(),
		schedule_section_write<DeliveryDepot>(),
		schedule_section_read<CommsMessage>(),
		schedule_section_write<CharacterComponentComms>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-delivery-order",
			.sections = { orderSections.ptr(), orderSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_delivery_order(
					CharactersDeliveryInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);

	// -- couriers
	srat::array<ScheduleSection, 19> const runSections {{
		schedule_section_read<Tile>(),
		schedule_section_read<Household>(),
		schedule_section_read<Workplace>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_write<DeliveryDepot>(),
		schedule_section_write<Parcel>(),
		schedule_section_write<Vehicle>(),
		schedule_section_write<Occupant>(),
		schedule_section_write<Conversation>(),
		schedule_section_write<CharacterComponentCourier>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentInventory>(),
		schedule_section_write<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentTrail>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentIntent>(),
		schedule_section_write<CharacterComponentConversation>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-delivery-run",
			.sections = { runSections.ptr(), runSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_delivery_run(
					CharactersDeliveryInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);

	// -- taking things in
	srat::array<ScheduleSection, 7> const collectSections {{
		schedule_section_read<Household>(),
		schedule_section_read<Workplace>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_write<Parcel>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentInventory>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-parcels-collect",
			.sections = { collectSections.ptr(), collectSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_parcels_collect(
					CharactersDeliveryInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
