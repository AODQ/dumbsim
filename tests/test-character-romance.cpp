#include <scenario/scenario.hpp>
#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-romance.hpp>
#include <sim/character.hpp>
#include <sim/conversation.hpp>
#include <sim/executor.hpp>
#include <sim/person.hpp>
#include <sim/schedule.hpp>
#include <sim/speech.hpp>

#include <doctest/doctest.h>

#include <array>
#include <vector>

TEST_CASE("character romance [people flirt, some flirt back, word gets out]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo { .workerCount = 8u, .minChunkSize = 16u }
	);
	std::vector<csim::Bond> const before (
		csim::bonds().begin(),
		csim::bonds().end()
	);

	// act
	// -- two days, counting the flirting
	u32 flirts = 0u;
	u32 returned = 0u;
	u32 spurned = 0u;
	u32 partnerWatching = 0u;
	u32 proposals = 0u;
	u32 yeses = 0u;
	u32 noes = 0u;
	u32 rumours = 0u;
	u32 accusations = 0u;
	u32 breakups = 0u;
	csim::CalendarTimestamp const end = (
		csim::calendar_timestamp_at(2u, 0u, 0u)
	);
	for (u64 tick = 0u; tick < end.tick; ++tick) {
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = { tick },
			}
		);
		srat::slice<csim::SpeechAction const> const said = (
			csim::speech_log_at({ tick })
		);
		for (csim::SpeechAction const & action : said) {
			using Kind = csim::CommunicationKind;
			flirts += action.content.kind == Kind::Flirt ? 1u : 0u;
			returned += action.content.kind == Kind::FlirtBack ? 1u : 0u;
			spurned += action.content.kind == Kind::Spurn ? 1u : 0u;
			proposals += action.content.kind == Kind::Propose ? 1u : 0u;
			yeses += action.content.kind == Kind::ProposalYes ? 1u : 0u;
			noes += action.content.kind == Kind::ProposalNo ? 1u : 0u;
			rumours += action.content.kind == Kind::RomanceGossip ? 1u : 0u;
			accusations += action.content.kind == Kind::Accuse ? 1u : 0u;
			breakups += action.content.kind == Kind::BreakUp ? 1u : 0u;
			if (action.content.kind != Kind::Flirt) { continue; }

			// -- never with a partner in the conversation
			csim::PersonId const self = (
				csim::character_person(registry, action.speaker)
			);
			std::optional<csim::PersonId> const partner = (
				csim::bond_partner(self)
			);
			if (!partner) { continue; }
			entt::entity const there = csim::person_entity(*partner);
			bool const watching = (
				there != action.addressee
				&& csim::conversation_valid(action.conversation)
				&& std::ranges::contains(
					csim::conversation_participants(action.conversation),
					there
				)
			);
			partnerWatching += watching ? 1u : 0u;
		}
	}

	// check
	MESSAGE(
		"flirts ", flirts, " returned ", returned, " spurned ", spurned
	);
	CHECK(flirts > 0u);
	CHECK(returned > 0u);
	CHECK(spurned > 0u);
	CHECK(returned + spurned <= flirts);
	CHECK(partnerWatching == 0u);
	MESSAGE("proposals ", proposals, " yes ", yeses, " no ", noes);
	MESSAGE(
		"rumours ", rumours, " accusations ", accusations,
		" break-ups ", breakups
	);
	CHECK(rumours > 0u);
	CHECK(proposals > 0u);
	CHECK(yeses + noes <= proposals);

	// -- new flirting between the sexes, which both of them believe
	u32 fresh = 0u;
	u32 overheard = 0u;
	for (csim::Bond const & bond : csim::bonds()) {
		if (bond.kind != csim::BondKind::Romance) { continue; }
		bool const old = std::ranges::any_of(
			before,
			[&](csim::Bond const & was) {
				return (
					was.a == bond.a
					&& was.b == bond.b
					&& was.kind == bond.kind
				);
			}
		);
		if (old) { continue; }
		fresh += 1u;
		CHECK(csim::romance_stage_current(bond.stage));
		CHECK(csim::person_sex(bond.a) != csim::person_sex(bond.b));
		entt::entity const a = csim::person_entity(bond.a);
		entt::entity const b = csim::person_entity(bond.b);
		for (entt::entity const self : { a, b }) {
			entt::entity const other = self == a ? b : a;
			auto const & memory = (
				registry.get<csim::CharacterComponentMemory>(self)
			);
			std::optional<csim::MemoryPersona> const persona = (
				memory.personas().believedPersona(other)
			);
			REQUIRE(persona);
			CHECK(
				memory.bonds().find(
					csim::skMemoryPersonaSelf,
					*persona,
					csim::BondKind::Romance
				)
			);
		}

		// -- and others who heard
		for (entt::entity const other : csim::scenario_characters(scenario)) {
			if (other == a || other == b) { continue; }
			auto const & memory = (
				registry.get<csim::CharacterComponentMemory>(other)
			);
			std::optional<csim::MemoryPersona> const x = (
				memory.personas().believedPersona(a)
			);
			std::optional<csim::MemoryPersona> const y = (
				memory.personas().believedPersona(b)
			);
			bool const knows = (
				x && y
				&& memory.bonds().find(*x, *y, csim::BondKind::Romance)
			);
			overheard += knows ? 1u : 0u;
		}
	}
	MESSAGE("new romances ", fresh, " others who know ", overheard);
	CHECK(fresh > 0u);

	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}

