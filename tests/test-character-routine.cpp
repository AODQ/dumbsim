#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-speech.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <vector>

static constexpr csim::Tile skTestFloor {
	.kind = csim::TileKind::Floor,
	.material = csim::TileMaterial::Concrete,
	.height = csim::TileHeight::Flat,
};

static constexpr csim::WorkShift skTestDayShift {
	.weekdays = 0b111111u,
	.start = { 9u * csim::skCalendarTicksPerHour },
	.length = { 8u * csim::skCalendarTicksPerHour },
};

static constexpr csim::WorkShift skTestNightShift {
	.weekdays = 0b111111u,
	.start = { 21u * csim::skCalendarTicksPerHour },
	.length = { 8u * csim::skCalendarTicksPerHour },
};

// a home and an office on open ground, with the routine, agenda, movement
//   and conversation systems
struct TestRoutine {
	entt::registry registry;
	csim::Zone zone;
	csim::ZoneRegion home;
	csim::ZoneRegion office;
	csim::WorldSite homeSite;
	csim::WorldSite officeSite;
	csim::Household household;
	csim::Workplace workplace;
	csim::Schedule schedule;
	csim::Executor executor;
	csim::CalendarTimestamp timestamp;
	std::vector<entt::entity> characters;
};

static
auto test_routine_create(
	TestRoutine & routine,
	csim::CalendarTimestamp const start
) -> void
{
	// -- world
	csim::speech_clear();
	routine.zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 40u, 20u },
			.fill = skTestFloor,
		}
	);
	routine.home = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "home",
			.zone = routine.zone,
			.bounds = { { 2, 2 }, { 8, 8 } },
		}
	);
	routine.office = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "office",
			.zone = routine.zone,
			.bounds = { { 28, 2 }, { 36, 10 } },
		}
	);
	routine.homeSite = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "home",
			.kind = csim::WorldSiteKind::Home,
		}
	);
	csim::world_site_area_add(
		routine.homeSite,
		{ .region = routine.home, .role = csim::WorldSiteAreaRole::General }
	);
	routine.officeSite = csim::world_site_create(
		csim::WorldSiteCreateInfo {
			.name = "office",
			.kind = csim::WorldSiteKind::Workplace,
		}
	);
	csim::world_site_area_add(
		routine.officeSite,
		{ .region = routine.office, .role = csim::WorldSiteAreaRole::Desks }
	);
	routine.household = csim::household_create(
		csim::HouseholdCreateInfo {
			.name = "test",
			.home = routine.homeSite,
			.channel = {},
			.food = csim::skHouseholdFoodMax,
		}
	);
	routine.workplace = (
		csim::workplace_create(
			csim::WorkplaceCreateInfo { .name = "office", .site = routine.officeSite }
		)
	);

	// -- systems in the same order as the town
	routine.schedule = csim::schedule_create();
	csim::characters_perception_schedule_add(routine.schedule);
	csim::characters_memory_schedule_add(routine.schedule);
	csim::characters_conversation_schedule_add(routine.schedule, 1u);
	csim::characters_routine_schedule_add(routine.schedule);
	csim::characters_agenda_schedule_add(routine.schedule, 1u);
	csim::characters_speech_schedule_add(routine.schedule, 1u);
	csim::characters_schedule_add(routine.schedule);
	csim::speech_schedule_add(routine.schedule);
	routine.executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 16u }
		)
	);
	routine.timestamp = start;
}

static
auto test_routine_destroy(TestRoutine & routine) -> void
{
	srat::slice<csim::Conversation const> const activeSlice = (
		csim::conversations_active()
	);
	std::vector<csim::Conversation> const active(
		activeSlice.begin(),
		activeSlice.end()
	);
	for (csim::Conversation const conversation : active) {
		csim::conversation_destroy(conversation);
	}
	for (entt::entity const character : routine.characters) {
		csim::character_destroy(routine.registry, character);
	}
	csim::executor_destroy(routine.executor);
	csim::schedule_destroy(routine.schedule);
	csim::workplace_destroy(routine.workplace);
	csim::household_destroy(routine.household);
	csim::world_site_destroy(routine.officeSite);
	csim::world_site_destroy(routine.homeSite);
	csim::zone_region_destroy(routine.office);
	csim::zone_region_destroy(routine.home);
	csim::zone_destroy(routine.zone);
	csim::speech_clear();
}

