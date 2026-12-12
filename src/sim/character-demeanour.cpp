#include <sim/character-demeanour.hpp>

#include <sim/character-crime.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>
#include <sim/house.hpp>

#include <srat/core-array.hpp>

#include <algorithm>
#include <cstdlib>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks of watching someone up close until it is clear what they are up to
static constexpr u32 skImplDemeanourKnown = 40u;

// tiles within which that goes twice as fast
static constexpr i32 skImplDemeanourClose = 6;

// time after which it starts over
static constexpr csim::CalendarDuration skImplDemeanourForgotten = (
	csim::calendar_days(1u)
);

// how far from a house its yard reaches
static constexpr i32 skImplDemeanourYardRange = 12;

// returns trespassing when the character stands on a lawn by a house it
//   doesn't live in, calm otherwise
static
auto impl_demeanour_yard(
	entt::registry const & registry,
	entt::entity const character
) -> csim::CharacterDemeanour
{
	// -- on a lawn
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	csim::Tile const tile = csim::zone_tile(position.zone, position.position);
	if (tile.material != csim::TileMaterial::Lawn) { return {}; }

	// -- by somebody else's house
	csim::House const * const house = (
		csim::house_door_near(position, skImplDemeanourYardRange)
	);
	if (!house) { return {}; }
	std::optional<csim::Household> const household = (
		csim::house_household(house->site)
	);
	auto const * const own = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	bool const home = (
		household && own && own->household.id == household->id
	);
	if (home) { return {}; }
	return csim::CharacterDemeanour {
		.kind = csim::CharacterDemeanourKind::Trespassing,
		.subject = entt::null,
		.site = house->site,
	};
}

// -----------------------------------------------------------------------------
// -- demeanour
// -----------------------------------------------------------------------------

auto csim::character_demeanour(
	entt::registry const & registry,
	entt::entity const character
) -> CharacterDemeanour
{
	// -- up to something at a house
	auto const * const burglar = (
		registry.try_get<CharacterComponentBurglar>(character)
	);
	auto const at = [&](CharacterDemeanourKind const kind) {
		return CharacterDemeanour {
			.kind = kind,
			.subject = entt::null,
			.site = burglar->belief.site,
		};
	};
	if (burglar) {
		using Kind = CharacterDemeanourKind;
		bool const flees = (
			burglar->stage == BurglarStage::Leaving
			&& registry.get<CharacterComponentMovement>(character).speed
				> burglar->speed
		);
		if (flees) { return at(Kind::Fleeing); }
		if (burglar->atDoor) { return at(Kind::Sneaking); }
		if (burglar->lurking) {
			return at(burglar->peeked ? Kind::Sneaking : Kind::Staring);
		}
	}

	// -- or after someone, other than a thief
	auto const * const follow = (
		registry.try_get<CharacterComponentFollow>(character)
	);
	if (!follow || !registry.valid(follow->target)) {
		return impl_demeanour_yard(registry, character);
	}
	auto const * const chased = (
		registry.try_get<CharacterComponentBurglar>(follow->target)
	);
	if (chased && chased->stage == BurglarStage::Leaving) { return {}; }
	return CharacterDemeanour {
		.kind = CharacterDemeanourKind::Following,
		.subject = follow->target,
		.site = std::nullopt,
	};
}

// -----------------------------------------------------------------------------
// -- suspicion
// -----------------------------------------------------------------------------

// returns who the other is to the character, skMemoryPersonaSelf for itself
static
auto impl_demeanour_persona(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> csim::MemoryPersona
{
	if (other == character) { return csim::skMemoryPersonaSelf; }
	return (
		registry.get<csim::CharacterComponentMemory>(character)
		.personas().believedPersona(other)
		.value_or(csim::skMemoryPersonaSentinel)
	);
}

// returns the event everyone remembers it as
static
auto impl_demeanour_event(
	entt::registry & registry,
	entt::entity const who,
	csim::CharacterDemeanour const & demeanour,
	csim::CalendarTimestamp const now
) -> csim::MemoryEvent
{
	auto & own = registry.get<csim::CharacterComponentSuspicion>(who);
	bool const same = (
		csim::memory_event_valid(own.event)
		&& own.eventOf.kind == demeanour.kind
		&& own.eventOf.subject == demeanour.subject
	);
	if (same) { return own.event; }
	bool const follows = (
		demeanour.kind == csim::CharacterDemeanourKind::Following
	);
	own.eventOf = demeanour;
	own.event = csim::memory_event_create(
		csim::MemoryEventCreateInfo {
			.action = (
				follows ? csim::MemoryAction::Stalk : csim::MemoryAction::Prowl
			),
			.actorCount = static_cast<u8>(follows ? 2u : 1u),
			.actors = {
				who,
				follows ? demeanour.subject : entt::entity { entt::null },
				entt::null,
			},
			.place = registry.get<csim::CharacterComponentPosition>(who).value,
			.timestamp = now,
		}
	);
	return own.event;
}

// lets the character remember what someone was up to
static
auto impl_demeanour_remember(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryPersona const persona,
	entt::entity const who,
	csim::CharacterDemeanour const & demeanour,
	csim::CalendarTimestamp const now
) -> void
{
	bool const follows = (
		demeanour.kind == csim::CharacterDemeanourKind::Following
	);
	csim::MemoryEvent const event = (
		impl_demeanour_event(registry, who, demeanour, now)
	);
	csim::MemoryAction const action = csim::memory_event_info(event).action;
	csim::MemoryPersona const subject = (
		follows
		? impl_demeanour_persona(registry, character, demeanour.subject)
		: csim::skMemoryPersonaSentinel
	);
	registry.get<csim::CharacterComponentMemory>(character).witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = action,
				.actorCount = static_cast<u8>(follows ? 2u : 1u),
				.actors = {
					persona,
					subject,
					csim::skMemoryPersonaSentinel,
				},
				.site = (
					demeanour.site
					? demeanour.site
					: csim::world_site_at(
						registry.get<csim::CharacterComponentPosition>(who).value
					)
				),
				.timestamp = now,
			},
			.perceived = UINT8_MAX,
			.salience = csim::memory_action_notability(action),
			.confidence = 100u,
			.createdAt = now,
			.lastRecalled = now,
		}
	);
}