TEST_CASE("character romance [attraction makes flings, respect lasting love]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// -- a man and a woman with nobody else, and a third already married
	srat::slice<entt::entity const> const people = (
		csim::scenario_characters(scenario)
	);
	auto const single = [&](entt::entity const who) {
		return csim::bond_romances_of(
			csim::character_person(registry, who)
		).empty();
	};
	auto const sex = [&](entt::entity const who) {
		return csim::person_sex(csim::character_person(registry, who));
	};
	entt::entity a = entt::null;
	entt::entity b = entt::null;
	entt::entity wed = entt::null;
	for (entt::entity const x : people) {
		bool const married = (
			csim::bond_partner(csim::character_person(registry, x))
			&& wed == entt::entity { entt::null }
			&& sex(x) == csim::PersonSex::Male
		);
		if (married) { wed = x; }
		if (!single(x)) { continue; }
		bool const man = sex(x) == csim::PersonSex::Male;
		if (a == entt::entity { entt::null } && man) { a = x; }
		if (b == entt::entity { entt::null } && !man) { b = x; }
	}
	REQUIRE(a != entt::entity { entt::null });
	REQUIRE(b != entt::entity { entt::null });
	REQUIRE(wed != entt::entity { entt::null });

	// -- who feel exactly so about b
	auto const feel = [&](
		entt::entity const from,
		i32 const attraction,
		i32 const respect,
		i32 const liking,
		u8 const romanticism
	) {
		registry.get<csim::CharacterComponentPersonality>(from).value
			.romanticism = romanticism;
		auto & memory = registry.get<csim::CharacterComponentMemory>(from);
		memory.tiesMut().forget(
			memory.personas().believedPersona(b).value_or(
				csim::skMemoryPersonaSentinel
			)
		);
		csim::MemoryPersona const persona = memory.observe(
			csim::MemoryPersonaObservation {
				.entity = b,
				.appearance = (
					registry.get<csim::CharacterComponentAppearance>(b).value
				),
				.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
				.name = registry.get<csim::CharacterComponentName>(b).value,
			},
			{}
		);
		memory.personaFamiliarize(
			persona,
			csim::skMemoryPersonaFamiliarityFull
		);
		using Kind = csim::MemoryTieKind;
		for (auto const [kind, strength] : {
			std::pair { Kind::Attraction, attraction },
			std::pair { Kind::Respect, respect },
			std::pair { Kind::Liking, liking },
		}) {
			memory.tiesMut().change(
				csim::skMemoryPersonaSelf,
				persona,
				kind,
				csim::MemoryTieReason {
					.action = csim::MemoryAction::History,
					.change = static_cast<i8>(strength),
					.source = csim::skMemoryPersonaSelf,
					.timestamp = {},
				}
			);
		}
	};
	using Stage = csim::RomanceStage;

	// act, check
	// -- smitten and unromantic, a fling
	feel(a, 80, 0, 10, 10u);
	CHECK(csim::character_romance_desire(registry, a, b) == Stage::Hookup);

	// -- smitten and romantic, going out
	feel(a, 80, 0, 30, 80u);
	CHECK(csim::character_romance_desire(registry, a, b) == Stage::Dating);

	// -- hardly fancying, but long liked and looked up to, marriage
	feel(a, 10, 80, 70, 80u);
	CHECK(csim::character_romance_desire(registry, a, b) == Stage::Married);

	// -- and nothing at all from someone indifferent
	feel(a, 0, 0, 0, 50u);
	CHECK(!csim::character_romance_desire(registry, a, b));

	// -- married to someone else, never more than a fling or dating
	feel(wed, 100, 80, 70, 80u);
	std::optional<Stage> const tempted = (
		csim::character_romance_desire(registry, wed, b)
	);
	CHECK(
		(
			!tempted
			|| *tempted == Stage::Hookup
			|| *tempted == Stage::Dating
		)
	);

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}

