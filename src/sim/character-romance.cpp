#include <sim/character-romance.hpp>

#include <sim/character-appearance.hpp>
#include <sim/character-memory.hpp>
#include <sim/person.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <cstdlib>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chemistry lost for every step apart in age
static constexpr i32 skImplRomanceAgeGap = 15;

// returns the age the character looks, 0 when unknown
static
auto impl_romance_age(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	auto const * const appearance = (
		registry.try_get<csim::CharacterComponentAppearance>(character)
	);
	if (!appearance) { return 0; }
	return (
		static_cast<i32>(
			appearance->value.traits.get(csim::CharacterTrait::Age)
		)
	);
}

// -----------------------------------------------------------------------------
// -- character romance
// -----------------------------------------------------------------------------

auto csim::character_romance_possible(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> bool
{
	if (from == to) { return false; }
	PersonId const a = character_person(registry, from);
	PersonId const b = character_person(registry, to);
	if (!person_valid(a) || !person_valid(b)) { return false; }
	return person_sex(a) != person_sex(b);
}

auto csim::character_chemistry(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> i32
{
	if (!character_romance_possible(registry, from, to)) { return 0; }

	// -- something about them, mostly not much
	PersonId const a = character_person(registry, from);
	PersonId const b = character_person(registry, to);
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = 0u,
			.entity = hash_u64_combine(a.value, b.value),
			.tag = hash_tag("character-chemistry"),
		}
	);
	i32 const x = static_cast<i32>(stream.nextU32Range(0u, 61u));
	i32 const y = static_cast<i32>(stream.nextU32Range(0u, 61u));
	i32 const spark = (x + y) / 2 - 20;

	// -- and how far apart in age
	i32 const ageFrom = impl_romance_age(registry, from);
	i32 const ageTo = impl_romance_age(registry, to);
	bool const ages = ageFrom != 0 && ageTo != 0;
	i32 const gap = ages ? std::abs(ageFrom - ageTo) : 0;
	return (
		std::clamp(
			spark - gap * skImplRomanceAgeGap,
			-skCharacterChemistryMax,
			skCharacterChemistryMax
		)
	);
}

auto csim::character_romance_meet(
	CharacterRomanceMeetInfo const & meetInfo,
	CharacterComponentMemory & memory
) -> void
{
	// -- only someone it could fall for, and only the first time
	entt::registry const & registry = meetInfo.registry;
	bool const possible = character_romance_possible(
		registry,
		meetInfo.character,
		meetInfo.other
	);
	if (!possible) { return; }
	MemoryTieTable & ties = memory.tiesMut();
	bool const known = ties.find(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction
	).has_value();
	if (known) { return; }

	// -- however much there is between them
	i32 const chemistry = (
		character_chemistry(registry, meetInfo.character, meetInfo.other)
	);
	ties.restAssign(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction,
		chemistry
	);
	if (chemistry == 0) { return; }
	ties.change(
		skMemoryPersonaSelf,
		meetInfo.persona,
		MemoryTieKind::Attraction,
		MemoryTieReason {
			.action = MemoryAction::Impression,
			.change = static_cast<i8>(chemistry),
			.source = skMemoryPersonaSelf,
			.timestamp = meetInfo.timestamp,
		}
	);
}
