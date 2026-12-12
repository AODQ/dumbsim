#include <scenario/scenario.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character.hpp>
#include <sim/executor.hpp>

#include <doctest/doctest.h>

#include <algorithm>

using Trait = csim::CharacterTrait;

// -----------------------------------------------------------------------------
// -- suspects
// -----------------------------------------------------------------------------

// adds someone with the traits and name to the memory
static
auto test_known(
	csim::CharacterComponentMemory & memory,
	u32 const id,
	csim::CharacterTraits const & traits
) -> csim::MemoryPersona
{
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = entt::entity { id },
			.appearance = {
				.face = static_cast<u16>(id),
				.voice = static_cast<u16>(id),
				.traits = traits,
			},
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = csim::CharacterName { .given = 1u, .family = static_cast<u8>(id) },
		},
		{ 1u }
	);
}

static
auto test_looks(
	u32 const height,
	u32 const hair,
	u32 const top
) -> csim::CharacterTraits
{
	csim::CharacterTraits looks {};
	looks.set(Trait::Height, height);
	looks.set(Trait::HairColor, hair);
	looks.set(Trait::Top, top);
	return looks;
}

static
auto test_clue(csim::CharacterTraits const & traits) -> csim::CrimeClue
{
	return csim::CrimeClue {
		.name = std::nullopt,
		.traits = traits,
		.weight = 60u,
		.teller = entt::null,
		.timestamp = {},
	};
}

TEST_CASE("crime [suspects whoever fits the description]") {
	// arrange
	// -- two who look alike, and one who doesn't
	entt::registry registry;
	entt::entity const victim = registry.create();
	auto & memory = registry.emplace<csim::CharacterComponentMemory>(victim);
	csim::MemoryPersona const ana = (
		test_known(memory, 11u, test_looks(4u, 2u, 5u))
	);
	csim::MemoryPersona const ben = (
		test_known(memory, 12u, test_looks(4u, 2u, 5u))
	);
	test_known(memory, 13u, test_looks(2u, 1u, 3u));
	csim::CrimeInvestigation investigation {
		.crime = 0u,
		.home = {},
		.noticed = {},
		.clues = { test_clue(test_looks(4u, 2u, 5u)) },
		.asked = {},
		.accused = entt::null,
	};

	// -- either of the two
	std::vector<csim::CrimeSuspect> const two = (
		csim::crime_suspects(registry, victim, investigation)
	);
	REQUIRE(two.size() == 2u);
	CHECK(two[0].score == two[1].score);

	// -- rather the one who is disliked
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		ben,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Argument,
			.change = -60,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
	std::vector<csim::CrimeSuspect> const rather = (
		csim::crime_suspects(registry, victim, investigation)
	);
	CHECK(rather[0].persona == ben);

	// -- until someone saw the other
	csim::CrimeClue named = test_clue({});
	named.name = memory.personas().data(ana).name;
	investigation.clues.emplace_back(named);
	std::vector<csim::CrimeSuspect> const surely = (
		csim::crime_suspects(registry, victim, investigation)
	);
	CHECK(surely[0].persona == ana);
	CHECK(surely[0].score > rather[0].score);
}

TEST_CASE("crime [nobody suspects their own family]") {
	entt::registry registry;
	entt::entity const victim = registry.create();
	auto & memory = registry.emplace<csim::CharacterComponentMemory>(victim);
	csim::MemoryPersona const sister = (
		test_known(memory, 11u, test_looks(4u, 2u, 5u))
	);
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		sister,
		csim::MemoryTieKind::Household,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Cohabitation,
			.change = 100,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
	csim::CrimeInvestigation const investigation {
		.crime = 0u,
		.home = {},
		.noticed = {},
		.clues = { test_clue(test_looks(4u, 2u, 5u)) },
		.asked = {},
		.accused = entt::null,
	};
	CHECK(csim::crime_suspects(registry, victim, investigation).empty());
}

// -----------------------------------------------------------------------------
// -- town
// -----------------------------------------------------------------------------

