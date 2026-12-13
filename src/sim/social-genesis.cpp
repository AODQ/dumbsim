#include <sim/social-genesis.hpp>

#include <sim/bond.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-romance.hpp>
#include <sim/lore.hpp>
#include <sim/memory-tie.hpp>
#include <sim/character.hpp>
#include <sim/person.hpp>
#include <sim/sampler.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance of the eldest at home living with someone of the other sex and about
//   the same age as a couple, and of a couple being married at the least
static constexpr f32 skImplGenesisCoupleChance = 0.85f;
static constexpr f32 skImplGenesisMarriedChance = 0.35f;

// age steps between parents and their children at the least
static constexpr i32 skImplGenesisGeneration = 2;

// chance of others of about the same age at home being siblings
static constexpr f32 skImplGenesisSiblingChance = 0.6f;

// chance of looking for a friend for every quarter of sociability, and of
//   making an enemy at all, given how well they would get on
static constexpr f32 skImplGenesisFriendChance = 0.6f;
static constexpr u32 skImplGenesisFriendFriction = 22u;
static constexpr f32 skImplGenesisRivalChance = 0.15f;
static constexpr u32 skImplGenesisRivalFriction = 25u;

// households either way that count as the neighborhood, and the chance of
//   knowing someone from it rather than from anywhere
static constexpr i32 skImplGenesisNearby = 3;
static constexpr f32 skImplGenesisNearbyChance = 0.5f;

// chance of having an ex, and of that having been a marriage
static constexpr f32 skImplGenesisExChance = 0.2f;
static constexpr f32 skImplGenesisExMarriedChance = 0.25f;

// chance of a single person seeing someone
static constexpr f32 skImplGenesisSeeingChance = 0.25f;

// chance of someone committed having an affair, at middling loyalty, and of
//   a friend knowing of it
static constexpr f32 skImplGenesisAffairChance = 0.05f;
static constexpr f32 skImplGenesisConfidantChance = 0.3f;

// how sure people are of what they know, by how they came to know it
static constexpr u8 skImplGenesisKnownHousehold = 95u;
static constexpr u8 skImplGenesisKnownFriend = 80u;
static constexpr u8 skImplGenesisKnownConfidant = 90u;

struct ImplGenesisPerson {
	entt::entity entity;
	csim::PersonId person;
	csim::PersonSex sex;
	// from the age trait, middle-aged when unknown
	i32 age;
	csim::CharacterPersonality personality;
	u32 household;
};

struct ImplGenesisLink {
	u32 other;
	csim::BondKind kind;
};

struct ImplGenesisMade {
	// in order for ordered kinds
	u32 a;
	u32 b;
	csim::BondKind kind;
};

struct ImplGenesis {
	csim::SocialGenesisInfo info;
	std::vector<ImplGenesisPerson> people;
	// people of each household, by index into people
	std::vector<std::vector<u32>> members;
	// bonds of each person, kept here so as not to search every bond
	std::vector<std::vector<ImplGenesisLink>> links;
	// in the order they were made
	std::vector<ImplGenesisMade> made;
};

static
auto impl_genesis_stream(
	ImplGenesis const & genesis,
	u64 const tag,
	u64 const entity
) -> csim::SampleStream
{
	return csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = genesis.info.worldSeed,
			.time = 0u,
			.entity = entity,
			.tag = tag,
		}
	);
}

// returns the value moved by up to the spread either way
static
auto impl_genesis_vary(
	csim::SampleStream & stream,
	i32 const value,
	i32 const spread
) -> i32
{
	u32 const range = static_cast<u32>(spread * 2 + 1);
	return value + static_cast<i32>(stream.nextU32Range(0u, range)) - spread;
}

[[nodiscard]]
static
auto impl_genesis_linked(
	ImplGenesis const & genesis,
	u32 const a,
	u32 const b
) -> bool
{
	return std::ranges::any_of(
		genesis.links[a],
		[b](ImplGenesisLink const & link) { return link.other == b; }
	);
}

[[nodiscard]]
static
auto impl_genesis_single(ImplGenesis const & genesis, u32 const person) -> bool
{
	return std::ranges::none_of(
		genesis.links[person],
		[&](ImplGenesisLink const & link) {
			if (link.kind != csim::BondKind::Romance) { return false; }
			std::optional<csim::Bond> const bond = csim::bond_find(
				genesis.people[person].person,
				genesis.people[link.other].person,
				csim::BondKind::Romance
			);
			return bond && csim::romance_stage_current(bond->stage);
		}
	);
}

[[nodiscard]]
static
auto impl_genesis_committed(
	ImplGenesis const & genesis,
	u32 const person
) -> bool
{
	return csim::bond_partner(genesis.people[person].person).has_value();
}

// makes the bond, or moves a romance along
static
auto impl_genesis_bond(
	ImplGenesis & genesis,
	u32 const a,
	u32 const b,
	csim::BondKind const kind,
	csim::RomanceStage const stage = csim::RomanceStage::Flirting
) -> void
{
	csim::bond_set(
		csim::BondSetInfo {
			.a = genesis.people[a].person,
			.b = genesis.people[b].person,
			.kind = kind,
			.stage = stage,
			.timestamp = genesis.info.timestamp,
		}
	);
	bool const known = std::ranges::any_of(
		genesis.links[a],
		[&](ImplGenesisLink const & link) {
			return link.other == b && link.kind == kind;
		}
	);
	if (known) { return; }
	genesis.links[a].emplace_back(ImplGenesisLink { .other = b, .kind = kind });
	genesis.links[b].emplace_back(ImplGenesisLink { .other = a, .kind = kind });
	genesis.made.emplace_back(ImplGenesisMade { .a = a, .b = b, .kind = kind });
}

// returns someone from the person's neighborhood or anywhere, never from its
//   own household, if the stream finds anyone
[[nodiscard]]
static
auto impl_genesis_acquaintance(
	ImplGenesis const & genesis,
	u32 const person,
	csim::SampleStream & stream
) -> std::optional<u32>
{
	u32 const householdCount = static_cast<u32>(genesis.members.size());
	if (householdCount < 2u) { return std::nullopt; }
	u32 const own = genesis.people[person].household;

	// -- which household
	u32 household = 0u;
	if (stream.nextChance(skImplGenesisNearbyChance)) {
		u32 const span = static_cast<u32>(skImplGenesisNearby * 2 + 1);
		i32 const step = (
			static_cast<i32>(stream.nextU32Range(0u, span))
			- skImplGenesisNearby
		);
		i64 const near = static_cast<i64>(own) + step;
		household = static_cast<u32>(
			std::clamp<i64>(near, 0, static_cast<i64>(householdCount) - 1)
		);
	} else {
		household = stream.nextU32Range(0u, householdCount);
	}
	if (household == own) { return std::nullopt; }

	// -- whom in it
	std::vector<u32> const & members = genesis.members[household];
	if (members.empty()) { return std::nullopt; }
	u32 const count = static_cast<u32>(members.size());
	return members[stream.nextU32Range(0u, count)];
}

// returns true if the two could be together, of the other sex and about the
//   same age
[[nodiscard]]
static
auto impl_genesis_suited(
	ImplGenesis const & genesis,
	u32 const a,
	u32 const b
) -> bool
{
	ImplGenesisPerson const & x = genesis.people[a];
	ImplGenesisPerson const & y = genesis.people[b];
	return a != b && x.sex != y.sex && std::abs(x.age - y.age) <= 1;
}