// spawns a worker at home with the shift
static
auto test_routine_spawn(
	TestRoutine & routine,
	i32v2 const position,
	csim::WorkShift const & shift
) -> entt::entity
{
	entt::registry & registry = routine.registry;
	entt::entity const character = (
		csim::character_create(
			registry,
			csim::CharacterCreateInfo {
				.position = { .zone = routine.zone, .position = position },
				.speed = csim::skCharacterWalkSpeed,
			}
		)
	);
	registry.emplace<csim::CharacterComponentAgenda>(character);
	registry.emplace<csim::CharacterComponentPerception>(character);
	registry.emplace<csim::CharacterComponentConversation>(character);
	registry.emplace<csim::CharacterComponentMemory>(character);
	registry.emplace<csim::CharacterComponentAppearance>(
		character,
		csim::CharacterComponentAppearance {
			.value = {
				.face = static_cast<u16>(routine.characters.size()),
				.voice = static_cast<u16>(routine.characters.size()),
				.traits = { 0x1249u * (routine.characters.size() + 1u) },
			},
		}
	);
	registry.emplace<csim::CharacterComponentActivity>(
		character,
		csim::CharacterComponentActivity {
			.kind = csim::CharacterActivityKind::Idle,
			.until = {},
		}
	);
	registry.emplace<csim::CharacterComponentHousehold>(
		character,
		csim::CharacterComponentHousehold { .household = routine.household }
	);
	registry.emplace<csim::CharacterComponentJob>(
		character,
		csim::CharacterComponentJob {
			.workplace = routine.workplace,
			.desks = routine.office,
			.shift = shift,
		}
	);
	csim::household_member_add(routine.household, character);
	csim::workplace_worker_add(routine.workplace, character);
	routine.characters.emplace_back(character);
	return character;
}

static
auto test_routine_run(
	TestRoutine & routine,
	csim::CalendarDuration const duration
) -> void
{
	csim::CalendarTimestamp const end = routine.timestamp + duration;
	while (routine.timestamp < end) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = routine.schedule,
				.executor = routine.executor,
				.registry = routine.registry,
				.timestamp = routine.timestamp,
			}
		);
		routine.timestamp = routine.timestamp + csim::CalendarDuration { 1u };
	}
}

// returns the entries of the purpose, in time order
static
auto test_routine_entries(
	TestRoutine const & routine,
	entt::entity const character,
	csim::CharacterAgendaPurpose const purpose
) -> std::vector<csim::CharacterAgendaEntry>
{
	auto const & agenda = (
		routine.registry.get<csim::CharacterComponentAgenda>(character)
	);
	std::vector<csim::CharacterAgendaEntry> entries {};
	for (csim::CharacterAgendaEntry const & entry : agenda.entries()) {
		if (entry.purpose == purpose) { entries.emplace_back(entry); }
	}
	return entries;
}

static
auto test_routine_working(
	TestRoutine const & routine,
	entt::entity const character
) -> bool
{
	return (
		routine.registry.get<csim::CharacterComponentActivity>(character).kind
		== csim::CharacterActivityKind::Working
	);
}

static
auto test_routine_sleeping(
	TestRoutine const & routine,
	entt::entity const character
) -> bool
{
	return (
		routine.registry.get<csim::CharacterComponentActivity>(character).kind
		== csim::CharacterActivityKind::Sleeping
	);
}

static
auto test_routine_inside(
	TestRoutine const & routine,
	entt::entity const character,
	csim::ZoneRegion const region
) -> bool
{
	csim::ZonePosition const position = (
		routine.registry.get<csim::CharacterComponentPosition>(character).value
	);
	return csim::zone_region_contains(region, position);
}

// -----------------------------------------------------------------------------
// -- planning
// -----------------------------------------------------------------------------

TEST_CASE("character routine [a week of sleep ends an hour before work]") {
	// arrange
	TestRoutine routine;
	test_routine_create(routine, { 0u });
	entt::entity const worker = (
		test_routine_spawn(routine, { 4, 4 }, skTestDayShift)
	);

	// act
	test_routine_run(routine, csim::CalendarDuration { 1u });

	// check
	std::vector<csim::CharacterAgendaEntry> const work = (
		test_routine_entries(
			routine,
			worker,
			csim::CharacterAgendaPurpose::Work
		)
	);
	std::vector<csim::CharacterAgendaEntry> const sleep = (
		test_routine_entries(
			routine,
			worker,
			csim::CharacterAgendaPurpose::Sleep
		)
	);
	// -- every day of the coming week
	CHECK(work.size() == 7u);
	CHECK(sleep.size() == 7u);
	for (csim::CharacterAgendaEntry const & shift : work) {
		bool const rested = (
			std::ranges::any_of(
				sleep,
				[&](csim::CharacterAgendaEntry const & night) {
					return night.end + csim::calendar_hours(1u) == shift.start;
				}
			)
		);
		CHECK(rested);
	}
	CHECK(sleep[0].start.tick == 0u);
	CHECK(sleep[0].end.tick == csim::calendar_hours(8u).ticks);

	test_routine_destroy(routine);
}

