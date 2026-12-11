#include <render/memory-text.hpp>

#include <sim/character-name.hpp>

#include <doctest/doctest.h>

static constexpr entt::entity skTestBeliever { 1u };
static constexpr entt::entity skTestOther { 2u };
static constexpr entt::entity skTestThird { 3u };

static
auto test_claim(
	csim::MemoryPersona const first,
	csim::MemoryPersona const second
) -> csim::MemoryClaim
{
	return csim::MemoryClaim {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { first, second, csim::skMemoryPersonaSentinel },
		.site = std::nullopt,
		.timestamp = {},
	};
}

static
auto test_truth(
	entt::entity const first,
	entt::entity const second
) -> csim::MemoryEventCreateInfo
{
	return csim::MemoryEventCreateInfo {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = { first, second, entt::null },
		.place = {},
		.timestamp = {},
	};
}

static
auto test_recognise(
	csim::MemoryPersonaTable & table,
	entt::entity const entity,
	u16 const face,
	std::optional<csim::CharacterName> const name
) -> csim::MemoryPersona
{
	return table.recognise(
		csim::MemoryPersonaObservation {
			.entity = entity,
			.appearance = {
				.face = face,
				.voice = 0u,
				.traits = {},
			},
			.cues = static_cast<u8>(csim::MemoryPersonaCue::Face),
			.name = name,
		},
		{}
	);
}

TEST_CASE("memory text [tells people as they are known]") {
	// arrange
	csim::MemoryPersonaTable table {};
	csim::CharacterName const name { .given = 0u, .family = 0u };
	csim::MemoryPersona const named = (
		test_recognise(table, skTestOther, 1u, name)
	);
	csim::MemoryPersona const stranger = (
		test_recognise(table, skTestThird, 2u, std::nullopt)
	);

	// check
	CHECK(
		csim::render_memory_claim_text(
			test_claim(named, csim::skMemoryPersonaSelf),
			table
		)
		== csim::character_name_text(name) + " argued with me"
	);
	CHECK(
		csim::render_memory_claim_text(
			test_claim(csim::skMemoryPersonaSentinel, stranger),
			table
		)
		== "someone argued with stranger #1"
	);
}

TEST_CASE("memory text [mistaken when taken for someone else]") {
	// arrange
	entt::registry const registry {};
	csim::MemoryPersonaTable table {};
	csim::MemoryPersona const other = (
		test_recognise(table, skTestOther, 1u, std::nullopt)
	);
	csim::MemoryClaim const claim = (
		test_claim(csim::skMemoryPersonaSelf, other)
	);

	// check
	// -- right
	CHECK_FALSE(
		csim::render_memory_claim_mistaken(
			registry,
			claim,
			table,
			skTestBeliever,
			test_truth(skTestBeliever, skTestOther)
		)
	);

	// -- taken for someone else
	CHECK(
		csim::render_memory_claim_mistaken(
			registry,
			claim,
			table,
			skTestBeliever,
			test_truth(skTestBeliever, skTestThird)
		)
	);

	// -- unknown isn't a mistake
	CHECK_FALSE(
		csim::render_memory_claim_mistaken(
			registry,
			test_claim(csim::skMemoryPersonaSentinel, other),
			table,
			skTestBeliever,
			test_truth(skTestThird, skTestOther)
		)
	);
}

static
auto test_looks() -> csim::CharacterTraits
{
	using Trait = csim::CharacterTrait;
	csim::CharacterTraits looks {};
	looks.set(Trait::Height, 4u);
	looks.set(Trait::Weight, 3u);
	looks.set(Trait::Age, 4u);
	looks.set(Trait::HairColor, 4u);
	looks.set(Trait::Beard, 4u);
	looks.set(Trait::Scar, 1u);
	looks.set(Trait::Top, 6u);
	return looks;
}

TEST_CASE("memory text [tells of strangers by their looks]") {
	// arrange
	csim::MemoryReport const report {
		.action = csim::MemoryAction::Argument,
		.actorCount = 2u,
		.actors = {{
			{
				.kind = csim::MemoryReportActorKind::Teller,
				.name = {},
				.looks = {},
			},
			{
				.kind = csim::MemoryReportActorKind::Looks,
				.name = {},
				.looks = test_looks(),
			},
			{},
		}},
		.site = std::nullopt,
		.timestamp = {},
		.confidence = 100u,
		.event = {},
	};

	// check
	CHECK(
		csim::render_memory_report_text(report)
		== "I argued with a tall older stranger with red hair and a beard in blue"
	);
}
