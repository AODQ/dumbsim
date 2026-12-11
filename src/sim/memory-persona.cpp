#include <sim/memory-persona.hpp>

#include <algorithm>
#include <cstdlib>
#include <utility>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static
auto impl_persona_cue(u8 const cues, csim::MemoryPersonaCue const cue) -> bool
{
	return (cues & static_cast<u8>(cue)) != 0u;
}

// returns true if nothing caught in both disagrees
static
auto impl_persona_agrees(
	csim::MemoryPersonaData const & persona,
	csim::MemoryPersonaObservation const & observation
) -> bool
{
	// -- features caught by both
	u8 const shared = persona.cues & observation.cues;
	csim::CharacterAppearance const & known = persona.appearance;
	csim::CharacterAppearance const & seen = observation.appearance;
	if (impl_persona_cue(shared, csim::MemoryPersonaCue::Face)) {
		if (known.face != seen.face) { return false; }
	}
	if (!known.traits.agrees(seen.traits)) { return false; }
	if (impl_persona_cue(shared, csim::MemoryPersonaCue::Voice)) {
		if (known.voice != seen.voice) { return false; }
	}

	// -- name, when both know one
	if (persona.name && observation.name) {
		if (!(*persona.name == *observation.name)) { return false; }
	}
	return true;
}

// returns true if the observation identifies the persona by more than chance
static
auto impl_persona_identifies(
	csim::MemoryPersonaData const & persona,
	csim::MemoryPersonaObservation const & observation
) -> bool
{
	if (!impl_persona_agrees(persona, observation)) { return false; }

	// -- a name, a face or a voice is enough
	u8 const shared = persona.cues & observation.cues;
	if (persona.name && observation.name) { return true; }
	if (impl_persona_cue(shared, csim::MemoryPersonaCue::Face)) {
		return true;
	}
	if (impl_persona_cue(shared, csim::MemoryPersonaCue::Voice)) {
		return true;
	}

	return false;
}

// returns true if the observation says anything new about the persona
static
auto impl_persona_learns(
	csim::MemoryPersonaData const & persona,
	csim::MemoryPersonaObservation const & observation
) -> bool
{
	u8 const news = static_cast<u8>(observation.cues & ~persona.cues);
	return news != 0u || (observation.name && !persona.name);
}

// copies what the observation caught into the persona
static
auto impl_persona_refresh(
	csim::MemoryPersonaData & persona,
	csim::MemoryPersonaObservation const & observation,
	csim::CalendarTimestamp const now
) -> void
{
	// -- features caught
	csim::CharacterAppearance const & seen = observation.appearance;
	if (impl_persona_cue(observation.cues, csim::MemoryPersonaCue::Face)) {
		persona.appearance.face = seen.face;
	}
	persona.appearance.traits.learn(seen.traits);
	if (impl_persona_cue(observation.cues, csim::MemoryPersonaCue::Voice)) {
		persona.appearance.voice = seen.voice;
	}
	persona.cues |= observation.cues;

	// -- name and who it is
	if (observation.name) {
		persona.name = observation.name;
		persona.cues |= static_cast<u8>(csim::MemoryPersonaCue::Name);
	}
	persona.believed = observation.entity;
	persona.lastSeen = now;
}

// -----------------------------------------------------------------------------
// -- memory persona
// -----------------------------------------------------------------------------

auto csim::memory_persona_familiarity_percent(u16 const familiarity) -> u32
{
	u32 const full = skMemoryPersonaFamiliarityFull;
	u32 const capped = std::min<u32>(familiarity, full);
	return capped * 100u / full;
}

// -----------------------------------------------------------------------------
// -- memory persona table
// -----------------------------------------------------------------------------

auto csim::MemoryPersonaTable::recognise(
	MemoryPersonaObservation const & observation,
	CalendarTimestamp const now
) -> MemoryPersona
{
	// -- whoever is believed to be them, if there is anything to tell by and
	//   nothing disagrees
	for (u32 index = 0u; index < implData.size(); ++index) {
		bool const alive = (implGenerations[index] & 1u) != 0u;
		if (!alive || implData[index].believed != observation.entity) { continue; }
		MemoryPersonaData & known = implData[index];
		u32 const looks = (
			known.appearance.traits.shared(observation.appearance.traits)
		);
		bool const tells = (
			(known.cues & observation.cues) != 0u
			|| (known.name && observation.name)
			|| (known.anonymous() && looks > 0u)
		);
		if (!tells || !impl_persona_agrees(known, observation)) { continue; }
		bool const learns = impl_persona_learns(known, observation);
		impl_persona_refresh(known, observation, now);
		MemoryPersona const persona {
			.index = index,
			.generation = implGenerations[index],
		};
		if (learns) { implMergeSame(persona, observation); }
		return persona;
	}

	// -- someone the features identify
	for (MemoryPersona const persona : personas()) {
		if (!impl_persona_identifies(data(persona), observation)) { continue; }
		impl_persona_refresh(dataMut(persona), observation, now);
		implMergeSame(persona, observation);
		return persona;
	}

	// -- a stranger
	MemoryPersonaData stranger {
		.appearance = {},
		.cues = 0u,
		.name = std::nullopt,
		.believed = entt::null,
		.familiarity = 0u,
		.lastSeen = now,
	};
	impl_persona_refresh(stranger, observation, now);
	return implAdd(stranger);
}