TEST_CASE("character routine [night workers sleep through the afternoon]") {
	// arrange
	TestRoutine routine;
	test_routine_create(routine, { 0u });
	entt::entity const worker = (
		test_routine_spawn(routine, { 4, 4 }, skTestNightShift)
	);

	// act
	test_routine_run(routine, csim::CalendarDuration { 1u });

	// check
	std::vector<csim::CharacterAgendaEntry> const sleep = (
		test_routine_entries(
			routine,
			worker,
			csim::CharacterAgendaPurpose::Sleep
		)
	);
	REQUIRE_FALSE(sleep.empty());
	CHECK(csim::calendar_date(sleep[0].start).hour == 12u);
	CHECK(csim::calendar_date(sleep[0].end).hour == 20u);

	test_routine_destroy(routine);
}

// -----------------------------------------------------------------------------
// -- attending
// -----------------------------------------------------------------------------

TEST_CASE("character routine [workers go to work, then home to sleep]") {
	// arrange
	// -- start an hour before the shift, planned when nothing is yet
	TestRoutine routine;
	test_routine_create(routine, { 8u * csim::skCalendarTicksPerHour });
	entt::entity const worker = (
		test_routine_spawn(routine, { 4, 4 }, skTestDayShift)
	);

	// act and check
	// -- working mid morning
	test_routine_run(routine, csim::calendar_hours(2u));
	CHECK(test_routine_working(routine, worker));
	CHECK(test_routine_inside(routine, worker, routine.office));

	// -- asleep at home after midnight
	csim::CalendarDuration const untilNight {
		csim::calendar_hours(14u).ticks + csim::calendar_minutes(30u).ticks
	};
	test_routine_run(routine, untilNight);
	CHECK(test_routine_sleeping(routine, worker));
	CHECK(test_routine_inside(routine, worker, routine.home));

	test_routine_destroy(routine);
}

TEST_CASE("character routine [workers leave early to start on time]") {
	// arrange
	TestRoutine routine;
	test_routine_create(routine, { 8u * csim::skCalendarTicksPerHour });
	entt::entity const worker = (
		test_routine_spawn(routine, { 4, 4 }, skTestDayShift)
	);

	// act
	test_routine_run(routine, csim::calendar_hours(1u));

	// check
	CHECK(test_routine_inside(routine, worker, routine.office));
	CHECK(test_routine_working(routine, worker));

	test_routine_destroy(routine);
}

TEST_CASE("character routine [coworkers learn where each other works]") {
	// arrange
	TestRoutine routine;
	test_routine_create(routine, { 0u });
	srat::array<entt::entity, 3> const workers {{
		test_routine_spawn(routine, { 3, 3 }, skTestDayShift),
		test_routine_spawn(routine, { 5, 3 }, skTestDayShift),
		test_routine_spawn(routine, { 7, 3 }, skTestDayShift),
	}};

	// act
	// -- three work days and the night after them
	test_routine_run(routine, csim::calendar_days(4u));

	// check
	for (entt::entity const worker : workers) {
		auto const & memory = (
			routine.registry.get<csim::CharacterComponentMemory>(worker)
		);
		for (entt::entity const coworker : workers) {
			if (coworker == worker) { continue; }
			std::optional<csim::MemoryPersona> const persona = (
				memory.personas().believedPersona(coworker)
			);
			REQUIRE(persona.has_value());
			bool const worksAtOffice = (
				std::ranges::any_of(
					memory.factsAbout(*persona),
					[&](csim::MemoryFact const & fact) {
						return (
							fact.kind == csim::MemoryFactKind::WorksAt
							&& fact.site.id == routine.officeSite.id
						);
					}
				)
			);
			CHECK(worksAtOffice);
		}
	}

	test_routine_destroy(routine);
}

TEST_CASE("character routine [sleepers don't start conversations]") {
	// arrange
	TestRoutine routine;
	test_routine_create(routine, { 0u });
	entt::entity const a = (
		test_routine_spawn(routine, { 4, 4 }, skTestDayShift)
	);
	entt::entity const b = (
		test_routine_spawn(routine, { 6, 4 }, skTestDayShift)
	);

	// act
	test_routine_run(routine, csim::calendar_hours(2u));

	// check
	CHECK(test_routine_sleeping(routine, a));
	CHECK(test_routine_sleeping(routine, b));
	CHECK(csim::conversations_active().empty());

	test_routine_destroy(routine);
}
