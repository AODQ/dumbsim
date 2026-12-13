#include <sim/character-routine.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/faith.hpp>
#include <sim/match.hpp>
#include <sim/sampler.hpp>
#include <sim/character.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// days of work and sleep kept on the agenda ahead
static constexpr u64 skImplRoutinePlanDays = 7u;

// how long a night's sleep is, and how long before work it ends
static constexpr csim::CalendarDuration skImplRoutineSleepLength {
	8u * csim::skCalendarTicksPerHour
};
static constexpr csim::CalendarDuration skImplRoutineWakeBeforeWork {
	1u * csim::skCalendarTicksPerHour
};

// adds the entry from `now` on, unless it is already over or overlaps
static
auto impl_routine_entry_add(
	csim::CharacterComponentAgenda & agenda,
	csim::CharacterAgendaEntry const & entry,
	csim::CalendarTimestamp const now
) -> void
{
	if (entry.end <= now) { return; }
	csim::CharacterAgendaEntry clipped = entry;
	clipped.start = std::max(entry.start, now);

	// opening up comes before anything else
	if (csim::world_site_valid(clipped.opens)) {
		agenda.clear(clipped.start, clipped.end);
	}
	if (agenda.overlaps(clipped.start, clipped.end)) { return; }
	bool const added = agenda.add(clipped);
	SRAT_ASSERT(added);
}

// adds the day's sleep, ending an hour before the shift would start, and the
//   shift itself when it is a work day
static
auto impl_routine_day_plan(
	csim::CharacterComponentAgenda & agenda,
	csim::CharacterComponentJob const & job,
	csim::ZoneRegion const home,
	csim::CalendarTimestamp const dayStart,
	csim::CalendarTimestamp const now
) -> void
{
	// -- sleep
	csim::CalendarTimestamp const workStart = dayStart + job.shift.start;
	csim::CalendarDuration const beforeWork {
		skImplRoutineWakeBeforeWork.ticks + skImplRoutineSleepLength.ticks
	};
	if (workStart.tick > skImplRoutineWakeBeforeWork.ticks) {
		// the first night may start before the game does
		csim::CalendarTimestamp const bed {
			workStart.tick - std::min(workStart.tick, beforeWork.ticks)
		};
		impl_routine_entry_add(
			agenda,
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Sleep,
				.region = home,
				.start = bed,
				.end = workStart - skImplRoutineWakeBeforeWork,
			},
			now
		);
	}

	// -- work
	u32 const weekday = csim::calendar_date(dayStart).weekday;
	if (!csim::work_shift_on_weekday(job.shift, weekday)) { return; }
	impl_routine_entry_add(
		agenda,
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Work,
			.region = job.desks,
			.start = workStart,
			.end = workStart + job.shift.length,
			.opens = (
				job.role == csim::JobRole::Manager
				? csim::workplace_site(job.workplace)
				: csim::WorldSite {}
			),
		},
		now
	);
}

// chance of going to worship in a week
static constexpr f32 skImplRoutineWorshipChance = 0.85f;

// hours services start, and how long they are
static constexpr u64 skImplRoutineServiceHour = 9u;
static constexpr u64 skImplRoutineServiceLateHour = 11u;
static constexpr csim::CalendarDuration skImplRoutineServiceLength = (
	csim::calendar_hours(1u)
);

// chance of going to watch a match, for fans and for anyone else
static constexpr f32 skImplRoutineWatchFanChance = 0.6f;
static constexpr f32 skImplRoutineWatchChance = 0.12f;

// how much less likely on an evening than on the day of rest
static constexpr f32 skImplRoutineWatchEvening = 0.3f;

// liking from which someone is a fan
static constexpr i32 skImplRoutineFan = 15;

