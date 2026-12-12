#include <sim/person.hpp>

#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplPersonData {
	// entt::null once released
	entt::entity entity;
	csim::PersonSex sex;
};

// indexed by id
static
auto impl_persons() -> std::vector<ImplPersonData> &
{
	static std::vector<ImplPersonData> sPersons {};
	return sPersons;
}

static
auto impl_person_data(csim::PersonId const person) -> ImplPersonData &
{
	SRAT_ASSERT(csim::person_valid(person));
	return impl_persons()[person.value];
}

// -----------------------------------------------------------------------------
// -- person
// -----------------------------------------------------------------------------

auto csim::person_create(PersonCreateInfo const & createInfo) -> PersonId
{
	std::vector<ImplPersonData> & persons = impl_persons();
	auto const person = PersonId { static_cast<u32>(persons.size()) };
	persons.emplace_back(
		ImplPersonData {
			.entity = createInfo.entity,
			.sex = createInfo.sex,
		}
	);
	return person;
}

auto csim::person_valid(PersonId const person) -> bool
{
	return person.value < impl_persons().size();
}

auto csim::person_entity(PersonId const person) -> entt::entity
{
	return impl_person_data(person).entity;
}

auto csim::person_sex(PersonId const person) -> PersonSex
{
	return impl_person_data(person).sex;
}

auto csim::person_release(PersonId const person) -> void
{
	impl_person_data(person).entity = entt::null;
}

auto csim::persons_count() -> u32
{
	return static_cast<u32>(impl_persons().size());
}

auto csim::persons_clear() -> void
{
	impl_persons().clear();
}

auto csim::person_sex_sample(SampleStream & stream) -> PersonSex
{
	return stream.nextChance(0.5f) ? PersonSex::Female : PersonSex::Male;
}

// -----------------------------------------------------------------------------
// -- character person
// -----------------------------------------------------------------------------

auto csim::character_person(
	entt::registry const & registry,
	entt::entity const character
) -> PersonId
{
	auto const * const person = (
		registry.try_get<CharacterComponentPerson>(character)
	);
	return person ? person->id : skPersonIdSentinel;
}