TEST_CASE("character romance [the unhappy break up, the happy stay]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// -- a faithful couple
	entt::entity a = entt::null;
	entt::entity b = entt::null;
	for (entt::entity const x : csim::scenario_characters(scenario)) {
		csim::PersonId const self = csim::character_person(registry, x);
		std::optional<csim::PersonId> const partner = (
			csim::bond_partner(self)
		);
		bool const faithful = (
			partner
			&& !csim::bond_unfaithful(self)
			&& !csim::bond_unfaithful(*partner)
		);
		if (!faithful) { continue; }
		a = x;
		b = csim::person_entity(*partner);
		break;
	}
	REQUIRE(a != entt::entity { entt::null });
	csim::PersonId const pa = csim::character_person(registry, a);
	csim::PersonId const pb = csim::character_person(registry, b);
	std::array<entt::entity, 2> const pair { a, b };
	auto const picks = [&]() {
		u32 count = 0u;
		for (u64 tick = 0u; tick < 40u; ++tick) {
			entt::entity const leaving = csim::character_breakup_pick(
				csim::CharacterGossipPickInfo {
					.registry = registry,
					.speaker = a,
					.participants = { pair.data(), pair.size() },
					.timestamp = { tick },
					.worldSeed = 1u,
				}
			);
			count += leaving == b ? 1u : 0u;
		}
		return count;
	};

	// act, check
	// -- happy together
	CHECK(picks() == 0u);

	// -- until there is nothing left to respect or like
	auto & memory = registry.get<csim::CharacterComponentMemory>(a);
	csim::MemoryPersona const toB = (
		memory.personas().believedPersona(b).value()
	);
	for (auto const kind : {
		csim::MemoryTieKind::Respect,
		csim::MemoryTieKind::Liking,
	}) {
		memory.tiesMut().change(
			csim::skMemoryPersonaSelf,
			toB,
			kind,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Argument,
				.change = -100,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
		memory.tiesMut().change(
			csim::skMemoryPersonaSelf,
			toB,
			kind,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::Argument,
				.change = -100,
				.source = csim::skMemoryPersonaSelf,
				.timestamp = {},
			}
		);
	}
	CHECK(picks() > 0u);

	// -- and it is over once said
	auto const & left = registry.get<csim::CharacterComponentMemory>(b);
	csim::MemoryPersona const toA = left.personas().believedPersona(a).value();
	i32 const fondBefore = left.liking(toA);
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = csim::CommunicationKind::BreakUp },
				.speaker = a,
				.addressee = b,
				.conversation = {},
				.position = (
					registry.get<csim::CharacterComponentPosition>(a).value
				),
				.range = 4u,
				.timestamp = { 100u },
				.duration = { 12u },
			},
			.worker = 0u,
		}
	);
	csim::speech_commit();
	csim::characters_romance_settle(
		csim::CharactersRomanceInfo {
			.registry = registry,
			.timestamp = { 101u },
		}
	);
	std::optional<csim::Bond> const bond = (
		csim::bond_find(pa, pb, csim::BondKind::Romance)
	);
	REQUIRE(bond);
	CHECK(bond->stage == csim::RomanceStage::Ex);
	CHECK(csim::romance_stage_committed(bond->peak));
	CHECK(left.liking(toA) < fondBefore);
	std::optional<csim::MemoryBondBelief> const believed = (
		left.bonds().find(
			csim::skMemoryPersonaSelf,
			toA,
			csim::BondKind::Romance
		)
	);
	REQUIRE(believed);
	CHECK(believed->stage == csim::RomanceStage::Ex);

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}

