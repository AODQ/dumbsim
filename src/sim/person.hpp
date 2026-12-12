#pragma once

#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   the person table, only while building the world
// reads
//   the person table, from anywhere

// -----------------------------------------------------------------------------
// -- person
// -----------------------------------------------------------------------------
// someone who ever lived in the world, kept for as long as anything refers to
//   them, unlike the character that may come and go
//
// ids are never reused, so bonds and whatever else is remembered about someone
//   stays theirs even once their entity is gone and recycled

namespace csim
{
	struct PersonId {
		u32 value;

		auto operator<=>(PersonId const &) const = default;
	};

	static constexpr PersonId skPersonIdSentinel { .value = UINT32_MAX };

	enum struct PersonSex : u8 {
		Male,
		Female,
	};

	struct PersonCreateInfo {
		entt::entity entity;
		PersonSex sex;
	};

	// adds someone, who is that entity until released
	[[nodiscard]]
	auto person_create(PersonCreateInfo const & createInfo) -> PersonId;

	[[nodiscard]]
	auto person_valid(PersonId const person) -> bool;

	// returns who the person is now, or entt::null once released
	[[nodiscard]]
	auto person_entity(PersonId const person) -> entt::entity;

	[[nodiscard]]
	auto person_sex(PersonId const person) -> PersonSex;

	// the entity no longer is the person, who is still remembered
	auto person_release(PersonId const person) -> void;

	// how many people there ever were, ids are below this
	[[nodiscard]]
	auto persons_count() -> u32;

	// forgets everyone
	auto persons_clear() -> void;

	// returns a sex, either about as often
	[[nodiscard]]
	auto person_sex_sample(SampleStream & stream) -> PersonSex;
}

// -----------------------------------------------------------------------------
// -- character person
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharacterComponentPerson {
		PersonId id;
	};

	// returns who the character is, or skPersonIdSentinel if nobody lasting
	[[nodiscard]]
	auto character_person(
		entt::registry const & registry,
		entt::entity const character
	) -> PersonId;
}
