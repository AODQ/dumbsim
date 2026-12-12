#include <sim/crime.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-perception.hpp>
#include <sim/character.hpp>
#include <sim/crime-log.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// hours inclination takes to change
static constexpr i32 skImplCrimeInclinationHours = 48;

// tiles around a house people are noticed in
static constexpr i32 skImplCrimeNear = 7;

static
auto impl_crimes() -> std::vector<csim::Crime> &
{
	static std::vector<csim::Crime> sCrimes {};
	return sCrimes;
}

// -----------------------------------------------------------------------------
// -- crime
// -----------------------------------------------------------------------------

auto csim::crimes() -> srat::slice<Crime const>
{
	std::vector<Crime> const & all = impl_crimes();
	if (all.empty()) { return {}; }
	return { all.data(), all.size() };
}

auto csim::crime_add(Crime const & crime) -> u32
{
	impl_crimes().emplace_back(crime);
	return static_cast<u32>(impl_crimes().size() - 1u);
}

auto csim::crime_mut(u32 const index) -> Crime &
{
	return impl_crimes()[index];
}

auto csim::crimes_clear() -> void
{
	impl_crimes().clear();
	crime_log_clear();
}

auto csim::crime_awake(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	return (
		activity && !csim::character_activity_unconscious(activity->kind)
	);
}

auto csim::crime_sees(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other
) -> bool
{
	return (
		csim::crime_awake(registry, character)
		&& registry.get<csim::CharacterComponentPerception>(character)
			.sees(other)
	);
}

auto csim::crime_lives(
	entt::registry const & registry,
	entt::entity const character,
	csim::Household const household
) -> bool
{
	auto const * const member = (
		registry.try_get<csim::CharacterComponentHousehold>(character)
	);
	return member && member->household.id == household.id;
}

// returns true if the position is in the house or right outside of it
auto csim::crime_near(
	csim::Crime const & crime,
	csim::ZonePosition const & position
) -> bool
{
	if (csim::world_site_contains(crime.home, position)) { return true; }
	if (!csim::household_valid(crime.household)) { return false; }
	csim::ZoneRegion const home = csim::household_home_area(crime.household);
	if (csim::zone_region_zone(home).id != position.zone.id) { return false; }
	i32bbox2 const bounds = csim::zone_region_bounds(home);
	i32v2 const at = position.position;
	i32 const near = skImplCrimeNear;
	return (
		at.x >= bounds.min.x - near && at.x <= bounds.max.x + near
		&& at.y >= bounds.min.y - near && at.y <= bounds.max.y + near
	);
}

// -----------------------------------------------------------------------------
// -- character inclination
// -----------------------------------------------------------------------------

auto csim::character_inclination_sample(
	CharacterPersonality const & personality,
	SampleStream & stream
) -> CharacterComponentInclination
{
	f32 const roll = stream.nextF32();
	i32 const most = static_cast<i32>(roll * roll * 70.0f);
	i32 const rest = (
		most
		+ (50 - personality.allegiance) / 4
		+ (50 - personality.forgiveness) / 4
	);
	i32 const level = std::clamp(rest, 0, 80) * 1000;
	return CharacterComponentInclination { .rest = level, .level = level };
}

auto csim::character_inclination(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	auto const * const inclination = (
		registry.try_get<CharacterComponentInclination>(character)
	);
	return inclination ? inclination->level / 1000 : 0;
}

auto csim::character_inclination_shift(
	entt::registry & registry,
	entt::entity const character,
	i32 const change
) -> void
{
	auto * const inclination = (
		registry.try_get<CharacterComponentInclination>(character)
	);
	if (!inclination) { return; }
	i32 const level = inclination->level + change * 1000;
	i32 const rest = inclination->rest + change * 250;
	inclination->level = std::clamp(level, 0, 100'000);
	inclination->rest = std::clamp(rest, 0, 100'000);
}

// lets misery and hatred make people less honest, and time more so
auto csim::characters_inclination_drift(
	entt::registry & registry,
	CalendarTimestamp const now
) -> void
{
	auto const view = registry.view<
		csim::CharacterComponentInclination,
		csim::CharacterComponentMemory
	>();
	for (entt::entity const character : view) {
		u64 const stagger = now.tick + entt::to_integral(character);
		if (stagger % csim::skCalendarTicksPerHour != 0u) { continue; }

		// -- whoever it hates the most, and how miserable it is
		auto const & memory = view.get<csim::CharacterComponentMemory>(character);
		i32 hatred = 0;
		for (csim::MemoryTie const & tie : memory.ties().ties()) {
			bool const own = (
				tie.from == csim::skMemoryPersonaSelf
				&& tie.kind == csim::MemoryTieKind::Liking
			);
			if (own) { hatred = std::max(hatred, -i32 { tie.strength }); }
		}
		i32 const misery = std::max(
			60 - static_cast<i32>(csim::character_happiness(registry, character)),
			0
		);

		// -- a little at a time
		auto & inclination = (
			view.get<csim::CharacterComponentInclination>(character)
		);
		i32 const pulled = (
			inclination.rest
			+ std::min(hatred / 4, 20) * 1000
			+ misery * 500
		);
		i32 const towards = std::clamp(pulled, 0, 100'000);
		inclination.level += (
			(towards - inclination.level) / skImplCrimeInclinationHours
		);
	}
}
