#include <sim/character-household.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/sampler.hpp>
#include <sim/venue.hpp>

#include <algorithm>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// range of minutes a meal keeps a character from getting hungry
static constexpr u32 skImplHouseholdFedMinutesMin = 5u * 60u;
static constexpr u32 skImplHouseholdFedMinutesMax = 7u * 60u;

// range of minutes eating and shopping take
static constexpr u32 skImplHouseholdEatMinutesMin = 20u;
static constexpr u32 skImplHouseholdEatMinutesMax = 30u;
static constexpr u32 skImplHouseholdShopMinutesMin = 10u;
static constexpr u32 skImplHouseholdShopMinutesMax = 20u;

// food at or below which the leader plans a shopping trip, at least one per
//   member
static constexpr u32 skImplHouseholdFoodLow = 3u;

// how a shopping trip is fitted into the leader's agenda, in minutes
static constexpr u32 skImplHouseholdTripLeadMinutes = 10u;
static constexpr u32 skImplHouseholdTripStepMinutes = 10u;
static constexpr u32 skImplHouseholdTripLengthMinutesMin = 30u;
static constexpr u32 skImplHouseholdTripLengthMinutesMax = 60u;

// how long before getting hungry someone still joins in at dinner
static constexpr csim::CalendarDuration skImplHouseholdDinnerEarly = (
	csim::calendar_hours(3u)
);

// time given to walk home to eat or to stock food
static constexpr u32 skImplHouseholdHomeTripMinutes = 60u;

static
auto impl_household_stream(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	entt::entity const character,
	u64 const tag
) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = upkeepInfo.worldSeed,
			.time = upkeepInfo.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = tag,
		}
	);
}

// returns a duration sampled from a range of minutes
static
auto impl_household_minutes(
	csim::SampleStream & stream,
	u32 const min,
	u32 const max
) -> csim::CalendarDuration
{
	return csim::calendar_minutes(stream.nextU32Range(min, max + 1u));
}

static
auto impl_household_inside(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZoneRegion const region
) -> bool
{
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	return csim::zone_region_contains(region, position);
}

// returns the purpose of the agenda entry in progress, if any
static
auto impl_household_purpose(
	csim::CharacterComponentAgenda const & agenda,
	csim::CalendarTimestamp const timestamp
) -> std::optional<csim::CharacterAgendaPurpose>
{
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(timestamp)
	);
	if (!entry) { return std::nullopt; }
	return entry->purpose;
}

// how much further from home than the nearest a store may be, in tiles
static constexpr i32 skImplHouseholdStoreSpread = 150;

// returns the stores around as close to home as the nearest
static
auto impl_household_stores_nearby(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	csim::Household const household
) -> std::vector<csim::WorldSite>
{
	// -- distance of each
	auto const corner = [](csim::ZoneRegion const region) {
		return csim::zone_local_to_world(
			csim::zone_region_zone(region),
			csim::zone_region_bounds(region).min
		);
	};
	i32v2 const home = corner(csim::household_home_area(household));
	auto const distance = [&](csim::WorldSite const store) {
		i32v2 const offset = (
			corner(csim::world_site_areas(store)[0].region) - home
		);
		return std::max(std::abs(offset.x), std::abs(offset.y));
	};
	i32 nearest = INT32_MAX;
	for (csim::WorldSite const store : upkeepInfo.stores) {
		nearest = std::min(nearest, distance(store));
	}

	// -- those about as close
	std::vector<csim::WorldSite> nearby {};
	for (csim::WorldSite const store : upkeepInfo.stores) {
		bool const near = distance(store) <= nearest + skImplHouseholdStoreSpread;
		if (near) { nearby.emplace_back(store); }
	}
	return nearby;
}