// how many people are looked at when looking for someone to be with
static constexpr u32 skImplGenesisSuitorTries = 6u;

// returns someone the person could be with that it has no bond with yet, if
//   the stream finds anyone
[[nodiscard]]
static
auto impl_genesis_suitor(
	ImplGenesis const & genesis,
	u32 const person,
	csim::SampleStream & stream
) -> std::optional<u32>
{
	for (u32 attempt = 0u; attempt < skImplGenesisSuitorTries; ++attempt) {
		std::optional<u32> const other = (
			impl_genesis_acquaintance(genesis, person, stream)
		);
		bool const fits = (
			other
			&& impl_genesis_suited(genesis, person, *other)
			&& !impl_genesis_linked(genesis, person, *other)
		);
		if (fits) { return other; }
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- impl households
// -----------------------------------------------------------------------------

// returns how likely a couple is married, more so the more romantic and the
//   older they are
[[nodiscard]]
static
auto impl_genesis_married_chance(
	ImplGenesisPerson const & a,
	ImplGenesisPerson const & b
) -> f32
{
	f32 const romantic = (
		static_cast<f32>(a.personality.romanticism + b.personality.romanticism)
		/ 400.0f
	);
	f32 const settled = std::min(a.age, b.age) >= 3 ? 0.2f : 0.0f;
	return skImplGenesisMarriedChance + romantic + settled;
}

// makes couples of the eldest at home, the young ones their children and those
//   of about the same age siblings
static
auto impl_genesis_households(ImplGenesis & genesis) -> void
{
	for (u32 index = 0u; index < genesis.members.size(); ++index) {
		// -- eldest first
		std::vector<u32> members = genesis.members[index];
		if (members.size() < 2u) { continue; }
		std::ranges::stable_sort(
			members,
			[&](u32 const a, u32 const b) {
				return genesis.people[a].age > genesis.people[b].age;
			}
		);
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-household"),
			index
		);

		// -- a couple
		u32 const eldest = members.front();
		std::optional<u32> spouse {};
		for (usize other = 1u; other < members.size(); ++other) {
			if (!impl_genesis_suited(genesis, eldest, members[other])) {
				continue;
			}
			spouse = members[other];
			break;
		}
		if (spouse && !stream.nextChance(skImplGenesisCoupleChance)) {
			spouse.reset();
		}
		if (spouse) {
			bool const married = stream.nextChance(
				impl_genesis_married_chance(
					genesis.people[eldest],
					genesis.people[*spouse]
				)
			);
			impl_genesis_bond(
				genesis,
				eldest,
				*spouse,
				csim::BondKind::Romance,
				(
					married
					? csim::RomanceStage::Married
					: csim::RomanceStage::Steady
				)
			);
		}

		// -- whose children the young ones are
		std::vector<u32> parents { eldest };
		if (spouse) { parents.emplace_back(*spouse); }
		i32 const youngestParent = (
			spouse
			? std::min(genesis.people[eldest].age, genesis.people[*spouse].age)
			: genesis.people[eldest].age
		);
		std::vector<u32> children {};
		for (u32 const member : members) {
			if (std::ranges::contains(parents, member)) { continue; }
			i32 const gap = youngestParent - genesis.people[member].age;
			if (gap < skImplGenesisGeneration) {
				// -- or the eldest's brother or sister
				if (stream.nextChance(skImplGenesisSiblingChance)) {
					impl_genesis_bond(
						genesis,
						eldest,
						member,
						csim::BondKind::Sibling
					);
				}
				continue;
			}
			for (u32 const parent : parents) {
				impl_genesis_bond(
					genesis,
					parent,
					member,
					csim::BondKind::Parent
				);
			}
			children.emplace_back(member);
		}

		// -- who are each other's siblings
		for (usize a = 0u; a < children.size(); ++a) {
			for (usize b = a + 1u; b < children.size(); ++b) {
				impl_genesis_bond(
					genesis,
					children[a],
					children[b],
					csim::BondKind::Sibling
				);
			}
		}
	}
}

// -----------------------------------------------------------------------------
// -- impl about town
// -----------------------------------------------------------------------------

// makes friends of those who get on, more for the sociable, and the odd enemy
//   of those who don't, more for the impatient
static
auto impl_genesis_friends(ImplGenesis & genesis) -> void
{
	for (u32 person = 0u; person < genesis.people.size(); ++person) {
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-friends"),
			person
		);
		csim::CharacterPersonality const & own = (
			genesis.people[person].personality
		);

		// -- friends
		u32 const tries = 1u + own.sociability / 25u;
		for (u32 attempt = 0u; attempt < tries; ++attempt) {
			if (!stream.nextChance(skImplGenesisFriendChance)) { continue; }
			std::optional<u32> const other = (
				impl_genesis_acquaintance(genesis, person, stream)
			);
			if (!other || impl_genesis_linked(genesis, person, *other)) {
				continue;
			}
			u32 const friction = csim::character_personality_friction(
				own,
				genesis.people[*other].personality
			);
			if (friction > skImplGenesisFriendFriction) { continue; }
			impl_genesis_bond(genesis, person, *other, csim::BondKind::Friend);
		}

		// -- an enemy
		f32 const temper = (
			skImplGenesisRivalChance * (200u - own.patience) / 100.0f
		);
		if (!stream.nextChance(temper)) { continue; }
		std::optional<u32> const other = (
			impl_genesis_acquaintance(genesis, person, stream)
		);
		if (!other || impl_genesis_linked(genesis, person, *other)) {
			continue;
		}
		u32 const friction = csim::character_personality_friction(
			own,
			genesis.people[*other].personality
		);
		if (friction < skImplGenesisRivalFriction) { continue; }
		impl_genesis_bond(genesis, person, *other, csim::BondKind::Rival);
	}
}

// gives some people an ex, which was a marriage now and then
static
auto impl_genesis_exes(ImplGenesis & genesis) -> void
{
	for (u32 person = 0u; person < genesis.people.size(); ++person) {
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-exes"),
			person
		);
		if (!stream.nextChance(skImplGenesisExChance)) { continue; }
		std::optional<u32> const other = (
			impl_genesis_suitor(genesis, person, stream)
		);
		if (!other) { continue; }
		bool const married = stream.nextChance(skImplGenesisExMarriedChance);
		impl_genesis_bond(
			genesis,
			person,
			*other,
			csim::BondKind::Romance,
			married ? csim::RomanceStage::Married : csim::RomanceStage::Steady
		);
		impl_genesis_bond(
			genesis,
			person,
			*other,
			csim::BondKind::Romance,
			csim::RomanceStage::Ex
		);
	}
}

// returns how far two people would go to begin with, given how romantic they
//   are between them
[[nodiscard]]
static
auto impl_genesis_seeing_stage(
	ImplGenesisPerson const & a,
	ImplGenesisPerson const & b,
	csim::SampleStream & stream
) -> csim::RomanceStage
{
	u32 const romantic = (
		(a.personality.romanticism + b.personality.romanticism) / 2u
	);
	if (romantic < 40u) { return csim::RomanceStage::Hookup; }
	if (romantic > 65u) { return csim::RomanceStage::Dating; }
	return (
		stream.nextChance(0.5f)
		? csim::RomanceStage::Flirting
		: csim::RomanceStage::Dating
	);
}