auto csim::MemoryPersonaTable::implMergeSame(
	MemoryPersona const into,
	MemoryPersonaObservation const & observation
) -> void
{
	for (MemoryPersona const other : personas()) {
		// -- someone with the same name, face or voice, which nobody shares
		if (other == into) { continue; }
		MemoryPersonaData const & same = data(other);
		u8 const shared = same.cues & observation.cues;
		bool const name = (
			same.name && observation.name && *same.name == *observation.name
		);
		bool const face = (
			impl_persona_cue(shared, MemoryPersonaCue::Face)
			&& same.appearance.face == observation.appearance.face
		);
		bool const voice = (
			impl_persona_cue(shared, MemoryPersonaCue::Voice)
			&& same.appearance.voice == observation.appearance.voice
		);
		if (!name && !face && !voice) { continue; }
		if (!impl_persona_agrees(same, observation)) { continue; }

		// -- is the same person
		merge(into, other);
	}
}

auto csim::MemoryPersonaTable::merge(
	MemoryPersona const into,
	MemoryPersona const from
) -> void
{
	MemoryPersonaData const & same = data(from);
	MemoryPersonaData & whole = dataMut(into);
	if (!whole.name) { whole.name = same.name; }
	whole.familiarity = static_cast<u16>(
		std::min<u32>(
			u32 { whole.familiarity } + same.familiarity,
			UINT16_MAX
		)
	);
	CharacterTraits traits = same.appearance.traits;
	traits.learn(whole.appearance.traits);
	whole.appearance.traits = traits;
	bool const addsVoice = (
		impl_persona_cue(same.cues, MemoryPersonaCue::Voice)
		&& !impl_persona_cue(whole.cues, MemoryPersonaCue::Voice)
	);
	if (addsVoice) { whole.appearance.voice = same.appearance.voice; }
	bool const addsFace = (
		impl_persona_cue(same.cues, MemoryPersonaCue::Face)
		&& !impl_persona_cue(whole.cues, MemoryPersonaCue::Face)
	);
	if (addsFace) { whole.appearance.face = same.appearance.face; }
	whole.cues |= same.cues;
	whole.lastSeen = std::max(whole.lastSeen, same.lastSeen);
	whole.sizedUp = whole.sizedUp || same.sizedUp;
	forget(from);
	implMerges.emplace_back(
		MemoryPersonaMerge { .into = into, .from = from }
	);
}

auto csim::MemoryPersonaTable::mergesTake() -> std::vector<MemoryPersonaMerge>
{
	return std::exchange(implMerges, {});
}

// traits that have to match to take someone for anyone, how many to take them
//   for someone not all that familiar, and what familiar is, in percent
static constexpr u32 skImplPersonaGuessLeast = 3u;
static constexpr u32 skImplPersonaGuessStranger = 6u;
static constexpr u32 skImplPersonaFamiliar = 15u;

auto csim::MemoryPersonaTable::guess(
	MemoryPersonaObservation const & observation
) const -> std::optional<MemoryPersona>
{
	std::optional<MemoryPersona> best {};
	u32 most = 0u;
	CharacterTraits const & seen = observation.appearance.traits;
	for (u32 index = 0u; index < implData.size(); ++index) {
		// -- nothing that doesn't fit
		if ((implGenerations[index] & 1u) == 0u) { continue; }
		MemoryPersonaData const & known = implData[index];
		CharacterTraits const & traits = known.appearance.traits;
		if (!traits.agrees(seen)) { continue; }

		// -- and enough that does, less so for friends
		u32 const familiar = (
			memory_persona_familiarity_percent(known.familiarity)
		);
		u32 const shared = traits.shared(seen);
		u32 const least = (
			familiar >= skImplPersonaFamiliar
			? skImplPersonaGuessLeast
			: skImplPersonaGuessStranger
		);
		if (shared < least) { continue; }
		u32 const score = shared * 10u + familiar;
		if (score <= most) { continue; }
		most = score;
		best = MemoryPersona {
			.index = index,
			.generation = implGenerations[index],
		};
	}
	return best;
}

