#pragma once

#include <sim/calendar.hpp>
#include <sim/character-appearance.hpp>
#include <sim/memory-persona.hpp>
#include <sim/memory-subject.hpp>
#include <sim/path.hpp>
#include <sim/world-site.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <array>
#include <optional>
#include <source_location>
#include <vector>

// -----------------------------------------------------------------------------
// -- memory action
// -----------------------------------------------------------------------------
// what happened, as a tree of action, category and valence

namespace csim
{
	enum struct MemoryAction : u8 {
		// -- social
		Conversation,
		Argument,
		// saying what one thinks
		Opinion,
		// living together
		Cohabitation,
		// getting on someone's nerves
		Friction,
		Upbringing,
		// how it has been between people since before anything is remembered
		History,
		// giving someone a way to message directly
		ContactShared,
		// making plans to meet up, or turning them down
		Invited,
		// flirting, and how it went
		Flirt,
		// asking to take things further, and the answer
		Proposal,
		// ending things
		BreakUp,
		// being found out carrying on with someone else
		Cheating,
		// not wanting to talk
		Rebuff,
		// starting to talk to someone busy on the phone
		Interruption,
		// something said in passing
		Banter,
		// liking the same things, or not
		Taste,
		// how someone came across at first
		Impression,
		Victory,
		Defeat,
		Reconciliation,
		// not being there for someone
		StoodUp,
		// not being at work in time
		Lateness,
		// not telling the truth
		Lie,
		// being somewhere
		Presence,
		Worship,
		// being in a cult
		Cult,
		// being seen drunk out of one's mind, or passed out from it
		Drunk,
		PassedOut,
		// staring at someone
		Stare,
		// following someone about, and hanging about a house
		Stalk,
		Prowl,
		// -- violence
		Punch,
		Stab,
		ShotWithGun,
		// -- property
		Theft,
		BreakIn,
	};

	enum struct MemoryActionCategory : u8 {
		Social,
		Assault,
		Murder,
		Theft,
	};

	enum struct MemoryActionValence : u8 {
		Good,
		Neutral,
		Bad,
	};

	[[nodiscard]]
	auto memory_action_category(
		MemoryAction const action
	) -> MemoryActionCategory;

	[[nodiscard]]
	auto memory_action_valence(
		MemoryAction const action
	) -> MemoryActionValence;

	// returns how much the action stands out, low for a conversation and
	//   high for violence
	[[nodiscard]]
	auto memory_action_notability(MemoryAction const action) -> u8;
}

// -----------------------------------------------------------------------------
// -- memory precision
// -----------------------------------------------------------------------------
// how exactly something is remembered

namespace csim
{
	enum struct MemoryTimePrecision : u8 {
		Minute,
		Hour,
		Day,
		Week,
		Unknown,
	};

	enum struct MemoryPlacePrecision : u8 {
		Tile,
		Region,
		Zone,
		Unknown,
	};

	enum struct MemoryActionPrecision : u8 {
		Exact,
		Category,
		Valence,
		Unknown,
	};
}

// -----------------------------------------------------------------------------
// -- memory event
// -----------------------------------------------------------------------------
// what really happened, shared by everyone who remembers it

namespace csim
{
	struct MemoryEvent {
		u64 id;

		auto operator<=>(MemoryEvent const &) const = default;
	};

	static constexpr u32 skMemoryEventActorsMax = 3u;

	struct MemoryEventCreateInfo {
		MemoryAction action;
		u8 actorCount;
		// in role order, such as { shooter, victim }
		std::array<entt::entity, skMemoryEventActorsMax> actors;
		ZonePosition place;
		CalendarTimestamp timestamp;
		// what it was about, a person or anything else, if anything
		entt::entity topicPerson { entt::null };
		MemorySubject topic {};
		// TODO: weapon, item, injury
	};

	// creates an event nobody remembers yet
	[[nodiscard]]
	auto memory_event_create(
		MemoryEventCreateInfo const & createInfo,
		std::source_location loc = std::source_location::current()
	) -> MemoryEvent;

	[[nodiscard]]
	auto memory_event_valid(MemoryEvent const event) -> bool;

	[[nodiscard]]
	auto memory_event_info(
		MemoryEvent const event
	) -> MemoryEventCreateInfo const &;

