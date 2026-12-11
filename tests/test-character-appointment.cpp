#include <sim/character-agenda.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-appointment.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/household.hpp>
#include <sim/memory-event.hpp>

#include <doctest/doctest.h>

#include <vector>

using Kind = csim::MemoryTieKind;
using Purpose = csim::CharacterAgendaPurpose;

// three people who know each other, two at home and one far away
struct TestAppointment {
	entt::registry registry;
	csim::Zone zone;
	csim::ZoneRegion home;
	csim::WorldSite site;
	csim::CommsChannel channel;
	csim::Household household;
	std::vector<entt::entity> people;
};

static
auto test_appointment_create(TestAppointment & test) -> void
{
	// -- world
	csim::memory_events_clear();
	csim::character_appointments_clear();
	test.zone = (
		csim::zone_create(
			csim::ZoneCreateInfo {
				.debugName = "test",
				.worldOrigin = { 0, 0 },
				.level = 0,
				.dim = { 40u, 20u },
				.fill = {
					.kind = csim::TileKind::Floor,
					.material = csim::TileMaterial::Concrete,
					.height = csim::TileHeight::Flat,
				},
			}
		)
	);
	test.home = (
		csim::zone_region_create(
			csim::ZoneRegionCreateInfo {
				.name = "home",
				.zone = test.zone,
				.bounds = { { 2, 2 }, { 8, 8 } },
			}
		)
	);
	test.site = (
		csim::world_site_create(
			csim::WorldSiteCreateInfo {
				.name = "home",
				.kind = csim::WorldSiteKind::Home,
			}
		)
	);
	csim::world_site_area_add(
		test.site,
		{ .region = test.home, .role = csim::WorldSiteAreaRole::General }
	);
	test.channel = (
		csim::comms_channel_create(
			csim::CommsChannelCreateInfo { .name = "test" }
		)
	);
	test.household = (
		csim::household_create(
			csim::HouseholdCreateInfo {
				.name = "test",
				.home = test.site,
				.channel = test.channel,
				.food = 5u,
			}
		)
	);

	// -- people
	entt::registry & registry = test.registry;
	for (i32v2 const position : { i32v2 { 3, 3 }, { 5, 3 }, { 30, 10 } }) {
		entt::entity const person = (
			csim::character_create(
				registry,
				csim::CharacterCreateInfo {
					.position = { .zone = test.zone, .position = position },
					.speed = csim::skCharacterWalkSpeed,
				}
			)
		);
		registry.emplace<csim::CharacterComponentMemory>(person);
		registry.emplace<csim::CharacterComponentAgenda>(person);
		csim::household_member_add(test.household, person);
		test.people.emplace_back(person);
	}
	for (entt::entity const person : test.people) {
		for (entt::entity const other : test.people) {
			if (other == person) { continue; }
			u16 const face = static_cast<u16>(entt::to_integral(other));
			registry.get<csim::CharacterComponentMemory>(person).observe(
				csim::MemoryPersonaObservation {
					.entity = other,
					.appearance = {
						.face = face,
						.voice = 0u,
						.traits = {},
					},
					.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
					.name = std::nullopt,
				},
				{}
			);
		}
	}
}

static
auto test_appointment_destroy(TestAppointment & test) -> void
{
	for (entt::entity const person : test.people) {
		csim::character_destroy(test.registry, person);
	}
	csim::household_destroy(test.household);
	csim::comms_channel_destroy(test.channel);
	csim::world_site_destroy(test.site);
	csim::zone_region_destroy(test.home);
	csim::zone_destroy(test.zone);
	csim::character_appointments_clear();
	csim::memory_events_clear();
}

static
auto test_info(
	TestAppointment & test,
	csim::CalendarTimestamp const timestamp
) -> csim::CharactersAppointmentInfo
{
	return csim::CharactersAppointmentInfo {
		.registry = test.registry,
		.timestamp = timestamp,
		.worldSeed = 1u,
		.worker = 0u,
	};
}

// returns how much one of the people likes another
static
auto test_liking(
	TestAppointment const & test,
	usize const person,
	usize const other
) -> i32
{
	auto const & memory = (
		test.registry.get<csim::CharacterComponentMemory>(test.people[person])
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory.personas().believedPersona(test.people[other])
	);
	REQUIRE(persona.has_value());
	return memory.liking(*persona);
}