// plans a shopping trip when the household is low on food, and invites the
//   rest of the household along
static
auto impl_household_pantry_check(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	csim::Household const household,
	entt::entity const leader,
	u32 const worker
) -> void
{
	// -- check if low, with no trip planned yet
	u32 const members = static_cast<u32>(
		csim::household_members(household).size()
	);
	u32 const low = std::max(skImplHouseholdFoodLow, members);
	if (csim::household_food(household) > low) { return; }
	if (upkeepInfo.stores.size() == 0u) { return; }
	auto & agenda = (
		upkeepInfo.registry.get<csim::CharacterComponentAgenda>(leader)
	);
	for (csim::CharacterAgendaEntry const & entry : agenda.entries()) {
		if (entry.purpose == csim::CharacterAgendaPurpose::Shop) { return; }
	}

	// -- fit the trip into the leader's agenda
	csim::SampleStream stream = (
		impl_household_stream(
			upkeepInfo,
			leader,
			csim::hash_tag("household-trip")
		)
	);
	csim::CalendarDuration const length = (
		impl_household_minutes(
			stream,
			skImplHouseholdTripLengthMinutesMin,
			skImplHouseholdTripLengthMinutesMax
		)
	);
	csim::CalendarTimestamp const now = upkeepInfo.timestamp;
	std::optional<csim::CalendarTimestamp> const start = (
		agenda.earliestFreeStart(
			now + csim::calendar_minutes(skImplHouseholdTripLeadMinutes),
			length,
			csim::calendar_minutes(skImplHouseholdTripStepMinutes),
			now + csim::calendar_days(1u)
		)
	);
	if (!start) { return; }
	std::vector<csim::WorldSite> const nearby = (
		impl_household_stores_nearby(
			upkeepInfo,
			household
		)
	);
	u32 const storeIndex = (
		stream.nextU32Range(
			0u,
			static_cast<u32>(nearby.size())
		)
	);
	csim::WorldSite const store = nearby[storeIndex];
	csim::CommunicationPlan const plan {
		.region = csim::world_site_areas(store)[0].region,
		.start = *start,
		.end = *start + length,
	};
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Shop,
			.region = plan.region,
			.start = plan.start,
			.end = plan.end,
		}
	);
	SRAT_ASSERT(added);

	// -- tell the household
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = csim::household_channel(household),
			.message = csim::CommsMessage {
				.content = {
					.kind = csim::CommunicationKind::Invitation,
					.plan = plan,
				},
				.sender = leader,
				.timestamp = now,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = worker,
		}
	);
}

// buys enough food to fill the household, and heads home with it
static
auto impl_household_shop_finish(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	csim::Household const household,
	entt::entity const character
) -> void
{
	entt::registry & registry = upkeepInfo.registry;
	csim::CalendarTimestamp const now = upkeepInfo.timestamp;

	// -- buy what the household is missing
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(character)
	);
	u32 const have = (
		csim::household_food(household)
		+ inventory.count(csim::ItemKind::Food)
	);
	u32 const room = csim::household_food_max(household);
	if (have < room) {
		inventory.add(csim::ItemKind::Food, room - have);
	}

	// -- done at the store, head home to stock it
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	agenda.endEntryInProgress(now);
	csim::CalendarTimestamp const end = (
		now + csim::calendar_minutes(skImplHouseholdHomeTripMinutes)
	);
	if (agenda.overlaps(now, end)) { return; }
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Stock,
			.region = csim::household_home_area(household),
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
}