// adds worship on the day of rest, and playing in or watching a match
static
auto impl_routine_leisure_plan(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterComponentAgenda & agenda,
	u64 const dayIndex,
	csim::CalendarTimestamp const now
) -> void
{
	bool const restDay = (
		csim::calendar_weekday(dayIndex) == csim::skCalendarDaysPerWeek - 1u
	);
	csim::CalendarTimestamp const dayStart = csim::calendar_day_start(dayIndex);
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = dayIndex,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("routine-leisure"),
		}
	);

	// -- worship, at one service or the other
	auto const * const faith = (
		registry.try_get<csim::CharacterComponentFaith>(character)
	);
	bool const worships = stream.nextChance(skImplRoutineWorshipChance);
	bool const early = stream.nextChance(0.5f);
	bool const believes = faith && faith->faith != csim::Faith::None;
	if (restDay && believes && worships) {
		for (bool const other : { false, true }) {
			bool const atEarly = early != other;
			csim::CalendarTimestamp const start = (
				dayStart
				+ csim::calendar_hours(
					atEarly
					? skImplRoutineServiceHour
					: skImplRoutineServiceLateHour
				)
			);
			csim::CalendarTimestamp const end = (
				start + skImplRoutineServiceLength
			);
			if (agenda.overlaps(start, end)) { continue; }
			impl_routine_entry_add(
				agenda,
				csim::CharacterAgendaEntry {
					.purpose = csim::CharacterAgendaPurpose::Worship,
					.region = faith->church,
					.start = start,
					.end = end,
				},
				now
			);
			break;
		}
	}

	// -- play
	std::vector<csim::Match> const matches = csim::matches_on_day(dayIndex);
	auto const * const athlete = (
		registry.try_get<csim::CharacterComponentAthlete>(character)
	);
	for (csim::Match const & match : matches) {
		bool const plays = (
			athlete && (match.home == athlete->team || match.away == athlete->team)
		);
		if (!plays) { continue; }
		impl_routine_entry_add(
			agenda,
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Play,
				.region = match.field.pitch,
				.start = match.start,
				.end = match.end,
			},
			now
		);
	}

	// -- or watch, whichever has the team it likes the most
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (athlete || !memory || matches.empty()) { return; }
	usize watched = (
		stream.nextU32Range(0u, static_cast<u32>(matches.size()))
	);
	i32 most = skImplRoutineFan - 1;
	for (usize index = 0u; index < matches.size(); ++index) {
		i32 const liking = std::max(
			memory->liking(matches[index].home),
			memory->liking(matches[index].away)
		);
		if (liking <= most) { continue; }
		most = liking;
		watched = index;
	}
	bool const fan = most >= skImplRoutineFan;
	f32 const keen = (
		fan ? skImplRoutineWatchFanChance : skImplRoutineWatchChance
	);
	bool const goes = stream.nextChance(
		restDay ? keen : keen * skImplRoutineWatchEvening
	);
	if (!goes) { return; }
	impl_routine_entry_add(
		agenda,
		csim::CharacterAgendaEntry {
			.purpose = csim::CharacterAgendaPurpose::Watch,
			.region = matches[watched].field.stands,
			.start = matches[watched].start,
			.end = matches[watched].end,
		},
		now
	);
}

// returns the activity an agenda purpose is carried out as, if any
static
auto impl_routine_activity_of(
	csim::CharacterAgendaPurpose const purpose
) -> csim::CharacterActivityKind
{
	switch (purpose) {
		case csim::CharacterAgendaPurpose::Work:
		case csim::CharacterAgendaPurpose::Deliver:
		case csim::CharacterAgendaPurpose::Investigate:
			return csim::CharacterActivityKind::Working;
		case csim::CharacterAgendaPurpose::Sleep:
		case csim::CharacterAgendaPurpose::Jail:
			return csim::CharacterActivityKind::Sleeping;
		// -- not part of the routine
		case csim::CharacterAgendaPurpose::Meet:
		case csim::CharacterAgendaPurpose::Eat:
		case csim::CharacterAgendaPurpose::Dinner:
		case csim::CharacterAgendaPurpose::Shop:
		case csim::CharacterAgendaPurpose::Stock:
		case csim::CharacterAgendaPurpose::Visit:
		case csim::CharacterAgendaPurpose::Stroll:
		case csim::CharacterAgendaPurpose::Worship:
		case csim::CharacterAgendaPurpose::Play:
		case csim::CharacterAgendaPurpose::Watch:
		case csim::CharacterAgendaPurpose::Errand:
		case csim::CharacterAgendaPurpose::Lunch:
		case csim::CharacterAgendaPurpose::Follow:
		case csim::CharacterAgendaPurpose::Gather:
		case csim::CharacterAgendaPurpose::Wander:
		case csim::CharacterAgendaPurpose::Rob:
		case csim::CharacterAgendaPurpose::Flee:
		case csim::CharacterAgendaPurpose::Case:
		case csim::CharacterAgendaPurpose::Peek:
		case csim::CharacterAgendaPurpose::Fetch:
			break;
	}
	return csim::CharacterActivityKind::Idle;
}

// -----------------------------------------------------------------------------
// -- character routine
// -----------------------------------------------------------------------------