TEST_CASE("character appointment [those who came mind those who didn't]") {
	// arrange
	TestAppointment test;
	test_appointment_create(test);
	csim::CalendarTimestamp const start = csim::calendar_timestamp_at(0u, 18u, 0u);
	csim::character_appointment_add(
		csim::CharacterAppointment {
			.region = test.home,
			.start = start,
			.length = csim::calendar_hours(8u),
			.people = test.people,
		}
	);

	// -- not right away
	csim::characters_absence_notice(
		test_info(test, start + csim::calendar_minutes(10u))
	);
	CHECK(csim::memory_events().empty());

	// -- but after a while, once
	for (u64 const minutes : { 30u, 40u }) {
		csim::characters_absence_notice(
			test_info(test, start + csim::calendar_minutes(minutes))
		);
	}
	REQUIRE(csim::memory_events().size() == 1u);
	csim::MemoryEventCreateInfo const & info = (
		csim::memory_event_info(csim::memory_events()[0])
	);
	CHECK(info.action == csim::MemoryAction::StoodUp);
	CHECK(info.actors[0] == test.people[2]);

	// check
	CHECK(test_liking(test, 0u, 2u) < 0);
	CHECK(test_liking(test, 1u, 2u) < 0);
	CHECK(test_liking(test, 0u, 1u) == 0);
	CHECK(test_liking(test, 2u, 0u) == 0);

	test_appointment_destroy(test);
}

TEST_CASE("character appointment [dinner is when most have time]") {
	// arrange
	// -- one works late, until an hour before the last possible dinner
	TestAppointment test;
	test_appointment_create(test);
	csim::CalendarTimestamp const morning = csim::calendar_timestamp_at(0u, 5u, 0u);
	auto & busy = (
		test.registry.get<csim::CharacterComponentAgenda>(test.people[2])
	);
	REQUIRE(
		busy.add(
			csim::CharacterAgendaEntry {
				.purpose = Purpose::Work,
				.region = test.home,
				.start = csim::calendar_timestamp_at(0u, 12u, 0u),
				.end = csim::calendar_timestamp_at(0u, 20u, 0u),
			}
		)
	);
	csim::households_leader_choose(
		csim::HouseholdsLeaderChooseInfo { .timestamp = {}, .worldSeed = 1u }
	);

	// act
	csim::characters_dinner_plan(test_info(test, morning));
	csim::comms_commit();

	// check
	u32 invited = 0u;
	for (entt::entity const person : test.people) {
		auto const & agenda = (
			test.registry.get<csim::CharacterComponentAgenda>(person)
		);
		for (csim::CharacterAgendaEntry const & entry : agenda.entries()) {
			if (entry.purpose != Purpose::Dinner) { continue; }
			invited += 1u;
			CHECK(entry.region == test.home);
			CHECK(entry.start >= csim::calendar_timestamp_at(0u, 20u, 0u));
		}
	}
	CHECK(invited >= 2u);
	CHECK(csim::comms_channel_messages(test.channel).size() == 1u);

	test_appointment_destroy(test);
}

TEST_CASE("character appointment [coworkers mind those who are late]") {
	// arrange
	// -- everyone works where only two of them are
	TestAppointment test;
	test_appointment_create(test);
	for (entt::entity const person : test.people) {
		test.registry.emplace<csim::CharacterComponentJob>(
			person,
			csim::CharacterComponentJob {
				.workplace = {},
				.desks = test.home,
				.shift = {
					.weekdays = 0b111111u,
					.start = csim::calendar_hours(9u),
					.length = csim::calendar_hours(8u),
				},
			}
		);
	}

	// -- not before they are late
	csim::characters_absence_notice(
		test_info(test, csim::calendar_timestamp_at(0u, 9u, 0u))
	);
	CHECK(csim::memory_events().empty());
	csim::characters_absence_notice(
		test_info(test, csim::calendar_timestamp_at(0u, 9u, 30u))
	);

	// check
	REQUIRE(csim::memory_events().size() == 1u);
	CHECK(test_liking(test, 0u, 2u) < 0);
	CHECK(test_liking(test, 1u, 2u) < 0);
	CHECK(test_liking(test, 0u, 1u) == 0);

	test_appointment_destroy(test);
}

TEST_CASE("character appointment [a sixteenth late, up to five minutes]") {
	auto const grace = csim::character_appointment_grace;
	CHECK(grace(csim::calendar_hours(8u)) == csim::calendar_minutes(30u));
	CHECK(grace(csim::calendar_hours(1u)) == csim::calendar_minutes(5u));
	CHECK(grace(csim::calendar_hours(2u)) == csim::calendar_minutes(10u));
	CHECK(grace(csim::calendar_hours(6u)) == csim::calendar_minutes(25u));
}