TEST_CASE("character romance [flirting that goes nowhere is forgotten]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);

	// -- a man and a woman who don't know each other, said to be flirting
	entt::entity a = entt::null;
	entt::entity b = entt::null;
	for (entt::entity const x : csim::scenario_characters(scenario)) {
		csim::PersonId const self = csim::character_person(registry, x);
		if (!csim::bonds_of(self).empty()) { continue; }
		if (a == entt::entity { entt::null }) {
			a = x;
			continue;
		}
		bool const other = (
			csim::person_sex(self)
			!= csim::person_sex(csim::character_person(registry, a))
		);
		if (other) {
			b = x;
			break;
		}
	}
	REQUIRE(b != entt::entity { entt::null });
	csim::PersonId const pa = csim::character_person(registry, a);
	csim::PersonId const pb = csim::character_person(registry, b);
	csim::bond_set(
		csim::BondSetInfo {
			.a = pa,
			.b = pb,
			.kind = csim::BondKind::Romance,
			.stage = csim::RomanceStage::Flirting,
			.timestamp = {},
		}
	);

	// act
	csim::CalendarTimestamp const soon = (
		csim::calendar_timestamp_at(1u, 4u, 0u)
	);
	csim::characters_romance_fade(
		csim::CharactersRomanceInfo { .registry = registry, .timestamp = soon }
	);
	CHECK(csim::bond_find(pa, pb, csim::BondKind::Romance));
	csim::CalendarTimestamp const night = (
		csim::calendar_timestamp_at(3u, 4u, 0u)
	);
	csim::characters_romance_fade(
		csim::CharactersRomanceInfo { .registry = registry, .timestamp = night }
	);

	// check
	CHECK(!csim::bond_find(pa, pb, csim::BondKind::Romance));

	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
}

// a couple, and someone the partner may be seeing on the side
struct TestTriangle {
	entt::entity accuser;
	entt::entity partner;
	entt::entity lover;
};

static
auto test_triangle_find(
	entt::registry const & registry,
	csim::Scenario const scenario
) -> TestTriangle
{
	TestTriangle triangle {
		.accuser = entt::null,
		.partner = entt::null,
		.lover = entt::null,
	};
	for (entt::entity const x : csim::scenario_characters(scenario)) {
		csim::PersonId const self = csim::character_person(registry, x);
		std::optional<csim::PersonId> const partner = csim::bond_partner(self);
		bool const faithful = (
			partner
			&& !csim::bond_unfaithful(self)
			&& !csim::bond_unfaithful(*partner)
		);
		if (!faithful) { continue; }
		triangle.accuser = x;
		triangle.partner = csim::person_entity(*partner);
		break;
	}
	csim::PersonId const partner = (
		csim::character_person(registry, triangle.partner)
	);
	for (entt::entity const x : csim::scenario_characters(scenario)) {
		csim::PersonId const self = csim::character_person(registry, x);
		bool const fits = (
			csim::bonds_of(self).empty()
			&& csim::person_sex(self) != csim::person_sex(partner)
		);
		if (!fits) { continue; }
		triangle.lover = x;
		break;
	}
	return triangle;
}