// lets some single people see someone single they have chemistry with
static
auto impl_genesis_seeing(ImplGenesis & genesis) -> void
{
	entt::registry const & registry = genesis.info.registry;
	for (u32 person = 0u; person < genesis.people.size(); ++person) {
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-seeing"),
			person
		);
		if (!impl_genesis_single(genesis, person)) { continue; }
		if (!stream.nextChance(skImplGenesisSeeingChance)) { continue; }

		// -- the one it has the most chemistry with, both ways
		std::optional<u32> best {};
		i32 bestChemistry = 0;
		for (u32 attempt = 0u; attempt < skImplGenesisSuitorTries; ++attempt) {
			std::optional<u32> const other = (
				impl_genesis_acquaintance(genesis, person, stream)
			);
			bool const fits = (
				other
				&& impl_genesis_suited(genesis, person, *other)
				&& impl_genesis_single(genesis, *other)
				&& !impl_genesis_linked(genesis, person, *other)
			);
			if (!fits) { continue; }
			entt::entity const a = genesis.people[person].entity;
			entt::entity const b = genesis.people[*other].entity;
			i32 const chemistry = std::min(
				csim::character_chemistry(registry, a, b),
				csim::character_chemistry(registry, b, a)
			);
			if (chemistry < bestChemistry) { continue; }
			best = other;
			bestChemistry = chemistry;
		}
		if (!best) { continue; }
		impl_genesis_bond(
			genesis,
			person,
			*best,
			csim::BondKind::Romance,
			impl_genesis_seeing_stage(
				genesis.people[person],
				genesis.people[*best],
				stream
			)
		);
	}
}

// lets the odd committed person carry on with someone else, the less loyal the
//   more likely
static
auto impl_genesis_affairs(ImplGenesis & genesis) -> void
{
	for (u32 person = 0u; person < genesis.people.size(); ++person) {
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-affairs"),
			person
		);
		if (!impl_genesis_committed(genesis, person)) { continue; }
		ImplGenesisPerson const & cheat = genesis.people[person];
		f32 const disloyal = (
			skImplGenesisAffairChance
			* static_cast<f32>(100u - cheat.personality.loyalty) / 50.0f
		);
		if (!stream.nextChance(disloyal)) { continue; }
		std::optional<u32> const other = (
			impl_genesis_suitor(genesis, person, stream)
		);
		if (!other) { continue; }
		bool const fling = cheat.personality.romanticism < 50u;
		impl_genesis_bond(
			genesis,
			person,
			*other,
			csim::BondKind::Romance,
			fling ? csim::RomanceStage::Hookup : csim::RomanceStage::Dating
		);
	}
}

// -----------------------------------------------------------------------------
// -- impl feelings
// -----------------------------------------------------------------------------

// how well people know those they have a bond with
static constexpr u16 skImplGenesisFamiliarityKin = 2000u;
static constexpr u16 skImplGenesisFamiliarityLover = 1800u;
static constexpr u16 skImplGenesisFamiliarityFriend = 1400u;
static constexpr u16 skImplGenesisFamiliarityEx = 600u;
static constexpr u16 skImplGenesisFamiliarityRival = 700u;

// returns the persona the one knows the other by, having met them
static
auto impl_genesis_meet(
	ImplGenesis & genesis,
	u32 const from,
	u32 const to
) -> csim::MemoryPersona
{
	entt::registry & registry = genesis.info.registry;
	entt::entity const other = genesis.people[to].entity;
	auto & memory = (
		registry.get<csim::CharacterComponentMemory>(
			genesis.people[from].entity
		)
	);
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = other,
			.appearance = (
				registry.get<csim::CharacterComponentAppearance>(other).value
			),
			.cues = (
				static_cast<u8>(csim::MemoryPersonaCue::Face)
				| static_cast<u8>(csim::MemoryPersonaCue::Voice)
			),
			.name = registry.get<csim::CharacterComponentName>(other).value,
		},
		genesis.info.timestamp
	);
}

// what one feels about the other, before any variation
struct ImplGenesisFeelings {
	i32 liking;
	// a first impression that liking drifts back to
	i32 impression;
	i32 respect;
	// on top of chemistry, which it rests at, and higher still while in love
	i32 attraction;
	i32 attractionRest;
	u16 familiarity;
};

// returns what the one feels about the other given the bond, where the parent
//   of a parent bond is the first
[[nodiscard]]
static
auto impl_genesis_feelings(
	csim::Bond const & bond,
	bool const first
) -> ImplGenesisFeelings
{
	switch (bond.kind) {
		case csim::BondKind::Parent:
			return {
				.liking = first ? 50 : 35,
				.impression = 0,
				.respect = first ? 15 : 35,
				.attraction = 0,
				.attractionRest = 0,
				.familiarity = skImplGenesisFamiliarityKin,
			};
		case csim::BondKind::Sibling:
			return {
				.liking = 30,
				.impression = 0,
				.respect = 10,
				.attraction = 0,
				.attractionRest = 0,
				.familiarity = skImplGenesisFamiliarityKin,
			};
		case csim::BondKind::Friend:
			return {
				.liking = 45,
				.impression = 20,
				.respect = 25,
				.attraction = 0,
				.attractionRest = 0,
				.familiarity = skImplGenesisFamiliarityFriend,
			};
		case csim::BondKind::Rival:
			return {
				.liking = -45,
				.impression = -25,
				.respect = -25,
				.attraction = 0,
				.attractionRest = 0,
				.familiarity = skImplGenesisFamiliarityRival,
			};
		case csim::BondKind::Romance:
			break;
	}
	switch (bond.stage) {
		case csim::RomanceStage::Flirting:
		case csim::RomanceStage::Hookup:
			return {
				.liking = 20,
				.impression = 0,
				.respect = 5,
				.attraction = 45,
				.attractionRest = 15,
				.familiarity = skImplGenesisFamiliarityFriend,
			};
		case csim::RomanceStage::Dating:
			return {
				.liking = 35,
				.impression = 10,
				.respect = 20,
				.attraction = 45,
				.attractionRest = 15,
				.familiarity = skImplGenesisFamiliarityLover,
			};
		case csim::RomanceStage::Steady:
		case csim::RomanceStage::Married:
			return {
				.liking = 50,
				.impression = 20,
				.respect = 35,
				.attraction = 35,
				.attractionRest = 15,
				.familiarity = skImplGenesisFamiliarityLover,
			};
		case csim::RomanceStage::Ex:
			break;
	}
	return {
		.liking = -15,
		.impression = -10,
		.respect = 0,
		.attraction = 0,
		.attractionRest = 0,
		.familiarity = skImplGenesisFamiliarityEx,
	};
}

static
auto impl_genesis_tie(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const persona,
	csim::MemoryTieKind const kind,
	i32 const change,
	csim::CalendarTimestamp const timestamp
) -> void
{
	if (change == 0) { return; }
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		persona,
		kind,
		csim::MemoryTieReason {
			.action = csim::MemoryAction::History,
			.change = static_cast<i8>(
				std::clamp(
					change,
					-csim::skMemoryTieStrengthMax,
					csim::skMemoryTieStrengthMax
				)
			),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = timestamp,
		}
	);
}

