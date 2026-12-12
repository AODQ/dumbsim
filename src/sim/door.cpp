#include <sim/door.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-routine.hpp>
#include <sim/workplace.hpp>
#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-inventory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/household.hpp>
#include <sim/character-communication.hpp>
#include <sim/public-hours.hpp>
#include <sim/sampler.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <unordered_map>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance out of 100 of locking up behind oneself on the way in, and out of an
//   empty home, for the most careless and the most cautious
static constexpr u32 skImplDoorLockInLeast = 10u;
static constexpr u32 skImplDoorLockInMost = 70u;
static constexpr u32 skImplDoorLockOutLeast = 70u;
static constexpr u32 skImplDoorLockOutMost = 100u;

// chance out of 100 of locking up before bed, for the most careless and the
//   most cautious, and ticks between looking
static constexpr u32 skImplDoorLockNightLeast = 40u;
static constexpr u32 skImplDoorLockNightMost = 100u;
static constexpr u64 skImplDoorUpkeepInterval = 20u;

// cautiousness from which people check a door they locked, more often the more
//   cautious
static constexpr u32 skImplDoorCheckFrom = 50u;

// ticks between noting the same person finding the same door locked
static constexpr u64 skImplDoorAttemptApart = 20u;

struct ImplDoors {
	std::vector<csim::Door> doors;
	std::vector<csim::DoorData> data;
	// by zone id, then tile index
	std::unordered_map<u64, std::unordered_map<u64, csim::Door>> tiles;
	// by site id
	std::unordered_map<u64, std::vector<csim::Door>> sites;
	std::vector<csim::DoorAttempt> attempts;
	// attempts already dealt with
	usize attemptsSeen;
};

static
auto impl_doors() -> ImplDoors &
{
	static ImplDoors sDoors {};
	return sDoors;
}

static
auto impl_door_key(i32v2 const position) -> u64
{
	return (
		static_cast<u64>(static_cast<u32>(position.y)) << 32u
		| static_cast<u32>(position.x)
	);
}

static
auto impl_door_data(csim::Door const door) -> csim::DoorData &
{
	return impl_doors().data[door.id - 1u];
}

// returns true if the character carries a key to any site the door leads into
static
auto impl_door_key_any(
	entt::registry const & registry,
	entt::entity const character,
	csim::DoorData const & data
) -> bool
{
	return std::ranges::any_of(
		data.sites,
		[&](csim::WorldSite const site) {
			return csim::character_has_key(registry, character, site);
		}
	);
}

// returns true if the site gets locked, a home or anywhere someone works
static
auto impl_door_lockable(csim::WorldSite const site) -> bool
{
	bool const home = csim::world_site_kind(site) == csim::WorldSiteKind::Home;
	std::optional<csim::Workplace> const workplace = (
		csim::workplace_of_site(site)
	);
	bool const shut = (
		workplace
		&& csim::workplace_kind(*workplace) != csim::WorkplaceKind::TramDepot
	);
	return home || shut;
}

// returns true if the character keeps the site open for now
static
auto impl_door_opening(
	entt::registry const & registry,
	entt::entity const character,
	csim::WorldSite const site,
	csim::CalendarTimestamp const now
) -> bool
{
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda ? agenda->agendaAtTimestamp(now) : std::nullopt
	);
	return entry && entry->opens == site;
}

// returns true if the door tile leads into the site from outside it
static
auto impl_door_of_site(
	csim::WorldSite const site,
	csim::ZonePosition const & tile
) -> bool
{
	if (csim::zone_tile(tile.zone, tile.position).kind != csim::TileKind::Door) {
		return false;
	}
	srat::array<i32v2, 4> const ways {{
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
	}};
	for (i32v2 const way : ways) {
		csim::ZonePosition const inside { tile.zone, tile.position - way };
		csim::ZonePosition const outside { tile.zone, tile.position + way };
		bool const leads = (
			csim::world_site_contains(site, inside)
			&& !csim::world_site_contains(site, outside)
		);
		if (leads) { return true; }
	}
	return false;
}

// returns how likely the character is to lock up, out of 100
static
auto impl_door_lock_chance(
	entt::registry const & registry,
	entt::entity const character,
	u32 const least,
	u32 const most
) -> u32
{
	u32 const cautious = std::min<u32>(
		csim::character_personality(registry, character).cautiousness,
		100u
	);
	u32 const chance = least + (most - least) * cautious / 100u;
	u32 const drunk = csim::character_intoxication(registry, character);
	return chance - std::min(chance, drunk);
}