// returns the persona the one knows the other by, meeting them if need be
static
auto test_know(
	entt::registry & registry,
	entt::entity const from,
	entt::entity const to
) -> csim::MemoryPersona
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(from);
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = to,
			.appearance = (
				registry.get<csim::CharacterComponentAppearance>(to).value
			),
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = registry.get<csim::CharacterComponentName>(to).value,
		},
		{}
	);
}

// lets the accuser believe the partner is seeing the lover, and asks
static
auto test_accusation(
	entt::registry & registry,
	TestTriangle const & triangle
) -> std::optional<csim::ConversationQuestion>
{
	csim::MemoryPersona const toPartner = (
		test_know(registry, triangle.accuser, triangle.partner)
	);
	csim::MemoryPersona const toLover = (
		test_know(registry, triangle.accuser, triangle.lover)
	);
	auto & memory = registry.get<csim::CharacterComponentMemory>(
		triangle.accuser
	);
	memory.bondsMut().believe(
		csim::MemoryBondBelief {
			.a = toPartner,
			.b = toLover,
			.kind = csim::BondKind::Romance,
			.stage = csim::RomanceStage::Dating,
			.source = csim::skMemoryPersonaSelf,
			.confidence = 90u,
			.timestamp = {},
		}
	);
	std::array<entt::entity, 2> const pair {
		triangle.accuser,
		triangle.partner,
	};
	for (u64 tick = 0u; tick < 40u; ++tick) {
		std::optional<csim::ConversationQuestion> const asked = (
			csim::character_accuse_pick(
				csim::CharacterGossipPickInfo {
					.registry = registry,
					.speaker = triangle.accuser,
					.participants = { pair.data(), pair.size() },
					.timestamp = { tick },
					.worldSeed = 1u,
				}
			)
		);
		if (asked) { return asked; }
	}
	return std::nullopt;
}

// says the answer and settles it
static
auto test_answer_settle(
	entt::registry & registry,
	TestTriangle const & triangle,
	csim::CommunicationContent const & answer
) -> void
{
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = answer,
				.speaker = triangle.partner,
				.addressee = triangle.accuser,
				.conversation = {},
				.position = registry.get<csim::CharacterComponentPosition>(
					triangle.partner
				).value,
				.range = 4u,
				.timestamp = { 200u },
				.duration = { 12u },
			},
			.worker = 0u,
		}
	);
	csim::speech_commit();
	csim::characters_romance_settle(
		csim::CharactersRomanceInfo {
			.registry = registry,
			.timestamp = { 201u },
		}
	);
}