// lets the one feel about the other the way the bond has it
static
auto impl_genesis_feel(
	ImplGenesis & genesis,
	csim::Bond const & bond,
	u32 const from,
	u32 const to,
	bool const first,
	csim::SampleStream & stream
) -> void
{
	entt::registry & registry = genesis.info.registry;
	entt::entity const self = genesis.people[from].entity;
	auto & memory = registry.get<csim::CharacterComponentMemory>(self);
	csim::MemoryPersona const persona = impl_genesis_meet(genesis, from, to);
	ImplGenesisFeelings const feelings = impl_genesis_feelings(bond, first);
	csim::CalendarTimestamp const now = genesis.info.timestamp;
	memory.personaFamiliarize(persona, feelings.familiarity);

	// -- liking, which may have made a lasting impression
	if (feelings.impression != 0) {
		memory.tiesMut().impress(
			persona,
			csim::MemoryTieReason {
				.action = csim::MemoryAction::History,
				.change = static_cast<i8>(feelings.impression),
				.source = csim::skMemoryPersonaSelf,
				.timestamp = now,
			}
		);
	}
	impl_genesis_tie(
		memory,
		persona,
		csim::MemoryTieKind::Liking,
		impl_genesis_vary(stream, feelings.liking, 15),
		now
	);
	impl_genesis_tie(
		memory,
		persona,
		csim::MemoryTieKind::Respect,
		impl_genesis_vary(stream, feelings.respect, 15),
		now
	);

	// -- attraction, for anyone it could be attracted to
	entt::entity const other = genesis.people[to].entity;
	if (!csim::character_romance_possible(registry, self, other)) { return; }
	i32 const chemistry = csim::character_chemistry(registry, self, other);
	memory.tiesMut().restAssign(
		csim::skMemoryPersonaSelf,
		persona,
		csim::MemoryTieKind::Attraction,
		chemistry + feelings.attractionRest
	);
	impl_genesis_tie(
		memory,
		persona,
		csim::MemoryTieKind::Attraction,
		impl_genesis_vary(stream, chemistry + feelings.attraction, 15),
		now
	);
}

// how much less those having an affair think of who they are cheating on,
//   which is what led them to it
static constexpr i32 skImplGenesisCheatAttraction = -35;
static constexpr i32 skImplGenesisCheatRespect = -25;

// gives everyone the feelings their bonds call for
static
auto impl_genesis_feelings_apply(ImplGenesis & genesis) -> void
{
	for (usize index = 0u; index < genesis.made.size(); ++index) {
		ImplGenesisMade const made = genesis.made[index];
		std::optional<csim::Bond> const bond = csim::bond_find(
			genesis.people[made.a].person,
			genesis.people[made.b].person,
			made.kind
		);
		if (!bond) { continue; }
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-feelings"),
			index
		);
		impl_genesis_feel(genesis, *bond, made.a, made.b, true, stream);
		impl_genesis_feel(genesis, *bond, made.b, made.a, false, stream);
	}

	// -- cheats who have gone off whoever they are with
	entt::registry & registry = genesis.info.registry;
	for (u32 person = 0u; person < genesis.people.size(); ++person) {
		if (!csim::bond_unfaithful(genesis.people[person].person)) { continue; }
		std::optional<csim::PersonId> const partner = (
			csim::bond_partner(genesis.people[person].person)
		);
		if (!partner) { continue; }
		auto const it = std::ranges::find(
			genesis.people,
			*partner,
			&ImplGenesisPerson::person
		);
		if (it == genesis.people.end()) { continue; }
		u32 const other = static_cast<u32>(it - genesis.people.begin());
		csim::MemoryPersona const persona = (
			impl_genesis_meet(genesis, person, other)
		);
		auto & memory = (
			registry.get<csim::CharacterComponentMemory>(
				genesis.people[person].entity
			)
		);
		csim::CalendarTimestamp const now = genesis.info.timestamp;
		impl_genesis_tie(
			memory,
			persona,
			csim::MemoryTieKind::Attraction,
			skImplGenesisCheatAttraction,
			now
		);
		impl_genesis_tie(
			memory,
			persona,
			csim::MemoryTieKind::Respect,
			skImplGenesisCheatRespect,
			now
		);
	}
}

// -----------------------------------------------------------------------------
// -- impl beliefs
// -----------------------------------------------------------------------------

// who besides the two would know of a bond
enum struct ImplGenesisVisibility : u8 {
	// only the two
	Private,
	// and those they live with
	Household,
	// and their friends too
	Public,
};

// returns true if the romance is an affair for either of the two, cheating on
//   someone it is committed to
[[nodiscard]]
static
auto impl_genesis_affair(csim::Bond const & bond) -> bool
{
	if (bond.kind != csim::BondKind::Romance) { return false; }
	if (!csim::romance_stage_current(bond.stage)) { return false; }
	std::optional<csim::PersonId> const partnerA = csim::bond_partner(bond.a);
	std::optional<csim::PersonId> const partnerB = csim::bond_partner(bond.b);
	return (
		(partnerA && *partnerA != bond.b) || (partnerB && *partnerB != bond.a)
	);
}

[[nodiscard]]
static
auto impl_genesis_visibility(csim::Bond const & bond) -> ImplGenesisVisibility
{
	switch (bond.kind) {
		case csim::BondKind::Parent:
		case csim::BondKind::Sibling:
			return ImplGenesisVisibility::Public;
		case csim::BondKind::Friend:
		case csim::BondKind::Rival:
			return ImplGenesisVisibility::Household;
		case csim::BondKind::Romance:
			break;
	}
	if (impl_genesis_affair(bond)) { return ImplGenesisVisibility::Private; }
	switch (bond.stage) {
		case csim::RomanceStage::Flirting:
		case csim::RomanceStage::Hookup:
			return ImplGenesisVisibility::Private;
		case csim::RomanceStage::Dating:
		case csim::RomanceStage::Steady:
		case csim::RomanceStage::Married:
			return ImplGenesisVisibility::Public;
		case csim::RomanceStage::Ex:
			break;
	}
	return (
		csim::romance_stage_committed(bond.peak)
		? ImplGenesisVisibility::Public
		: ImplGenesisVisibility::Private
	);
}

// returns the persona the believer knows the person by, itself if it is them
static
auto impl_genesis_persona(
	ImplGenesis & genesis,
	u32 const believer,
	u32 const person
) -> csim::MemoryPersona
{
	if (believer == person) { return csim::skMemoryPersonaSelf; }
	entt::registry & registry = genesis.info.registry;
	auto & memory = (
		registry.get<csim::CharacterComponentMemory>(
			genesis.people[believer].entity
		)
	);
	return memory.introduce(
		registry.get<csim::CharacterComponentName>(
			genesis.people[person].entity
		).value,
		genesis.info.timestamp
	);
}

// lets the believer know of the bond, having heard of it from the source
static
auto impl_genesis_tell(
	ImplGenesis & genesis,
	ImplGenesisMade const & made,
	csim::Bond const & bond,
	u32 const believer,
	std::optional<u32> const source,
	u8 const confidence
) -> void
{
	entt::registry & registry = genesis.info.registry;
	auto & memory = (
		registry.get<csim::CharacterComponentMemory>(
			genesis.people[believer].entity
		)
	);
	memory.bondsMut().believe(
		csim::MemoryBondBelief {
			.a = impl_genesis_persona(genesis, believer, made.a),
			.b = impl_genesis_persona(genesis, believer, made.b),
			.kind = bond.kind,
			.stage = bond.stage,
			.source = (
				source
				? impl_genesis_persona(genesis, believer, *source)
				: csim::skMemoryPersonaSelf
			),
			.confidence = confidence,
			.timestamp = genesis.info.timestamp,
		}
	);
}

