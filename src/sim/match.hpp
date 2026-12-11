#pragma once

#include <sim/calendar.hpp>
#include <sim/schedule.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- team
// -----------------------------------------------------------------------------

namespace csim
{
	struct Team {
		u64 id;

		auto operator<=>(Team const &) const = default;
	};

	static constexpr u32 skTeamPlayers = 6u;

	struct TeamData {
		std::string name;
		std::vector<entt::entity> players;
		u32 wins;
		u32 losses;
	};

	// returns a new team without players
	[[nodiscard]]
	auto team_create(std::string const & name) -> Team;

	auto team_player_add(Team const team, entt::entity const player) -> void;

	[[nodiscard]]
	auto team_valid(Team const team) -> bool;

	[[nodiscard]]
	auto team_data(Team const team) -> TeamData const &;

	// every team, in creation order
	[[nodiscard]]
	auto teams() -> std::vector<Team>;

	struct CharacterComponentAthlete {
		Team team;
	};
}

// -----------------------------------------------------------------------------
// -- match
// -----------------------------------------------------------------------------
// every team plays on the last day of the week, and a few on every evening
//   before that, against a different team each time

namespace csim
{
	struct MatchField {
		ZoneRegion pitch;
		// where people watch from
		ZoneRegion stands;
	};

	auto match_field_add(MatchField const & field) -> void;

	[[nodiscard]]
	auto match_fields() -> srat::slice<MatchField const>;

	// drops every team and field
	auto matches_clear() -> void;

	struct Match {
		Team home;
		Team away;
		MatchField field;
		CalendarTimestamp start;
		CalendarTimestamp end;
	};

	// returns the day's matches, in the order they start
	[[nodiscard]]
	auto matches_on_day(u64 const dayIndex) -> std::vector<Match>;

	// adds the system that plays matches to the schedule
	auto matches_schedule_add(
		Schedule const schedule,
		u64 const worldSeed
	) -> void;
}
