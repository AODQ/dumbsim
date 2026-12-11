#include <sim/match.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-memory.hpp>
#include <sim/character.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// when the first matches start, how long each is, and how far apart
static constexpr csim::CalendarDuration skImplMatchFirst = (
	csim::calendar_hours(13u)
);
static constexpr csim::CalendarDuration skImplMatchLength = (
	csim::calendar_hours(1u)
);
static constexpr csim::CalendarDuration skImplMatchApart = (
	csim::calendar_hours(2u)
);

// ticks between a player running somewhere else
static constexpr u64 skImplMatchRunInterval = 6u;

// most goals a team scores
static constexpr u32 skImplMatchGoalsMax = 6u;

// liking from which someone is a fan, and as much the other way a hater
static constexpr i32 skImplMatchFan = 15;

// most a result makes anyone like or hate a team
static constexpr i32 skImplMatchLikingMax = 90;

static
auto impl_teams() -> std::vector<csim::TeamData> &
{
	static std::vector<csim::TeamData> sTeams {};
	return sTeams;
}

static
auto impl_match_fields() -> std::vector<csim::MatchField> &
{
	static std::vector<csim::MatchField> sFields {};
	return sFields;
}

// teams are numbered from one
static
auto impl_team_data(csim::Team const team) -> csim::TeamData &
{
	SRAT_ASSERT(csim::team_valid(team));
	return impl_teams()[team.id - 1u];
}

// -----------------------------------------------------------------------------
// -- team
// -----------------------------------------------------------------------------

auto csim::team_create(std::string const & name) -> Team
{
	impl_teams().emplace_back(
		TeamData { .name = name, .players = {}, .wins = 0u, .losses = 0u }
	);
	return { impl_teams().size() };
}

auto csim::team_player_add(
	Team const team,
	entt::entity const player
) -> void
{
	impl_team_data(team).players.emplace_back(player);
}

auto csim::team_valid(Team const team) -> bool
{
	return team.id != 0u && team.id <= impl_teams().size();
}

auto csim::team_data(Team const team) -> TeamData const &
{
	return impl_team_data(team);
}

auto csim::teams() -> std::vector<Team>
{
	std::vector<Team> all {};
	for (u64 id = 1u; id <= impl_teams().size(); ++id) {
		all.emplace_back(Team { id });
	}
	return all;
}

// -----------------------------------------------------------------------------
// -- match
// -----------------------------------------------------------------------------

auto csim::match_field_add(MatchField const & field) -> void
{
	impl_match_fields().emplace_back(field);
}

auto csim::match_fields() -> srat::slice<MatchField const>
{
	std::vector<MatchField> const & fields = impl_match_fields();
	if (fields.empty()) { return {}; }
	return { fields.data(), fields.size() };
}

auto csim::matches_clear() -> void
{
	impl_teams().clear();
	impl_match_fields().clear();
}

// when matches start on the days before the main one
static constexpr csim::CalendarDuration skImplMatchEvening = (
	csim::calendar_hours(19u)
);

auto csim::matches_on_day(u64 const dayIndex) -> std::vector<Match>
{
	// -- someone to play and somewhere to
	std::vector<MatchField> const & fields = impl_match_fields();
	usize const count = impl_teams().size() / 2u * 2u;
	if (fields.empty() || count < 2u) { return {}; }
	u32 const weekday = calendar_weekday(dayIndex);
	bool const main = weekday == skCalendarDaysPerWeek - 1u;

	// -- the first team stays while all the others move round each time
	u64 const week = calendar_week_index(calendar_day_start(dayIndex));
	u64 const round = main ? week : dayIndex;
	auto const teamAt = [&](usize const seat) {
		u64 const others = count - 1u;
		u64 const turn = seat == 0u ? 0u : 1u + (seat - 1u + round) % others;
		return Team { turn + 1u };
	};

	// -- everyone on the main day, one match to a field on the others
	usize const pairs = main ? count / 2u : std::min(count / 2u, fields.size());
	CalendarTimestamp const first = (
		calendar_day_start(dayIndex) + (main ? skImplMatchFirst : skImplMatchEvening)
	);
	std::vector<Match> matches {};
	for (usize pair = 0u; pair < pairs; ++pair) {
		CalendarTimestamp const start = (
			first + skImplMatchApart * (pair / fields.size())
		);
		matches.emplace_back(
			Match {
				.home = teamAt(pair),
				.away = teamAt(count - 1u - pair),
				.field = fields[pair % fields.size()],
				.start = start,
				.end = start + skImplMatchLength,
			}
		);
	}
	return matches;
}