// returns true if anyone else with a key is in
static
auto impl_door_anyone_in(
	entt::registry const & registry,
	entt::entity const character,
	csim::WorldSite const site
) -> bool
{
	auto const view = registry.view<
		csim::CharacterComponentPosition const,
		csim::CharacterComponentInventory const
	>();
	for (auto const [other, position, inventory] : view.each()) {
		if (other == character) { continue; }
		if (inventory.countOf(csim::ItemKind::Key, site.id) == 0u) { continue; }
		if (csim::world_site_contains(site, position.value)) { return true; }
	}
	return false;
}

// -----------------------------------------------------------------------------
// -- door
// -----------------------------------------------------------------------------

auto csim::doors_create() -> void
{
	doors_clear();
	ImplDoors & doors = impl_doors();
	for (WorldSite const site : world_sites()) {
		// -- around every area of the site
		for (WorldSiteArea const & area : world_site_areas(site)) {
			Zone const zone = zone_region_zone(area.region);
			i32bbox2 const bounds = zone_region_bounds(area.region);
			for (i32 y = bounds.min.y - 1; y <= bounds.max.y + 1; ++y) {
				for (i32 x = bounds.min.x - 1; x <= bounds.max.x + 1; ++x) {
					ZonePosition const tile { zone, { x, y } };
					if (!impl_door_of_site(site, tile)) { continue; }
					auto & byTile = doors.tiles[zone.id];
					// -- a door shared with another site leads into both
					auto const shared = byTile.find(impl_door_key(tile.position));
					if (shared != byTile.end()) {
						DoorData & data = impl_door_data(shared->second);
						if (std::ranges::contains(data.sites, site)) { continue; }
						data.sites.emplace_back(site);
						data.lockable = data.lockable || impl_door_lockable(site);
						data.locked = data.lockable;
						doors.sites[site.id].emplace_back(shared->second);
						continue;
					}

					// -- homes locked to begin with
					bool const lockable = impl_door_lockable(site);
					Door const door { doors.doors.size() + 1u };
					doors.doors.emplace_back(door);
					doors.data.emplace_back(
						DoorData {
							.tile = tile,
							.site = site,
							.sites = { site },
							.lockable = lockable,
							.locked = lockable,
						}
					);
					byTile.emplace(impl_door_key(tile.position), door);
					doors.sites[site.id].emplace_back(door);
				}
			}
		}
	}
}

auto csim::doors_clear() -> void
{
	impl_doors() = {};
}

auto csim::doors() -> srat::slice<Door const>
{
	std::vector<Door> const & all = impl_doors().doors;
	if (all.empty()) { return {}; }
	return { all.data(), all.size() };
}

auto csim::door_data(Door const door) -> DoorData const &
{
	return impl_door_data(door);
}

auto csim::door_at(ZonePosition const & position) -> std::optional<Door>
{
	auto const & tiles = impl_doors().tiles;
	auto const zone = tiles.find(position.zone.id);
	if (zone == tiles.end()) { return std::nullopt; }
	auto const found = zone->second.find(impl_door_key(position.position));
	if (found == zone->second.end()) { return std::nullopt; }
	return found->second;
}

auto csim::site_doors(WorldSite const site) -> srat::slice<Door const>
{
	auto const & sites = impl_doors().sites;
	auto const found = sites.find(site.id);
	if (found == sites.end() || found->second.empty()) { return {}; }
	return { found->second.data(), found->second.size() };
}

auto csim::site_locked(WorldSite const site) -> bool
{
	bool any = false;
	for (Door const door : site_doors(site)) {
		DoorData const & data = door_data(door);
		if (!data.lockable) { continue; }
		if (!data.locked) { return false; }
		any = true;
	}
	return any;
}

auto csim::door_lock_set(Door const door, bool const locked) -> void
{
	DoorData & data = impl_door_data(door);
	data.locked = data.lockable && locked;
}

auto csim::site_lock_set(WorldSite const site, bool const locked) -> void
{
	for (Door const door : site_doors(site)) { door_lock_set(door, locked); }
}

auto csim::character_has_key(
	entt::registry const & registry,
	entt::entity const character,
	WorldSite const site
) -> bool
{
	auto const * const inventory = (
		registry.try_get<CharacterComponentInventory>(character)
	);
	return inventory && inventory->countOf(ItemKind::Key, site.id) > 0u;
}