// lets everyone who would know of each bond believe it
static
auto impl_genesis_beliefs(ImplGenesis & genesis) -> void
{
	for (usize index = 0u; index < genesis.made.size(); ++index) {
		ImplGenesisMade const made = genesis.made[index];
		std::optional<csim::Bond> const bond = csim::bond_find(
			genesis.people[made.a].person,
			genesis.people[made.b].person,
			made.kind
		);
		if (!bond) { continue; }

		// -- the two themselves
		impl_genesis_tell(genesis, made, *bond, made.a, std::nullopt, 100u);
		impl_genesis_tell(genesis, made, *bond, made.b, std::nullopt, 100u);
		ImplGenesisVisibility const visibility = impl_genesis_visibility(*bond);

		// -- maybe one friend of whoever is cheating
		if (visibility == ImplGenesisVisibility::Private) {
			if (!impl_genesis_affair(*bond)) { continue; }
			csim::SampleStream stream = impl_genesis_stream(
				genesis,
				csim::hash_tag("social-genesis-confidant"),
				index
			);
			if (!stream.nextChance(skImplGenesisConfidantChance)) { continue; }
			bool const aCheats = csim::bond_unfaithful(bond->a);
			u32 const cheat = aCheats ? made.a : made.b;
			for (ImplGenesisLink const & link : genesis.links[cheat]) {
				if (link.kind != csim::BondKind::Friend) { continue; }
				impl_genesis_tell(
					genesis,
					made,
					*bond,
					link.other,
					cheat,
					skImplGenesisKnownConfidant
				);
				break;
			}
			continue;
		}

		// -- those they live with
		for (u32 const party : { made.a, made.b }) {
			u32 const household = genesis.people[party].household;
			for (u32 const member : genesis.members[household]) {
				if (member == made.a || member == made.b) { continue; }
				impl_genesis_tell(
					genesis,
					made,
					*bond,
					member,
					std::nullopt,
					skImplGenesisKnownHousehold
				);
			}
		}
		if (visibility != ImplGenesisVisibility::Public) { continue; }

		// -- and their friends
		for (u32 const party : { made.a, made.b }) {
			for (ImplGenesisLink const & link : genesis.links[party]) {
				if (link.kind != csim::BondKind::Friend) { continue; }
				if (link.other == made.a || link.other == made.b) { continue; }
				impl_genesis_tell(
					genesis,
					made,
					*bond,
					link.other,
					party,
					skImplGenesisKnownFriend
				);
			}
		}
	}
}

// -----------------------------------------------------------------------------
// -- impl lore
// -----------------------------------------------------------------------------

static
auto impl_genesis_lore(
	ImplGenesis const & genesis,
	csim::LoreKind const kind,
	std::array<csim::PersonId, csim::skLoreActorsMax> const & actors,
	csim::RomanceStage const stage = csim::RomanceStage::Flirting,
	bool const secret = false
) -> void
{
	csim::lore_record(
		csim::LoreRecordInfo {
			.kind = kind,
			.actors = actors,
			.stage = stage,
			.timestamp = genesis.info.timestamp,
			.secret = secret,
			.seeded = true,
		}
	);
}

// writes down everything as it is when the world begins
static
auto impl_genesis_chronicle(ImplGenesis const & genesis) -> void
{
	csim::PersonId const none = csim::skPersonIdSentinel;
	for (ImplGenesisMade const & made : genesis.made) {
		std::optional<csim::Bond> const bond = csim::bond_find(
			genesis.people[made.a].person,
			genesis.people[made.b].person,
			made.kind
		);
		if (!bond) { continue; }
		csim::PersonId const a = genesis.people[made.a].person;
		csim::PersonId const b = genesis.people[made.b].person;
		switch (bond->kind) {
			case csim::BondKind::Parent:
				impl_genesis_lore(
					genesis,
					csim::LoreKind::Parent,
					{ a, b, none }
				);
				continue;
			case csim::BondKind::Sibling:
				impl_genesis_lore(
					genesis,
					csim::LoreKind::Siblings,
					{ a, b, none }
				);
				continue;
			case csim::BondKind::Friend:
				impl_genesis_lore(
					genesis,
					csim::LoreKind::Befriended,
					{ a, b, none }
				);
				continue;
			case csim::BondKind::Rival:
				impl_genesis_lore(
					genesis,
					csim::LoreKind::Rivals,
					{ a, b, none }
				);
				continue;
			case csim::BondKind::Romance:
				break;
		}

		// -- how far it went, and if it is over
		impl_genesis_lore(
			genesis,
			csim::LoreKind::Courted,
			{ a, b, none },
			bond->peak
		);
		if (!csim::romance_stage_current(bond->stage)) {
			impl_genesis_lore(
				genesis,
				csim::LoreKind::BrokeUp,
				{ a, b, none },
				bond->peak
			);
			continue;
		}

		// -- behind someone's back
		for (bool const first : { true, false }) {
			csim::PersonId const cheat = first ? a : b;
			csim::PersonId const lover = first ? b : a;
			std::optional<csim::PersonId> const partner = (
				csim::bond_partner(cheat)
			);
			if (!partner || *partner == lover) { continue; }
			impl_genesis_lore(
				genesis,
				csim::LoreKind::Affair,
				{ cheat, lover, *partner },
				bond->stage,
				true
			);
		}
	}
}

// -----------------------------------------------------------------------------
// -- impl contacts
// -----------------------------------------------------------------------------

// chance of still having an ex's contact, once it was serious
static constexpr f32 skImplGenesisExContactChance = 0.5f;

// returns true if the two would have each other's contact
[[nodiscard]]
static
auto impl_genesis_in_touch(
	csim::Bond const & bond,
	csim::SampleStream & stream
) -> bool
{
	switch (bond.kind) {
		case csim::BondKind::Parent:
		case csim::BondKind::Sibling:
		case csim::BondKind::Friend:
			return true;
		case csim::BondKind::Rival:
			return false;
		case csim::BondKind::Romance:
			break;
	}
	if (csim::romance_stage_current(bond.stage)) { return true; }
	return (
		csim::romance_stage_committed(bond.peak)
		&& stream.nextChance(skImplGenesisExContactChance)
	);
}

// gives everyone the contacts of family, friends and lovers
static
auto impl_genesis_contacts(ImplGenesis & genesis) -> void
{
	entt::registry & registry = genesis.info.registry;
	for (usize index = 0u; index < genesis.made.size(); ++index) {
		ImplGenesisMade const made = genesis.made[index];
		entt::entity const a = genesis.people[made.a].entity;
		entt::entity const b = genesis.people[made.b].entity;
		bool const both = (
			registry.all_of<csim::CharacterComponentContacts>(a)
			&& registry.all_of<csim::CharacterComponentContacts>(b)
		);
		if (!both) { continue; }
		std::optional<csim::Bond> const bond = csim::bond_find(
			genesis.people[made.a].person,
			genesis.people[made.b].person,
			made.kind
		);
		if (!bond) { continue; }
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-genesis-contacts"),
			index
		);
		if (!impl_genesis_in_touch(*bond, stream)) { continue; }
		csim::character_contacts_add(registry, a, b, genesis.info.timestamp);
	}
}

// -----------------------------------------------------------------------------
// -- impl history
// -----------------------------------------------------------------------------

// how many people someone runs into in a week, before sociability adds up to
//   three more, and who they are: those at home, those already known, the
//   better liked the likelier, or anyone about town
static constexpr u32 skImplHistoryEncounters = 2u;
static constexpr u32 skImplHistorySociable = 33u;
static constexpr f32 skImplHistoryHousemateChance = 0.35f;
static constexpr f32 skImplHistoryKnownChance = 0.35f;