auto csim::characters_routine_plan(
	CharactersRoutineInfo const & routineInfo
) -> void
{
	CalendarTimestamp const now = routineInfo.timestamp;
	bool const newDay = now.tick % skCalendarTicksPerDay == 0u;
	CalendarTimestamp const today {
		now.tick - now.tick % skCalendarTicksPerDay
	};
	entt::registry & registry = routineInfo.registry;
	auto & jobs = registry.storage<CharacterComponentJob>();
	entt::entity const * const characters = jobs.data();
	executor_parallel_for(
		routineInfo.executor,
		static_cast<u32>(jobs.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch registry component data
				// a character only writes its own agenda
				entt::entity const character = characters[index];
				CharacterComponentJob const & job = jobs.get(character);
				auto & agenda = registry.get<CharacterComponentAgenda>(character);
				ZoneRegion const home = (
					household_bed_area(
						registry.get<CharacterComponentHousehold>(character).household
					)
				);

				// -- once a day, or when nothing is planned yet
				bool const planned = (
					std::ranges::any_of(
						agenda.entries(),
						[](CharacterAgendaEntry const & entry) {
							return (
								entry.purpose == CharacterAgendaPurpose::Work
								|| entry.purpose == CharacterAgendaPurpose::Sleep
							);
						}
					)
				);
				if (!newDay && planned) { continue; }

				// -- every day of the coming week
				for (u64 day = 0u; day < skImplRoutinePlanDays; ++day) {
					impl_routine_day_plan(
						agenda,
						job,
						home,
						today + calendar_days(day),
						now
					);
				}

				// -- worship and matches, the day before, around work
				u64 const tomorrow = calendar_day_index(now) + 1u;
				if (tomorrow == 1u) {
					impl_routine_leisure_plan(
						registry,
						character,
						agenda,
						0u,
						now
					);
				}
				impl_routine_leisure_plan(
					registry,
					character,
					agenda,
					tomorrow,
					now
				);
			}
		}
	);
}

auto csim::characters_routine_attend(
	CharactersRoutineInfo const & routineInfo
) -> void
{
	entt::registry & registry = routineInfo.registry;
	CalendarTimestamp const now = routineInfo.timestamp;
	auto & jobs = registry.storage<CharacterComponentJob>();
	entt::entity const * const characters = jobs.data();
	executor_parallel_for(
		routineInfo.executor,
		static_cast<u32>(jobs.size()),
		[&](u32 const begin, u32 const end, u32 const) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch the activity the agenda calls for
				// a character only writes its own activity
				entt::entity const character = characters[index];
				auto & activity = (
					registry.get<CharacterComponentActivity>(character)
				);
				auto const & agenda = (
					registry.get<CharacterComponentAgenda>(character)
				);
				std::optional<CharacterAgendaEntry> const entry = (
					agenda.agendaAtTimestamp(now)
				);
				CharacterActivityKind const called = (
					entry
					? impl_routine_activity_of(entry->purpose)
					: CharacterActivityKind::Idle
				);

				// -- stop working or sleeping once no longer called for
				bool const routine = (
					activity.kind == CharacterActivityKind::Working
					|| activity.kind == CharacterActivityKind::Sleeping
				);
				if (routine && activity.kind != called) {
					activity = { .kind = CharacterActivityKind::Idle, .until = {} };
				}

				// -- start once there, and not talking
				if (activity.kind != CharacterActivityKind::Idle) { continue; }
				if (called == CharacterActivityKind::Idle) { continue; }
				ZonePosition const position = (
					registry.get<CharacterComponentPosition>(character).value
				);
				if (!zone_region_contains(entry->region, position)) { continue; }
				auto const * const conversation = (
					registry.try_get<CharacterComponentConversation>(character)
				);
				if (conversation && conversation->conversation.id != 0u) {
					continue;
				}
				activity = { .kind = called, .until = entry->end };
			}
		}
	);
}

auto csim::characters_routine_schedule_add(Schedule const schedule) -> void
{
	// -- plan
	srat::array<ScheduleSection, 6> const planSections {{
		schedule_section_read<Team>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<Household>(),
		schedule_section_write<CharacterComponentAgenda>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-routine-plan",
			.sections = { planSections.ptr(), planSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_routine_plan(
					CharactersRoutineInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- attend
	srat::array<ScheduleSection, 5> const attendSections {{
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_write<CharacterComponentActivity>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-routine-attend",
			.sections = { attendSections.ptr(), attendSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_routine_attend(
					CharactersRoutineInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}

auto csim::character_on_shift(
	entt::registry const & registry,
	entt::entity const character,
	CalendarTimestamp const now
) -> bool
{
	auto const * const job = registry.try_get<CharacterComponentJob>(character);
	if (!job) { return false; }
	u64 const day = calendar_day_index(now);
	u64 const time = now.tick % skCalendarTicksPerDay;
	u64 const start = job->shift.start.ticks;
	u64 const end = start + job->shift.length.ticks;
	bool const today = (
		work_shift_on_weekday(job->shift, calendar_weekday(day))
		&& time >= start
		&& time < end
	);
	bool const lastNight = (
		day > 0u
		&& end > skCalendarTicksPerDay
		&& work_shift_on_weekday(job->shift, calendar_weekday(day - 1u))
		&& time < end - skCalendarTicksPerDay
	);
	return today || lastNight;
}