// returns true if someone heading somewhere would walk through the door
static
auto impl_door_route_open(
	void const * const context,
	csim::Zone const zone,
	i32v2 const position
) -> bool
{
	auto const & info = *static_cast<csim::DoorRouteInfo const *>(context);
	std::optional<csim::Door> const door = csim::door_at({ zone, position });
	if (!door) { return true; }
	csim::DoorData const & data = csim::door_data(*door);
	bool const known = std::ranges::any_of(
		data.sites,
		[&](csim::WorldSite const site) {
			return site == info.destination || site == info.origin;
		}
	);
	return (
		!data.locked
		|| known
		|| impl_door_key_any(*info.registry, info.character, data)
	);
}

auto csim::door_route_filter(DoorRouteInfo const & routeInfo) -> PathDoorFilter
{
	return PathDoorFilter {
		.open = impl_door_route_open,
		.context = &routeInfo,
	};
}

auto csim::door_route_shut(DoorRouteInfo const & routeInfo) -> bool
{
	// -- locked or not is only found out at the door, the hours read are known
	if (!routeInfo.destination) { return false; }
	auto const * const comms = (
		routeInfo.registry->try_get<CharacterComponentComms>(
			routeInfo.character
		)
	);
	if (!comms) { return false; }
	for (PublicHours const & hours : comms->hours) {
		if (hours.site != *routeInfo.destination) { continue; }
		if (public_hours_open(hours, routeInfo.timestamp)) { return false; }
		return (
			routeInfo.destination != routeInfo.origin
			&& !character_has_key(
				*routeInfo.registry, routeInfo.character, hours.site
			)
		);
	}
	return false;
}

auto csim::door_attempts() -> srat::slice<DoorAttempt const>
{
	std::vector<DoorAttempt> const & all = impl_doors().attempts;
	if (all.empty()) { return {}; }
	return { all.data(), all.size() };
}

auto csim::door_pass(DoorPassInfo const & passInfo) -> bool
{
	// -- onto a locked door
	std::optional<Door> const door = door_at(passInfo.to);
	if (!door) { return true; }
	DoorData & data = impl_door_data(*door);
	if (!data.locked) { return true; }

	// -- which it can unlock, as anyone can from inside
	bool const key = impl_door_key_any(
		passInfo.registry,
		passInfo.character,
		data
	);
	bool const inside = std::ranges::any_of(
		data.sites,
		[&](WorldSite const site) {
			return world_site_contains(site, passInfo.from);
		}
	);
	if (key || inside) {
		data.locked = false;
		return true;
	}

	// -- or can't
	std::vector<DoorAttempt> & attempts = impl_doors().attempts;
	bool const noted = std::ranges::any_of(
		attempts,
		[&](DoorAttempt const & attempt) {
			return (
				attempt.door == *door
				&& attempt.character == passInfo.character
				&& passInfo.timestamp.tick
					< attempt.timestamp.tick + skImplDoorAttemptApart
			);
		}
	);
	if (!noted) {
		attempts.emplace_back(
			DoorAttempt {
				.door = *door,
				.character = passInfo.character,
				.timestamp = passInfo.timestamp,
			}
		);
	}
	return false;
}

auto csim::door_passed(DoorPassInfo const & passInfo) -> void
{
	// -- off a door it has the key to
	std::optional<Door> const door = door_at(passInfo.from);
	if (!door) { return; }
	DoorData & data = impl_door_data(*door);
	entt::registry const & registry = passInfo.registry;
	bool const key = impl_door_key_any(registry, passInfo.character, data);
	if (!key || !data.lockable) { return; }

	// -- in, or out of a place nobody else is in, unless keeping it open
	bool const in = world_site_contains(data.site, passInfo.to);
	bool const opening = impl_door_opening(
		registry,
		passInfo.character,
		data.site,
		passInfo.timestamp
	);
	if (opening) { return; }
	if (!in && impl_door_anyone_in(registry, passInfo.character, data.site)) {
		return;
	}
	u32 const chance = (
		in
		? impl_door_lock_chance(
			registry,
			passInfo.character,
			skImplDoorLockInLeast,
			skImplDoorLockInMost
		)
		: impl_door_lock_chance(
			registry,
			passInfo.character,
			skImplDoorLockOutLeast,
			skImplDoorLockOutMost
		)
	);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = impl_door_key(data.tile.position),
			.time = passInfo.timestamp.tick,
			.entity = entt::to_integral(passInfo.character),
			.tag = hash_tag("door-lock"),
		}
	);
	bool const locks = stream.nextU32Range(0u, 100u) < chance;
	if (!locks) { return; }
	site_lock_set(data.site, true);

	// -- and the cautious check it again, holding them up
	u32 const cautious = (
		character_personality(registry, passInfo.character).cautiousness
	);
	bool const checks = (
		!in
		&& cautious > skImplDoorCheckFrom
		&& stream.nextU32Range(0u, 100u) < cautious - skImplDoorCheckFrom
	);
	if (checks) {
		character_path_set(passInfo.registry, passInfo.character, {});
	}
}