// how drawn anyone known is to begin with, before liking and attraction
static constexpr i32 skImplHistoryDrawn = 10;

// friction past which people argue now and then, how likely it is for each
//   point past it at middling patience, how likely at most, and what an
//   argument costs
static constexpr u32 skImplHistoryArgueFriction = 15u;
static constexpr f32 skImplHistoryArguePerPoint = 0.01f;
static constexpr f32 skImplHistoryArgueMost = 0.5f;
static constexpr i32 skImplHistoryArgueLiking = -6;
static constexpr i32 skImplHistoryArgueRespect = -3;
static constexpr i32 skImplHistoryArgueIrritation = 15;

// how well people get to know each other for running into each other
static constexpr u16 skImplHistoryFamiliarity = 250u;

// friction at which people take to each other or don't, and how much each
//   meeting moves liking, either way and at random
static constexpr u32 skImplHistoryFits = 21u;
static constexpr u32 skImplHistoryClashes = 27u;
static constexpr i32 skImplHistoryFitLiking = 3;
static constexpr i32 skImplHistoryClashLiking = -2;
static constexpr i32 skImplHistoryLikingNoise = 2;

// liking and friction with which respect slowly grows
static constexpr i32 skImplHistoryRespectLiking = 20;
static constexpr u32 skImplHistoryRespectFriction = 24u;

// years before history at most that couples living together got together
static constexpr i64 skImplHistoryCoupleYearsMax = 5;

// returns the persona the one knows the other by, having run into them
static
auto impl_history_meet(
	entt::registry & registry,
	entt::entity const from,
	entt::entity const to,
	csim::CalendarTimestamp const now
) -> csim::MemoryPersona
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(from);
	return memory.observe(
		csim::MemoryPersonaObservation {
			.entity = to,
			.appearance = (
				registry.get<csim::CharacterComponentAppearance>(to).value
			),
			.cues = (
				static_cast<u8>(csim::MemoryPersonaCue::Face)
				| static_cast<u8>(csim::MemoryPersonaCue::Voice)
			),
			.name = registry.get<csim::CharacterComponentName>(to).value,
		},
		now
	);
}

// lets the one get to know the other a little better, liking them more the
//   better they get on, and respecting them slowly once it likes them
static
auto impl_history_get_on(
	entt::registry & registry,
	entt::entity const from,
	entt::entity const to,
	u32 const friction,
	csim::SampleStream & stream,
	csim::CalendarTimestamp const now
) -> void
{
	auto & memory = registry.get<csim::CharacterComponentMemory>(from);
	csim::MemoryPersona const persona = (
		impl_history_meet(registry, from, to, now)
	);
	memory.personaFamiliarize(persona, skImplHistoryFamiliarity);
	csim::character_romance_meet(
		csim::CharacterRomanceMeetInfo {
			.registry = registry,
			.character = from,
			.other = to,
			.persona = persona,
			.timestamp = now,
		},
		memory
	);
	i32 const getOn = (
		friction <= skImplHistoryFits
		? skImplHistoryFitLiking
		: friction >= skImplHistoryClashes
		? skImplHistoryClashLiking
		: 1
	);
	impl_genesis_tie(
		memory,
		persona,
		csim::MemoryTieKind::Liking,
		impl_genesis_vary(stream, getOn, skImplHistoryLikingNoise),
		now
	);
	bool const respects = (
		memory.liking(persona) >= skImplHistoryRespectLiking
		&& friction <= skImplHistoryRespectFriction
	);
	if (respects) {
		impl_genesis_tie(memory, persona, csim::MemoryTieKind::Respect, 1, now);
	}
}

// lets the two argue now and then, the more they rub each other the wrong way
//   and the less patient the one is, costing both some liking and respect
static
auto impl_history_argue(
	entt::registry & registry,
	entt::entity const a,
	entt::entity const b,
	u32 const friction,
	csim::SampleStream & stream,
	csim::CalendarTimestamp const now
) -> void
{
	if (friction <= skImplHistoryArgueFriction) { return; }
	u8 const patience = csim::character_personality_base(registry, a).patience;
	f32 const chance = std::min(
		static_cast<f32>(friction - skImplHistoryArgueFriction)
			* skImplHistoryArguePerPoint
			* static_cast<f32>(100u - patience) / 50.0f,
		skImplHistoryArgueMost
	);
	if (!stream.nextChance(chance)) { return; }
	for (bool const first : { true, false }) {
		entt::entity const from = first ? a : b;
		entt::entity const to = first ? b : a;
		auto & memory = registry.get<csim::CharacterComponentMemory>(from);
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(to)
		);
		if (!persona) { continue; }
		auto const tie = [&](csim::MemoryTieKind const kind, i32 const change) {
			memory.tiesMut().change(
				csim::skMemoryPersonaSelf,
				*persona,
				kind,
				csim::MemoryTieReason {
					.action = csim::MemoryAction::Argument,
					.change = static_cast<i8>(change),
					.source = csim::skMemoryPersonaSelf,
					.timestamp = now,
				}
			);
		};
		tie(csim::MemoryTieKind::Liking, skImplHistoryArgueLiking);
		tie(csim::MemoryTieKind::Respect, skImplHistoryArgueRespect);
		memory.irritate(
			*persona,
			skImplHistoryArgueIrritation,
			csim::MemoryAction::Argument,
			now
		);
	}
}

// says the line between the two, and the answer to it if there is one, as if
//   in conversation though nobody else hears
static
auto impl_history_say(
	entt::registry & registry,
	entt::entity const speaker,
	entt::entity const addressee,
	csim::CommunicationContent const & content,
	csim::CalendarTimestamp const now
) -> void
{
	csim::character_romance_said(
		registry,
		csim::SpeechAction {
			.content = content,
			.speaker = speaker,
			.addressee = addressee,
			.conversation = {},
			.position = (
				registry.get<csim::CharacterComponentPosition>(speaker).value
			),
			.range = 0u,
			.timestamp = now,
			.duration = { 1u },
		},
		now
	);
}

// lets the speaker bring up whatever romance it has on its mind with the
//   other, by the same rules as in conversation, and the other answer
static
auto impl_history_talk(
	ImplGenesis & genesis,
	entt::entity const speaker,
	entt::entity const other,
	csim::CalendarTimestamp const now
) -> void
{
	entt::registry & registry = genesis.info.registry;
	std::array<entt::entity, 2> const pair { speaker, other };
	csim::CharacterGossipPickInfo const pickInfo {
		.registry = registry,
		.speaker = speaker,
		.participants = { pair.data(), pair.size() },
		.timestamp = now,
		.worldSeed = genesis.info.worldSeed,
	};
	auto const answered = [&](csim::CommunicationContent const & asked) {
		impl_history_say(registry, speaker, other, asked, now);
		csim::CommunicationContent answer = asked;
		using Kind = csim::CommunicationKind;
		if (asked.kind == Kind::Accuse) {
			answer = csim::character_accuse_answer(
				registry,
				other,
				speaker,
				asked
			);
		} else if (asked.kind == Kind::Propose) {
			answer.kind = csim::character_propose_answer(
				registry,
				other,
				speaker,
				asked.romance
			);
		} else if (asked.kind == Kind::Flirt) {
			answer.kind = (
				csim::character_flirt_answer(registry, other, speaker)
			);
		} else {
			return;
		}
		impl_history_say(registry, other, speaker, answer, now);
	};

	// -- in the order it would in conversation
	std::optional<csim::ConversationQuestion> const accusation = (
		csim::character_accuse_pick(pickInfo)
	);
	if (accusation) {
		answered(accusation->content);
		return;
	}
	if (csim::character_breakup_pick(pickInfo) == other) {
		impl_history_say(
			registry,
			speaker,
			other,
			csim::CommunicationContent {
				.kind = csim::CommunicationKind::BreakUp,
				.plan = {},
			},
			now
		);
		return;
	}
	std::optional<csim::CharacterProposalPick> const proposal = (
		csim::character_propose_pick(pickInfo)
	);
	if (proposal) {
		answered(
			csim::CommunicationContent {
				.kind = csim::CommunicationKind::Propose,
				.plan = {},
				.romance = proposal->stage,
			}
		);
		return;
	}
	if (csim::character_flirt_pick(pickInfo) == other) {
		answered(
			csim::CommunicationContent {
				.kind = csim::CommunicationKind::Flirt,
				.plan = {},
			}
		);
		return;
	}
	std::optional<csim::CommunicationContent> const gossip = (
		csim::character_romance_gossip_pick(pickInfo)
	);
	if (gossip) { impl_history_say(registry, speaker, other, *gossip, now); }
}