// lets the character remember who hung about a house, in case it is robbed
static
auto impl_demeanour_notice(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryPersona const persona,
	entt::entity const who,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const witness = (
		registry.try_get<csim::CharacterComponentWitness>(character)
	);
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(who)
	);
	bool const casing = (
		burglar
		&& burglar->stage != csim::BurglarStage::None
		&& burglar->stage != csim::BurglarStage::Tailing
	);
	if (!witness || !casing) { return; }
	bool const known = std::ranges::any_of(
		witness->notices,
		[&](csim::CrimeNotice const & notice) {
			return notice.crime == burglar->crime && notice.entity == who;
		}
	);
	if (known) { return; }
	csim::MemoryPersonaData const & data = (
		registry.get<csim::CharacterComponentMemory>(character)
		.personas().data(persona)
	);
	witness->notices.emplace_back(
		csim::CrimeNotice {
			.crime = burglar->crime,
			.entity = who,
			.name = data.name,
			.traits = data.appearance.traits,
			.inside = false,
			.timestamp = now,
		}
	);
}

auto csim::character_suspect(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const other,
	u32 const ticks,
	CalendarTimestamp const now
) -> void
{
	// -- whether there is anything to it
	CharacterDemeanour const demeanour = character_demeanour(registry, other);
	if (demeanour.kind == CharacterDemeanourKind::Calm) { return; }
	auto * const component = (
		registry.try_get<CharacterComponentSuspicion>(character)
	);
	if (!component || !registry.all_of<CharacterComponentSuspicion>(other)) {
		return;
	}
	std::vector<CharacterSuspicion> & suspicions = component->suspicions;
	auto it = std::ranges::find_if(
		suspicions,
		[&](CharacterSuspicion const & suspicion) {
			return (
				suspicion.who == other
				&& suspicion.kind == demeanour.kind
				&& suspicion.subject == demeanour.subject
			);
		}
	);
	if (it == suspicions.end()) {
		suspicions.emplace_back(
			CharacterSuspicion {
				.who = other,
				.kind = demeanour.kind,
				.subject = demeanour.subject,
				.ticks = 0u,
				.known = false,
				.last = now,
			}
		);
		it = suspicions.end() - 1;
	}

	// -- a little closer
	it->ticks += ticks;
	it->last = now;
	if (it->known || it->ticks < skImplDemeanourKnown) { return; }
	MemoryPersona const persona = (
		impl_demeanour_persona(registry, character, other)
	);
	if (persona == skMemoryPersonaSentinel) { return; }

	// -- and that's what it is
	it->known = true;
	impl_demeanour_remember(
		registry,
		character,
		persona,
		other,
		demeanour,
		now
	);
	impl_demeanour_notice(registry, character, persona, other, now);
	crime_log_add(
		CrimeLogEntry {
			.step = CrimeStep::SeenActingOddly,
			.who = other,
			.about = character,
			.timestamp = now,
		}
	);
}

// -----------------------------------------------------------------------------
// -- demeanour system
// -----------------------------------------------------------------------------

static
auto impl_demeanour_update(
	entt::registry & registry,
	csim::CalendarTimestamp const now
) -> void
{
	auto const view = registry.view<
		csim::CharacterComponentWatch,
		csim::CharacterComponentSuspicion,
		csim::CharacterComponentPerception
	>();
	for (entt::entity const character : view) {
		// -- forget what was long ago
		std::erase_if(
			view.get<csim::CharacterComponentSuspicion>(character).suspicions,
			[now](csim::CharacterSuspicion const & suspicion) {
				return suspicion.last + skImplDemeanourForgotten < now;
			}
		);

		// -- whoever it watches
		entt::entity const other = (
			view.get<csim::CharacterComponentWatch>(character).subject
		);
		bool const sees = (
			registry.valid(other)
			&& view.get<csim::CharacterComponentPerception>(character)
				.sees(other)
		);
		if (!sees) { continue; }
		i32v2 const offset = (
			registry.get<csim::CharacterComponentPosition>(other).value.position
			- registry.get<csim::CharacterComponentPosition>(character)
				.value.position
		);
		i32 const away = std::max(std::abs(offset.x), std::abs(offset.y));
		csim::character_suspect(
			registry,
			character,
			other,
			away <= skImplDemeanourClose ? 2u : 1u,
			now
		);
	}
}

auto csim::characters_demeanour_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 11> const sections {{
		schedule_section_read<Tile>(),
		schedule_section_read<CharacterComponentWatch>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentSuspicion>(),
		schedule_section_write<CharacterComponentWitness>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<MemoryEvent>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-demeanour",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				impl_demeanour_update(context.registry, context.timestamp);
			},
		}
	);
}