// lets managers open up once there, and lock up once their shift is over
static
auto impl_doors_managers(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	auto const view = registry.view<csim::CharacterComponentJob>();
	for (entt::entity const character : view) {
		auto const & job = view.get<csim::CharacterComponentJob>(character);
		if (job.role != csim::JobRole::Manager) { continue; }
		csim::WorldSite const site = csim::workplace_site(job.workplace);
		bool const in = csim::world_site_contains(
			site,
			registry.get<csim::CharacterComponentPosition>(character).value
		);
		bool const opening = impl_door_opening(registry, character, site, now);
		if (opening && in) { csim::site_lock_set(site, false); }
		if (!opening && !in) { csim::site_lock_set(site, true); }
	}
}

// lets those who found a door locked go somewhere else
static
auto impl_doors_locked_out(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	ImplDoors & doors = impl_doors();
	for (; doors.attemptsSeen < doors.attempts.size(); ++doors.attemptsSeen) {
		csim::DoorAttempt const attempt = doors.attempts[doors.attemptsSeen];
		auto * const agenda = (
			registry.try_get<csim::CharacterComponentAgenda>(attempt.character)
		);
		std::optional<csim::CharacterAgendaEntry> const entry = (
			agenda ? agenda->agendaAtTimestamp(now) : std::nullopt
		);
		std::vector<csim::WorldSite> const & sites = (
			impl_door_data(attempt.door).sites
		);
		std::optional<csim::WorldSite> const goal = (
			entry ? csim::world_site_of_region(entry->region) : std::nullopt
		);
		bool const there = goal && std::ranges::contains(sites, *goal);

		// -- a way round, when only passing through
		csim::character_path_set(registry, attempt.character, {});
		if (!there) { continue; }

		// -- somewhere else, unless staff, who wait for it to open
		bool const works = entry->purpose == csim::CharacterAgendaPurpose::Work;
		if (!works) { agenda->endEntryInProgress(now); }
	}
}

auto csim::doors_upkeep(
	entt::registry & registry,
	CalendarTimestamp const now
) -> void
{
	impl_doors_managers(registry, now);
	impl_doors_locked_out(registry, now);

	auto const view = registry.view<
		CharacterComponentActivity,
		CharacterComponentHousehold
	>();
	for (entt::entity const character : view) {
		// -- asleep at home, with the door open
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % skImplDoorUpkeepInterval != 0u) { continue; }
		bool const asleep = (
			view.get<CharacterComponentActivity>(character).kind
			== CharacterActivityKind::Sleeping
		);
		WorldSite const home = household_home(
			view.get<CharacterComponentHousehold>(character).household
		);
		bool const in = world_site_contains(
			home,
			registry.get<CharacterComponentPosition>(character).value
		);
		if (!asleep || !in || site_locked(home)) { continue; }
		if (!character_has_key(registry, character, home)) { continue; }

		// -- locked up before bed, or not, the same all night
		u32 const chance = impl_door_lock_chance(
			registry,
			character,
			skImplDoorLockNightLeast,
			skImplDoorLockNightMost
		);
		SampleStream stream = SampleStream::create(
			SampleStreamCreateInfo {
				.worldSeed = 0u,
				.time = calendar_day_index(now),
				.entity = entt::to_integral(character),
				.tag = hash_tag("door-lock-night"),
			}
		);
		if (stream.nextU32Range(0u, 100u) < chance) {
			site_lock_set(home, true);
		}
	}
}

auto csim::doors_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 13> const sections {{
		schedule_section_write<Door>(),
		schedule_section_read<Tile>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentInventory>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentMood>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "doors-upkeep",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				doors_upkeep(context.registry, context.timestamp);
			},
		}
	);
}