// has every player run to somewhere else on the pitch now and then
static
auto impl_match_run(
	entt::registry & registry,
	csim::Match const & match,
	csim::CalendarTimestamp const timestamp,
	u64 const worldSeed,
	csim::PathScratch const scratch
) -> void
{
	for (csim::Team const team : { match.home, match.away }) {
		for (entt::entity const player : csim::team_data(team).players) {
			// -- on the pitch, in turns
			u64 const id = entt::to_integral(player);
			bool const turn = (timestamp.tick + id) % skImplMatchRunInterval == 0u;
			if (!turn || !registry.valid(player)) { continue; }
			csim::ZonePosition const position = (
				registry.get<csim::CharacterComponentPosition>(player).value
			);
			if (!csim::zone_region_contains(match.field.pitch, position)) {
				continue;
			}

			// -- to anywhere else on it
			csim::SampleStream stream = csim::SampleStream::create(
				csim::SampleStreamCreateInfo {
					.worldSeed = worldSeed,
					.time = timestamp.tick,
					.entity = id,
					.tag = csim::hash_tag("match-run"),
				}
			);
			std::optional<csim::ZonePosition> const tile = (
				csim::zone_region_free_tile_pick(match.field.pitch, stream)
			);
			if (!tile) { continue; }
			csim::character_path_set(
				registry,
				player,
				csim::world_path_find(
					csim::WorldPathFindInfo {
						.src = position,
						.dst = *tile,
						.scratch = scratch,
					}
				)
			);
		}
	}
}

// returns how much a result changes the liking of a team
static
auto impl_match_change(
	i32 const liking,
	bool const won,
	bool const watched,
	bool const beatFavorite
) -> i32
{
	// -- nobody warms to whoever beat their own team
	if (won && beatFavorite) { return watched ? -6 : -2; }
	bool const fan = liking >= skImplMatchFan;
	bool const hater = liking <= -skImplMatchFan;

	// -- those who were there
	if (watched && won) { return fan ? 8 : hater ? -6 : 10; }
	if (watched) { return fan ? -3 : 0; }

	// -- and those who care enough to hear of it
	if (won) { return fan ? 3 : hater ? -2 : 0; }
	return fan ? -1 : 0;
}

// decides who wins, and how everyone feels about it
static
auto impl_match_settle(
	entt::registry & registry,
	csim::Match const & match,
	csim::CalendarTimestamp const timestamp,
	u64 const worldSeed
) -> void
{
	// -- result
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = timestamp.tick,
			.entity = match.home.id,
			.tag = csim::hash_tag("match-result"),
		}
	);
	u32 const homeGoals = stream.nextU32Range(0u, skImplMatchGoalsMax + 1u);
	u32 const awayGoals = stream.nextU32Range(0u, skImplMatchGoalsMax + 1u);
	if (homeGoals == awayGoals) { return; }
	csim::Team const winner = homeGoals > awayGoals ? match.home : match.away;
	csim::Team const loser = homeGoals > awayGoals ? match.away : match.home;
	impl_team_data(winner).wins += 1u;
	impl_team_data(loser).losses += 1u;

	// -- feelings
	auto const view = registry.view<
		csim::CharacterComponentMemory,
		csim::CharacterComponentPosition const
	>();
	for (auto const [character, memory, position] : view.each()) {
		bool const watched = (
			csim::zone_region_contains(match.field.stands, position.value)
			|| csim::zone_region_contains(match.field.pitch, position.value)
		);
		bool const lost = memory.liking(loser) >= skImplMatchFan;
		bool const triumphs = memory.liking(winner) >= skImplMatchFan;
		i32 const joy = watched ? 10 : 4;
		if (lost != triumphs) {
			csim::character_mood_shift(
				registry,
				character,
				triumphs ? joy : -joy
			);
		}
		for (csim::Team const team : { winner, loser }) {
			bool const won = team == winner;
			i32 const liking = memory.liking(team);
			i32 const change = csim::memory_tie_change_limit(
				liking,
				impl_match_change(liking, won, watched, lost),
				skImplMatchLikingMax
			);
			if (change == 0) { continue; }
			memory.tiesMut().change(
				csim::skMemoryPersonaSelf,
				team,
				csim::MemoryTieKind::Liking,
				csim::MemoryTieReason {
					.action = (
						won
						? csim::MemoryAction::Victory
						: csim::MemoryAction::Defeat
					),
					.change = static_cast<i8>(change),
					.source = csim::skMemoryPersonaSelf,
					.timestamp = timestamp,
				}
			);
		}
	}
}

auto csim::matches_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 8> const sections {{
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<Team>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "matches-play",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				CalendarTimestamp const now = context.timestamp;
				PathScratch const scratch = (
					path_scratch_worker(executor_worker_index(context.executor))
				);
				for (
					Match const & match
					: matches_on_day(calendar_day_index(now))
				) {
					if (now >= match.start && now < match.end) {
						impl_match_run(
							context.registry,
							match,
							now,
							worldSeed,
							scratch
						);
					}
					if (now == match.end) {
						impl_match_settle(
							context.registry,
							match,
							now,
							worldSeed
						);
					}
				}
			},
		}
	);
}