	auto memory_event_destroy(MemoryEvent const event) -> void;

	// every live event, in the order they happened
	[[nodiscard]]
	auto memory_events() -> srat::slice<MemoryEvent const>;

	// destroys every event
	auto memory_events_clear() -> void;
}

// -----------------------------------------------------------------------------
// -- memory claim
// -----------------------------------------------------------------------------
// what someone believes happened, which may be wrong

namespace csim
{
	struct MemoryClaim {
		MemoryAction action;
		u8 actorCount;
		// in the believer's personas and role order, skMemoryPersonaSentinel for
		//   someone unknown and skMemoryPersonaSelf for the believer
		std::array<MemoryPersona, skMemoryEventActorsMax> actors;
		std::optional<WorldSite> site;
		CalendarTimestamp timestamp;
	};
}

// -----------------------------------------------------------------------------
// -- memory episode
// -----------------------------------------------------------------------------
// firsthand, "i was there"

namespace csim
{
	// which parts of an event were perceived
	enum struct MemoryPerceived : u8 {
		Actor0 = 1u << 0u,
		Actor1 = 1u << 1u,
		Actor2 = 1u << 2u,
		Action = 1u << 3u,
		// only heard, so the place is a guess
		HeardOnly = 1u << 4u,
	};

	struct MemoryEpisode {
		MemoryEvent event;
		MemoryClaim claim;
		// MemoryPerceived bits
		u8 perceived;
		// how strongly it stuck
		u8 salience;
		// how sure the character is it happened as remembered
		u8 confidence;
		CalendarTimestamp createdAt;
		CalendarTimestamp lastRecalled;
	};

	struct MemorySalienceInfo {
		MemoryAction action;
		// highest familiarity among the actors
		u16 actorFamiliarity;
		bool involvesSelf;
		// how far it breaks what the character expects
		u8 surprise;
	};

	// returns how strongly an event sticks
	[[nodiscard]]
	auto memory_salience(MemorySalienceInfo const & info) -> u8;

	// salience below which a perception never becomes an episode
	static constexpr u8 skMemorySalienceEpisodeMin = 32u;

	static constexpr u32 skMemoryBystandersMax = 8u;

	// who saw a character do something bad, as that character remembers it
	struct MemoryWitnessed {
		MemoryEvent event;
		u8 bystanderCount;
		// closest first
		std::array<MemoryPersona, skMemoryBystandersMax> bystanders;
		// how the character looked then
		CharacterAppearance appearance;
	};
}

// -----------------------------------------------------------------------------
// -- memory hearsay
// -----------------------------------------------------------------------------
// secondhand, "i was told"

namespace csim
{
	// one person who told it
	struct MemoryHearsaySource {
		MemoryPersona persona;
		CalendarTimestamp timestamp;
		// who it really was, only for debugging
		entt::entity entity;
	};

	struct MemoryHearsay {
		MemoryClaim claim;
		// whoever told it first comes first, each only once
		std::vector<MemoryHearsaySource> sources;
		u8 confidence;
		// what it is really about, only for debugging
		MemoryEvent event;
	};
}

// -----------------------------------------------------------------------------
// -- memory recall
// -----------------------------------------------------------------------------
// what can be brought to mind about an episode or hearsay right now

namespace csim
{
	struct MemoryRecall {
		MemoryEvent event;
		std::array<MemoryPersona, skMemoryEventActorsMax> actors;

		// -- when, as an interval
		CalendarTimestamp earliest;
		CalendarTimestamp latest;
		MemoryTimePrecision timePrecision;

		// -- where, valid down to the place precision
		ZonePosition tile;
		ZoneRegion region;
		Zone zone;
		MemoryPlacePrecision placePrecision;

		// -- what, valid down to the action precision
		MemoryAction action;
		MemoryActionCategory category;
		MemoryActionValence valence;
		MemoryActionPrecision actionPrecision;

		u8 confidence;
		// skMemoryPersonaSentinel when firsthand
		MemoryPersona source;
	};

	// empty fields match anything
	struct MemoryRecallFilter {
		std::optional<MemoryPersona> actor;
		std::optional<ZoneRegion> region;
		std::optional<CalendarTimestamp> after;
		std::optional<CalendarTimestamp> before;
		bool includeHearsay;
	};
}