// returns whom the person runs into: someone at home, someone it knows, or
//   anyone about town
[[nodiscard]]
static
auto impl_history_encounter_pick(
	ImplGenesis const & genesis,
	u32 const person,
	csim::SampleStream & stream
) -> entt::entity
{
	entt::registry const & registry = genesis.info.registry;
	entt::entity const self = genesis.people[person].entity;

	// -- at home
	std::vector<u32> const & home = (
		genesis.members[genesis.people[person].household]
	);
	if (home.size() > 1u && stream.nextChance(skImplHistoryHousemateChance)) {
		u32 const other = home[
			stream.nextU32Range(0u, static_cast<u32>(home.size()))
		];
		if (other == person) { return entt::null; }
		return genesis.people[other].entity;
	}

	// -- someone already known, the better liked or fancied the likelier
	auto const & memory = registry.get<csim::CharacterComponentMemory>(self);
	std::vector<csim::MemoryPersona> const known = memory.personas().personas();
	if (!known.empty() && stream.nextChance(skImplHistoryKnownChance)) {
		std::vector<u32> weights {};
		u32 total = 0u;
		for (csim::MemoryPersona const persona : known) {
			i32 const fancy = memory.ties().strength(
				csim::skMemoryPersonaSelf,
				persona,
				csim::MemoryTieKind::Attraction
			);
			i32 const drawn = (
				memory.liking(persona) + std::max(fancy, 0) + skImplHistoryDrawn
			);
			auto const weight = static_cast<u32>(std::max(drawn, 1));
			weights.emplace_back(weight);
			total += weight;
		}
		u32 pick = stream.nextU32Range(0u, total);
		usize chosen = known.size() - 1u;
		for (usize index = 0u; index < known.size(); ++index) {
			if (pick < weights[index]) {
				chosen = index;
				break;
			}
			pick -= weights[index];
		}
		csim::MemoryPersona const persona = known[chosen];
		entt::entity const other = memory.personas().data(persona).believed;
		bool const living = (
			other != entt::null
			&& registry.valid(other)
			&& registry.all_of<csim::CharacterComponentMemory>(other)
		);
		return living ? other : entt::entity { entt::null };
	}

	// -- or anyone about town
	std::optional<u32> const met = (
		impl_genesis_acquaintance(genesis, person, stream)
	);
	return met ? genesis.people[*met].entity : entt::entity { entt::null };
}

// writes down the families, and when couples got together, before history
static
auto impl_history_founding(ImplGenesis const & genesis) -> void
{
	csim::PersonId const none = csim::skPersonIdSentinel;
	i64 const days = (
		static_cast<i64>(genesis.info.historyYears) * csim::skLoreDaysPerYear
	);
	for (usize index = 0u; index < genesis.made.size(); ++index) {
		ImplGenesisMade const made = genesis.made[index];
		csim::PersonId const a = genesis.people[made.a].person;
		csim::PersonId const b = genesis.people[made.b].person;
		std::optional<csim::Bond> const bond = csim::bond_find(a, b, made.kind);
		if (!bond) { continue; }
		if (bond->kind == csim::BondKind::Parent) {
			impl_genesis_lore(genesis, csim::LoreKind::Parent, { a, b, none });
			continue;
		}
		if (bond->kind == csim::BondKind::Sibling) {
			impl_genesis_lore(
				genesis,
				csim::LoreKind::Siblings,
				{ a, b, none }
			);
			continue;
		}
		if (bond->kind != csim::BondKind::Romance) { continue; }

		// -- some years before it all
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-history-couple"),
			index
		);
		auto const span = static_cast<u32>(
			skImplHistoryCoupleYearsMax * csim::skLoreDaysPerYear
		);
		auto const before = static_cast<i64>(stream.nextU32Range(0u, span));
		csim::lore_clock_offset_set(-days - before);
		csim::lore_record(
			csim::LoreRecordInfo {
				.kind = csim::LoreKind::Courted,
				.actors = { a, b, none },
				.stage = bond->stage,
				.timestamp = genesis.info.timestamp,
			}
		);
	}
	csim::lore_clock_offset_set(0);
}

// plays out years of people running into each other, week by week, then
//   puts all of it long in the past
// days of history to play out
static
auto impl_history_days(ImplGenesis const & genesis) -> u64
{
	return (
		static_cast<u64>(genesis.info.historyYears)
		* static_cast<u64>(csim::skLoreDaysPerYear)
	);
}

// sets the lore's clock back to when history starts
static
auto impl_history_begin(ImplGenesis const & genesis) -> void
{
	csim::lore_clock_offset_set(-static_cast<i64>(impl_history_days(genesis)));
}

// has a person run into a few people over the week starting on the day
static
auto impl_history_person_week(
	ImplGenesis & genesis,
	u64 const day,
	u32 const person
) -> void
{
	entt::registry & registry = genesis.info.registry;
	csim::CalendarTimestamp const start = (
		genesis.info.timestamp + csim::calendar_days(day)
	);
	csim::SampleStream stream = impl_genesis_stream(
		genesis,
		csim::hash_tag("social-history-week"),
		csim::hash_u64_combine(day, person)
	);
	ImplGenesisPerson const & self = genesis.people[person];
	u32 const count = (
		skImplHistoryEncounters
		+ self.personality.sociability / skImplHistorySociable
	);
	for (u32 encounter = 0u; encounter < count; ++encounter) {
		entt::entity const other = (
			impl_history_encounter_pick(genesis, person, stream)
		);
		if (other == entt::null || other == self.entity) { continue; }
		csim::CalendarTimestamp const now = (
			start + csim::CalendarDuration { encounter + 1u }
		);
		u32 const friction = csim::character_personality_friction(
			self.personality,
			csim::character_personality_base(registry, other)
		);
		impl_history_get_on(registry, self.entity, other, friction, stream, now);
		impl_history_get_on(registry, other, self.entity, friction, stream, now);
		impl_history_argue(registry, self.entity, other, friction, stream, now);
		impl_history_talk(genesis, self.entity, other, now);
		csim::character_friendship_update(registry, self.entity, other, now);
	}
}