// ends a finished activity and deals with its outcome
static
auto impl_household_activity_finish(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	csim::Household const household,
	entt::entity const character,
	u32 const worker
) -> void
{
	// -- check if a household activity is done
	entt::registry & registry = upkeepInfo.registry;
	csim::CalendarTimestamp const now = upkeepInfo.timestamp;
	auto & activity = registry.get<csim::CharacterComponentActivity>(character);
	bool const ownActivity = (
		activity.kind == csim::CharacterActivityKind::Eating
		|| activity.kind == csim::CharacterActivityKind::Shopping
	);
	if (!ownActivity) { return; }
	if (now < activity.until) { return; }
	csim::CharacterActivityKind const finished = activity.kind;
	activity = { .kind = csim::CharacterActivityKind::Idle, .until = {} };

	switch (finished) {
		// -- fed for a while, and the leader looks at what's left
		case csim::CharacterActivityKind::Eating: {
			csim::SampleStream stream = (
				impl_household_stream(
					upkeepInfo,
					character,
					csim::hash_tag("household-fed")
				)
			);
			registry.get<csim::CharacterComponentHunger>(character).hungryAt = (
				now
				+ impl_household_minutes(
					stream,
					skImplHouseholdFedMinutesMin,
					skImplHouseholdFedMinutesMax
				)
			);
			auto & agenda = (
				registry.get<csim::CharacterComponentAgenda>(character)
			);
			std::optional<csim::CharacterAgendaPurpose> const purpose = (
				impl_household_purpose(agenda, now)
			);
			bool const eatEntry = (
				purpose == csim::CharacterAgendaPurpose::Eat
				|| purpose == csim::CharacterAgendaPurpose::Lunch
			);
			if (eatEntry) { agenda.endEntryInProgress(now); }
			if (csim::household_leader(household) == character) {
				impl_household_pantry_check(
					upkeepInfo,
					household,
					character,
					worker
				);
			}
			return;
		}
		case csim::CharacterActivityKind::Shopping:
			impl_household_shop_finish(upkeepInfo, household, character);
			return;
		// -- not household activities
		case csim::CharacterActivityKind::Idle:
		case csim::CharacterActivityKind::Working:
		case csim::CharacterActivityKind::Sleeping:
		case csim::CharacterActivityKind::PassedOut:
		case csim::CharacterActivityKind::Robbing:
			return;
	}
}

static
auto impl_household_eat_start(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	entt::entity const character
) -> void
{
	csim::SampleStream stream = (
		impl_household_stream(
			upkeepInfo,
			character,
			csim::hash_tag("household-eat")
		)
	);
	upkeepInfo.registry.get<csim::CharacterComponentActivity>(character) = {
		.kind = csim::CharacterActivityKind::Eating,
		.until = upkeepInfo.timestamp + impl_household_minutes(
			stream,
			skImplHouseholdEatMinutesMin,
			skImplHouseholdEatMinutesMax
		),
	};
}