TEST_CASE("character romance [found out, a cheat confesses, admits or lies]") {
	struct Case {
		// the partner's
		u8 loyalty;
		u8 bluntness;
		// whether it can't stand the accuser any more
		bool fedUp;
		// whether there is an affair at all
		bool affair;
		csim::CommunicationKind expected;
	};
	using Kind = csim::CommunicationKind;
	for (Case const & test : {
		Case { 80u, 80u, false, true, Kind::Confess },
		Case { 20u, 20u, false, true, Kind::Deny },
		Case { 80u, 80u, true, true, Kind::Admit },
		Case { 20u, 20u, false, false, Kind::Deny },
	}) {
		// arrange
		entt::registry registry;
		csim::Schedule const schedule = csim::schedule_create();
		csim::Scenario const scenario = csim::scenario_create(
			csim::ScenarioCreateInfo {
				.kind = csim::ScenarioKind::SmallTown,
				.registry = registry,
				.schedule = schedule,
				.worldSeed = 1u,
			}
		);
		TestTriangle const triangle = test_triangle_find(registry, scenario);
		REQUIRE(triangle.lover != entt::entity { entt::null });
		csim::PersonId const accuser = (
			csim::character_person(registry, triangle.accuser)
		);
		csim::PersonId const partner = (
			csim::character_person(registry, triangle.partner)
		);
		csim::PersonId const lover = (
			csim::character_person(registry, triangle.lover)
		);
		auto & personality = registry.get<csim::CharacterComponentPersonality>(
			triangle.partner
		).value;
		personality.loyalty = test.loyalty;
		personality.bluntness = test.bluntness;
		test_know(registry, triangle.partner, triangle.lover);
		if (test.affair) {
			csim::bond_set(
				csim::BondSetInfo {
					.a = partner,
					.b = lover,
					.kind = csim::BondKind::Romance,
					.stage = csim::RomanceStage::Dating,
					.timestamp = {},
				}
			);
		}
		if (test.fedUp) {
			auto & memory = registry.get<csim::CharacterComponentMemory>(
				triangle.partner
			);
			csim::MemoryPersona const toAccuser = (
				test_know(registry, triangle.partner, triangle.accuser)
			);
			for (u32 twice = 0u; twice < 2u; ++twice) {
				memory.tiesMut().change(
					csim::skMemoryPersonaSelf,
					toAccuser,
					csim::MemoryTieKind::Respect,
					csim::MemoryTieReason {
						.action = csim::MemoryAction::Argument,
						.change = -100,
						.source = csim::skMemoryPersonaSelf,
						.timestamp = {},
					}
				);
			}
		}

		// act
		std::optional<csim::ConversationQuestion> const asked = (
			test_accusation(registry, triangle)
		);
		REQUIRE(asked);
		CHECK(asked->asked == triangle.partner);
		csim::CommunicationContent const answer = csim::character_accuse_answer(
			registry,
			triangle.partner,
			triangle.accuser,
			asked->content
		);

		// check
		CHECK(answer.kind == test.expected);
		bool const lied = test.affair && answer.kind == Kind::Deny;
		CHECK(answer.question.lie == lied);
		auto const & memory = registry.get<csim::CharacterComponentMemory>(
			triangle.accuser
		);
		csim::MemoryPersona const toPartner = (
			memory.personas().believedPersona(triangle.partner).value()
		);
		i32 const respectBefore = memory.ties().strength(
			csim::skMemoryPersonaSelf,
			toPartner,
			csim::MemoryTieKind::Respect
		);
		test_answer_settle(registry, triangle, answer);
		std::optional<csim::Bond> const couple = (
			csim::bond_find(accuser, partner, csim::BondKind::Romance)
		);
		REQUIRE(couple);

		// -- admitting it, it leaves
		if (test.expected == Kind::Admit) {
			CHECK(couple->stage == csim::RomanceStage::Ex);
		}

		// -- caught out either way, it costs dearly
		if (test.expected != Kind::Deny) {
			i32 const respectAfter = memory.ties().strength(
				csim::skMemoryPersonaSelf,
				toPartner,
				csim::MemoryTieKind::Respect
			);
			CHECK(respectAfter < respectBefore);
		}

		// -- confessed, and either forgiven with the affair over, or left
		if (test.expected == Kind::Confess) {
			std::optional<csim::Bond> const affair = (
				csim::bond_find(partner, lover, csim::BondKind::Romance)
			);
			REQUIRE(affair);
			bool const forgiven = csim::romance_stage_current(couple->stage);
			CHECK(forgiven != csim::romance_stage_current(affair->stage));
		}

		csim::scenario_destroy(scenario);
		csim::schedule_destroy(schedule);
	}
}