TEST_CASE("crime [a house is broken into, and someone finds out]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		)
	);
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
		)
	);
	srat::slice<csim::Household const> const live = csim::households();
	entt::entity const thief = csim::household_members(live[0])[0];
	entt::entity const victim = csim::household_members(live[9])[0];

	// -- nobody robs themselves
	csim::WorldSite const own = csim::household_home(live[0]);
	csim::WorldSite const home = csim::household_home(live[9]);
	csim::character_inclination_shift(registry, thief, 100);
	CHECK_FALSE(csim::crime_plan(registry, thief, victim, own, {}));
	REQUIRE(csim::crime_plan(registry, thief, victim, home, {}));

	// -- nor plans two at once
	CHECK_FALSE(csim::crime_plan(registry, thief, victim, home, {}));

	// act
	bool robbing = false;
	u64 const ticks = csim::calendar_days(10u).ticks;
	for (u64 tick = 0u; tick < ticks; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
				.runInParallel = true,
			}
		);
		auto const & burglar = (
			registry.get<csim::CharacterComponentBurglar>(thief)
		);

		// -- only ever inside the house
		if (burglar.stage != csim::BurglarStage::Robbing) { continue; }
		robbing = true;
		CHECK(
			csim::world_site_contains(
				csim::household_home(live[9]),
				registry.get<csim::CharacterComponentPosition>(thief).value
			)
		);
	}

	// check
	csim::Crime const & crime = csim::crimes()[0];
	CHECK(crime.status != csim::CrimeStatus::Planned);
	CHECK(crime.status != csim::CrimeStatus::Underway);
	bool const happened = (
		crime.status == csim::CrimeStatus::Done
		|| crime.status == csim::CrimeStatus::Interrupted
	);
	REQUIRE(happened);
	if (crime.status == csim::CrimeStatus::Done) {
		CHECK(robbing);
		CHECK(crime.ended >= crime.started + csim::calendar_hours(1u));
	}

	// -- and those who live there know
	usize know = 0u;
	for (entt::entity const member : csim::household_members(live[9])) {
		auto const & component = (
			registry.get<csim::CharacterComponentInvestigation>(member)
		);
		know += component.cases.empty() ? 0u : 1u;
	}
	CHECK(know > 0u);

	// -- while the thief walks as ever
	CHECK(
		registry.get<csim::CharacterComponentMovement>(thief).speed
		== csim::skCharacterWalkSpeed
	);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(csim::crimes().empty());
}

// -----------------------------------------------------------------------------
// -- asking around
// -----------------------------------------------------------------------------

// returns a question from the asker about someone, by name
static
auto test_ask_about(
	entt::registry const & registry,
	entt::entity const asker,
	entt::entity const asked,
	entt::entity const about,
	csim::MemoryTopic const topic
) -> csim::ConversationQuestion
{
	csim::MemoryReport report {};
	report.action = csim::MemoryAction::Presence;
	report.actorCount = 1u;
	report.actors[0] = csim::MemoryReportActor {
		.kind = csim::MemoryReportActorKind::Named,
		.name = registry.get<csim::CharacterComponentName>(about).value,
		.looks = {},
	};
	report.timestamp = { 1u };
	return csim::ConversationQuestion {
		.asker = asker,
		.asked = asked,
		.content = {
			.kind = csim::CommunicationKind::Question,
			.plan = {},
			.report = report,
			.question = { .topic = topic },
		},
	};
}

TEST_CASE("crime [family only tells friends where someone lives]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = (
		csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		)
	);
	csim::Household household {};
	for (csim::Household const some : csim::households()) {
		if (csim::household_members(some).size() >= 2u) { household = some; }
	}
	REQUIRE(household.id != 0u);
	entt::entity const asked = csim::household_members(household)[0];
	entt::entity const about = csim::household_members(household)[1];
	entt::entity const asker = csim::household_members(csim::households()[0])[0];
	REQUIRE((asker != asked));

	csim::ConversationQuestion const question = test_ask_about(
		registry,
		asker,
		asked,
		about,
		csim::MemoryTopic::Address
	);

	// -- not to a stranger
	csim::CommunicationContent const covered = (
		csim::character_crime_answer(registry, question)
	);
	CHECK(covered.question.answer == csim::CommunicationAnswer::Refused);

	// -- but to a friend
	auto & memory = registry.get<csim::CharacterComponentMemory>(asked);
	csim::MemoryPersona const friendly = test_known(
		memory,
		entt::to_integral(asker),
		{}
	);
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		friendly,
		csim::MemoryTieKind::Liking,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::Conversation,
			.change = 40,
			.source = csim::skMemoryPersonaSelf,
			.timestamp = {},
		}
	);
	csim::CommunicationContent const address = (
		csim::character_crime_answer(registry, question)
	);
	CHECK(address.question.answer == csim::CommunicationAnswer::Told);
	CHECK(address.report.site == csim::household_home(household));

	// -- and nothing about a stranger
	csim::CommunicationContent const stranger = csim::character_crime_answer(
		registry,
		test_ask_about(
			registry,
			asked,
			asker,
			about,
			csim::MemoryTopic::Address
		)
	);
	CHECK(stranger.question.answer != csim::CommunicationAnswer::Told);

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}