// has feelings settle over a week
static
auto impl_history_week_settle(ImplGenesis const & genesis) -> void
{
	entt::registry & registry = genesis.info.registry;
	for (ImplGenesisPerson const & self : genesis.people) {
		auto & memory = (
			registry.get<csim::CharacterComponentMemory>(self.entity)
		);
		for (u64 night = 0u; night < csim::skCalendarDaysPerWeek; ++night) {
			memory.tiesMut().fade();
		}
	}
}

// puts all of it long past by the time the world begins
static
auto impl_history_end(ImplGenesis const & genesis) -> void
{
	entt::registry & registry = genesis.info.registry;
	csim::lore_clock_offset_set(0);
	csim::bonds_timestamps_cap(genesis.info.timestamp);
	for (ImplGenesisPerson const & self : genesis.people) {
		registry.get<csim::CharacterComponentMemory>(self.entity)
			.timestampsCap(genesis.info.timestamp);
		auto * const romance = (
			registry.try_get<csim::CharacterComponentRomance>(self.entity)
		);
		if (romance) { romance->forget(); }
	}
}

// gives everyone the contacts of family, friends and lovers as they stand
static
auto impl_history_contacts(ImplGenesis const & genesis) -> void
{
	entt::registry & registry = genesis.info.registry;
	std::vector<csim::Bond> const all (
		csim::bonds().begin(),
		csim::bonds().end()
	);
	for (usize index = 0u; index < all.size(); ++index) {
		entt::entity const a = csim::person_entity(all[index].a);
		entt::entity const b = csim::person_entity(all[index].b);
		bool const both = (
			a != entt::null
			&& b != entt::null
			&& registry.all_of<csim::CharacterComponentContacts>(a)
			&& registry.all_of<csim::CharacterComponentContacts>(b)
		);
		if (!both) { continue; }
		csim::SampleStream stream = impl_genesis_stream(
			genesis,
			csim::hash_tag("social-history-contacts"),
			index
		);
		if (!impl_genesis_in_touch(all[index], stream)) { continue; }
		csim::character_contacts_add(registry, a, b, genesis.info.timestamp);
	}
}

// finds everyone taking part
static
auto impl_genesis_people(ImplGenesis & genesis) -> void
{
	entt::registry & registry = genesis.info.registry;
	for (csim::Household const household : genesis.info.households) {
		auto const index = static_cast<u32>(genesis.members.size());
		std::vector<u32> & members = genesis.members.emplace_back();
		for (entt::entity const member : csim::household_members(household)) {
			csim::PersonId const person = csim::character_person(registry, member);
			bool const takes = (
				csim::person_valid(person)
				&& registry.all_of<
					csim::CharacterComponentMemory,
					csim::CharacterComponentAppearance,
					csim::CharacterComponentName
				>(member)
			);
			if (!takes) { continue; }
			u32 const age = (
				registry.get<csim::CharacterComponentAppearance>(member)
				.value.traits.get(csim::CharacterTrait::Age)
			);
			members.emplace_back(static_cast<u32>(genesis.people.size()));
			genesis.people.emplace_back(
				ImplGenesisPerson {
					.entity = member,
					.person = person,
					.sex = csim::person_sex(person),
					.age = age == 0u ? 3 : static_cast<i32>(age),
					.personality = (
						csim::character_personality_base(registry, member)
					),
					.household = index,
				}
			);
		}
	}
	genesis.links.resize(genesis.people.size());
}

// -----------------------------------------------------------------------------
// -- social genesis
// -----------------------------------------------------------------------------

enum struct ImplGenesisPhase : u8 {
	Start,
	History,
	Finish,
	Done,
};

struct csim::SocialGenesisRun {
	ImplGenesis genesis;
	ImplGenesisPhase phase { ImplGenesisPhase::Start };
	// the week being played out, by its first day, and who is next in it
	u64 day { 0u };
	u32 person { 0u };
};

auto csim::social_genesis(SocialGenesisInfo const & genesisInfo) -> void
{
	SocialGenesisRun * const run = social_genesis_begin(genesisInfo);
	while (!social_genesis_step(*run, 1000.0)) {}
	social_genesis_end(run);
}

auto csim::social_genesis_begin(
	SocialGenesisInfo const & genesisInfo
) -> SocialGenesisRun *
{
	return new SocialGenesisRun {
		.genesis = ImplGenesis {
			.info = genesisInfo,
			.people = {},
			.members = {},
			.links = {},
			.made = {},
		},
	};
}

auto csim::social_genesis_step(
	SocialGenesisRun & run,
	f64 const milliseconds
) -> bool
{
	ImplGenesis & genesis = run.genesis;
	switch (run.phase) {
		// -- families at home, or who they are to each other, made up
		case ImplGenesisPhase::Start:
			impl_genesis_people(genesis);
			impl_genesis_households(genesis);
			if (genesis.info.historyYears == 0u) {
				impl_genesis_friends(genesis);
				impl_genesis_exes(genesis);
				impl_genesis_seeing(genesis);
				impl_genesis_affairs(genesis);
				impl_genesis_feelings_apply(genesis);
				impl_genesis_beliefs(genesis);
				impl_genesis_contacts(genesis);
				impl_genesis_chronicle(genesis);
				run.phase = ImplGenesisPhase::Done;
				return true;
			}
			impl_genesis_feelings_apply(genesis);
			impl_genesis_beliefs(genesis);
			impl_history_founding(genesis);
			impl_history_begin(genesis);
			run.phase = ImplGenesisPhase::History;
			return false;

		// -- years played out, a person's week at a time, until out of time
		case ImplGenesisPhase::History: {
			auto const start = std::chrono::steady_clock::now();
			std::chrono::duration<f64, std::milli> const budget { milliseconds };
			u64 const days = impl_history_days(genesis);
			auto const count = static_cast<u32>(genesis.people.size());
			while (run.day < days) {
				if (run.person < count) {
					impl_history_person_week(genesis, run.day, run.person);
					run.person += 1u;
				} else {
					impl_history_week_settle(genesis);
					run.day += skCalendarDaysPerWeek;
					run.person = 0u;
				}
				if (std::chrono::steady_clock::now() - start >= budget) {
					return false;
				}
			}
			run.phase = ImplGenesisPhase::Finish;
			return false;
		}

		// -- all of it long past, and contacts as they stand
		case ImplGenesisPhase::Finish:
			impl_history_end(genesis);
			impl_history_contacts(genesis);
			run.phase = ImplGenesisPhase::Done;
			return true;

		case ImplGenesisPhase::Done:
			return true;
	}
	return true;
}

auto csim::social_genesis_progress(SocialGenesisRun const & run) -> f32
{
	switch (run.phase) {
		case ImplGenesisPhase::Start: return 0.0f;
		case ImplGenesisPhase::Finish:
		case ImplGenesisPhase::Done:
			return 1.0f;
		case ImplGenesisPhase::History: break;
	}
	u64 const days = impl_history_days(run.genesis);
	if (days == 0u) { return 1.0f; }
	f64 const people = static_cast<f64>(run.genesis.people.size()) + 1.0;
	f64 const week = (
		static_cast<f64>(run.person) / people
		* static_cast<f64>(skCalendarDaysPerWeek)
	);
	return static_cast<f32>(
		std::min((static_cast<f64>(run.day) + week) / static_cast<f64>(days), 1.0)
	);
}

auto csim::social_genesis_end(SocialGenesisRun * const run) -> void
{
	// -- stopped part way, the lore's clock is put back
	if (run->phase == ImplGenesisPhase::History) { lore_clock_offset_set(0); }
	delete run;
}
