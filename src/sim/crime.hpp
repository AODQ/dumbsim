#pragma once

#include <sim/calendar.hpp>
#include <sim/character-personality.hpp>
#include <sim/household.hpp>
#include <sim/memory-event.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- crime
// -----------------------------------------------------------------------------
// burglaries, as they really happened

namespace csim
{
	enum struct CrimeStatus : u8 {
		Planned,
		Underway,
		// got away with it
		Done,
		// caught in the act, with nothing taken
		Interrupted,
		GivenUp,
	};

	enum struct CrimeKind : u8 {
		// breaking into a home
		Burglary,
		// taking from a store
		Shoplifting,
		// taking a parcel left outside a door
		PorchPiracy,
	};

	struct Crime {
		CrimeKind kind;
		entt::entity thief;
		// whoever of the household it is about
		entt::entity victim;
		Household household;
		WorldSite home;
		CrimeStatus status;
		CalendarTimestamp planned;
		CalendarTimestamp started;
		CalendarTimestamp ended;
		// whoever walked in, if anyone
		entt::entity caughtBy;
		// how it is remembered, once anyone knows
		MemoryEvent event;
	};

	// every crime, in the order they were planned
	[[nodiscard]]
	auto crimes() -> srat::slice<Crime const>;

	// returns its index
	auto crime_add(Crime const & crime) -> u32;

	// for whoever carries it out or finds out about it
	[[nodiscard]]
	auto crime_mut(u32 const index) -> Crime &;

	// forgets every crime
	auto crimes_clear() -> void;

	// returns true if the character can see, hear or do anything
	[[nodiscard]]
	auto crime_awake(
		entt::registry const & registry,
		entt::entity const character
	) -> bool;

	// returns true if the character is awake and sees the other
	[[nodiscard]]
	auto crime_sees(
		entt::registry const & registry,
		entt::entity const character,
		entt::entity const other
	) -> bool;

	// returns true if the character lives in the household
	[[nodiscard]]
	auto crime_lives(
		entt::registry const & registry,
		entt::entity const character,
		Household const household
	) -> bool;

	// returns true if the position is in the house or right outside of it
	[[nodiscard]]
	auto crime_near(Crime const & crime, ZonePosition const & position) -> bool;
}

// -----------------------------------------------------------------------------
// -- character inclination
// -----------------------------------------------------------------------------
// how far from honest someone is

namespace csim
{
	// in thousandths of a percent
	struct CharacterComponentInclination {
		// what it comes back to
		i32 rest { 0 };
		i32 level { 0 };
	};

	// returns an inclination, honest for most
	[[nodiscard]]
	auto character_inclination_sample(
		CharacterPersonality const & personality,
		SampleStream & stream
	) -> CharacterComponentInclination;

	// returns how far from honest the character is, from 0 to 100
	[[nodiscard]]
	auto character_inclination(
		entt::registry const & registry,
		entt::entity const character
	) -> i32;

	// makes the character more or less honest, in percent
	auto character_inclination_shift(
		entt::registry & registry,
		entt::entity const character,
		i32 const change
	) -> void;

	// lets misery and hatred make people less honest, and time more so
	auto characters_inclination_drift(
		entt::registry & registry,
		CalendarTimestamp const now
	) -> void;
}