auto csim::MemoryPersonaTable::faceKnown(u16 const face) const -> bool
{
	for (u32 index = 0u; index < implData.size(); ++index) {
		if ((implGenerations[index] & 1u) == 0u) { continue; }
		MemoryPersonaData const & known = implData[index];
		bool const same = (
			impl_persona_cue(known.cues, MemoryPersonaCue::Face)
			&& known.appearance.face == face
		);
		if (same) { return true; }
	}
	return false;
}

auto csim::MemoryPersonaTable::introduce(
	CharacterName const name,
	CalendarTimestamp const now
) -> MemoryPersona
{
	// -- the best known of the name
	std::optional<MemoryPersona> best {};
	for (MemoryPersona const persona : personas()) {
		MemoryPersonaData const & known = data(persona);
		if (!known.name || !(*known.name == name)) { continue; }
		bool const better = (
			!best || known.familiarity > data(*best).familiarity
		);
		if (better) { best = persona; }
	}
	if (best) { return *best; }

	// -- someone never met
	return implAdd(
		MemoryPersonaData {
			.appearance = {},
			.cues = static_cast<u8>(MemoryPersonaCue::Name),
			.name = name,
			.believed = entt::null,
			.familiarity = 0u,
			.lastSeen = now,
		}
	);
}

auto csim::MemoryPersonaTable::implAdd(
	MemoryPersonaData const & data
) -> MemoryPersona
{
	// -- in a free slot or a new one
	if (!implFree.empty()) {
		u32 const index = implFree.back();
		implFree.pop_back();
		implGenerations[index] += 1u;
		implData[index] = data;
		return { .index = index, .generation = implGenerations[index] };
	}
	implData.emplace_back(data);
	implGenerations.emplace_back(1u);
	return {
		.index = static_cast<u32>(implData.size() - 1u),
		.generation = 1u,
	};
}

auto csim::MemoryPersonaTable::named(
	CharacterName const name
) const -> std::optional<MemoryPersona>
{
	std::optional<MemoryPersona> best {};
	for (MemoryPersona const persona : personas()) {
		MemoryPersonaData const & known = data(persona);
		if (!known.name || !(*known.name == name)) { continue; }
		bool const better = (
			!best || known.familiarity > data(*best).familiarity
		);
		if (better) { best = persona; }
	}
	return best;
}

auto csim::MemoryPersonaTable::believedPersona(
	entt::entity const entity
) const -> std::optional<MemoryPersona>
{
	// -- rather someone there is something to know by
	std::optional<MemoryPersona> anonymous {};
	for (u32 index = 0u; index < implData.size(); ++index) {
		bool const alive = (implGenerations[index] & 1u) != 0u;
		if (!alive || implData[index].believed != entity) { continue; }
		MemoryPersona const persona {
			.index = index,
			.generation = implGenerations[index],
		};
		if (!implData[index].anonymous()) { return persona; }
		if (!anonymous) { anonymous = persona; }
	}
	return anonymous;
}

auto csim::MemoryPersonaTable::valid(MemoryPersona const persona) const -> bool
{
	return (
		persona.index < implData.size()
		&& implGenerations[persona.index] == persona.generation
		&& (persona.generation & 1u) != 0u
	);
}

auto csim::MemoryPersonaTable::data(
	MemoryPersona const persona
) const -> MemoryPersonaData const &
{
	SRAT_ASSERT(valid(persona));
	return implData[persona.index];
}

auto csim::MemoryPersonaTable::dataMut(
	MemoryPersona const persona
) -> MemoryPersonaData &
{
	SRAT_ASSERT(valid(persona));
	return implData[persona.index];
}

auto csim::MemoryPersonaTable::forget(MemoryPersona const persona) -> void
{
	SRAT_ASSERT(valid(persona));
	implGenerations[persona.index] += 1u;
	implFree.emplace_back(persona.index);
}

auto csim::MemoryPersonaTable::personas() const -> std::vector<MemoryPersona>
{
	std::vector<MemoryPersona> live {};
	for (u32 index = 0u; index < implData.size(); ++index) {
		if ((implGenerations[index] & 1u) == 0u) { continue; }
		live.emplace_back(
			MemoryPersona {
				.index = index,
				.generation = implGenerations[index],
			}
		);
	}
	return live;
}