// starts shopping, stocking or eating once the character is where it should
//   be for it
static
auto impl_household_activity_start(
	csim::CharactersHouseholdUpkeepInfo const & upkeepInfo,
	csim::Household const household,
	entt::entity const character,
	u32 const worker
) -> void
{
	// -- fetch registry component data
	entt::registry & registry = upkeepInfo.registry;
	csim::CalendarTimestamp const now = upkeepInfo.timestamp;
	auto & activity = registry.get<csim::CharacterComponentActivity>(character);
	if (activity.kind != csim::CharacterActivityKind::Idle) { return; }
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	auto & inventory = (
		registry.get<csim::CharacterComponentInventory>(character)
	);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda.agendaAtTimestamp(now)
	);
	csim::ZoneRegion const home = csim::household_home_area(household);
	bool const atHome = (
		csim::world_site_contains(
			csim::household_home(household),
			registry.get<csim::CharacterComponentPosition>(character).value
		)
	);
	bool const leader = csim::household_leader(household) == character;

	// -- shop once at the store
	bool const atStore = (
		entry
		&& entry->purpose == csim::CharacterAgendaPurpose::Shop
		&& impl_household_inside(registry, character, entry->region)
	);
	if (atStore) {
		csim::SampleStream stream = (
			impl_household_stream(
				upkeepInfo,
				character,
				csim::hash_tag("household-shop")
			)
		);
		activity = {
			.kind = csim::CharacterActivityKind::Shopping,
			.until = now + impl_household_minutes(
				stream,
				skImplHouseholdShopMinutesMin,
				skImplHouseholdShopMinutesMax
			),
		};
		return;
	}

	// -- put carried food away at home
	u32 const carried = inventory.count(csim::ItemKind::Food);
	if (atHome && carried > 0u) {
		u32 const stored = csim::household_food_store(household, carried);
		inventory.take(csim::ItemKind::Food, stored);
		if (entry && entry->purpose == csim::CharacterAgendaPurpose::Stock) {
			agenda.endEntryInProgress(now);
		}
	}

	// -- check if hungry and free to eat
	// at dinner or lunch even without being all that hungry yet
	csim::CalendarTimestamp const hungryAt = (
		registry.get<csim::CharacterComponentHunger>(character).hungryAt
	);
	bool const dinner = (
		entry
		&& (
			entry->purpose == csim::CharacterAgendaPurpose::Dinner
			|| entry->purpose == csim::CharacterAgendaPurpose::Lunch
		)
	);
	bool const hungry = (
		now >= hungryAt
		|| (dinner && now + skImplHouseholdDinnerEarly >= hungryAt)
	);
	if (!hungry) { return; }
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	if (conversation && conversation->conversation.id != 0u) { return; }

	// -- eat out
	std::optional<csim::Venue> const venue = (
		csim::venue_at(
			registry.get<csim::CharacterComponentPosition>(character).value
		)
	);
	bool const eatsOut = (
		venue
		&& entry
		&& entry->region == csim::venue_info(*venue).region
		&& csim::venue_serves_food(csim::venue_info(*venue).kind)
	);
	if (eatsOut) {
		impl_household_eat_start(upkeepInfo, character);
		return;
	}

	// -- check if called for elsewhere
	bool const calledAway = (
		entry && !impl_household_inside(registry, character, entry->region)
	);
	if (calledAway) { return; }

	// -- eat at home, or the leader notices there is nothing to eat
	if (atHome) {
		if (csim::household_food_take(household)) {
			impl_household_eat_start(upkeepInfo, character);
			return;
		}
		if (leader) {
			impl_household_pantry_check(upkeepInfo, household, character, worker);
		}
		return;
	}

	// -- head home to eat, when there is food there
	if (csim::household_food(household) == 0u) {
		if (leader) {
			impl_household_pantry_check(upkeepInfo, household, character, worker);
		}
		return;
	}
	csim::CalendarTimestamp const end = (
		now + csim::calendar_minutes(skImplHouseholdHomeTripMinutes)
	);
	if (agenda.overlaps(now, end)) { return; }
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Eat,
			.region = home,
			.start = now,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
}

// -----------------------------------------------------------------------------
// -- character household
// -----------------------------------------------------------------------------

auto csim::characters_household_upkeep(
	CharactersHouseholdUpkeepInfo const & upkeepInfo
) -> void
{
	srat::slice<Household const> const live = households();
	executor_parallel_for(
		upkeepInfo.executor,
		static_cast<u32>(live.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- upkeep of each member
				// a household only touches its own food and members
				Household const household = live[index];
				for (entt::entity const member : household_members(household)) {
					impl_household_activity_finish(
						upkeepInfo,
						household,
						member,
						worker
					);
					impl_household_activity_start(
						upkeepInfo,
						household,
						member,
						worker
					);
				}
			}
		}
	);
}

auto csim::characters_household_schedule_add(
	Schedule const schedule,
	u64 const worldSeed,
	srat::slice<WorldSite const> const stores
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 10> const sections {{
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_write<Household>(),
		schedule_section_write<CharacterComponentActivity>(),
		schedule_section_write<CharacterComponentHunger>(),
		schedule_section_write<CharacterComponentInventory>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_read<CommsChannel>(),
		schedule_section_append<CommsMessage>(),
	}};

	// -- add system to schedule
	std::vector<WorldSite> const ownedStores(stores.begin(), stores.end());
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-household-upkeep",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed, ownedStores](
				ScheduleSystemContext const & context
			) {
				characters_household_upkeep(
					CharactersHouseholdUpkeepInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
						.stores = { ownedStores.data(), ownedStores.size() },
					}
				);
			},
		}
	);
}
