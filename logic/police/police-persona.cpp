#include <police/police.hpp>
#include <police/police-impl.hpp>

#include <algorithm>
#include <cmath>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace logic = csim::logic;

// how far an eyewitness is believed even when sure: never all the way, unlike
//   what a camera or a log would show
static constexpr f32 skImplPersonaEyewitness = 0.8f;

// how much a sighting from outside counts, against one from inside
static constexpr f32 skImplPersonaOutside = 0.6f;

// how strongly a trait has to stand out to be part of the persona, and to be
//   enough on its own to rule someone out who doesn't have it
static constexpr f32 skImplPersonaStandsOut = 0.25f;
static constexpr f32 skImplPersonaDecisive = 1.0f;

// how much of the persona someone's known looks have to cover before a clash
//   rules them out
static constexpr f32 skImplPersonaClashCoverage = 0.5f;

// how well someone has to fit, and cover, to count as fitting the persona
static constexpr f32 skImplPersonaFits = 0.8f;
static constexpr f32 skImplPersonaCovers = 0.6f;

// how many people backing up where someone says they were rules them out
static constexpr u32 skImplPersonaCorroborated = 2u;

// how many people the town is taken to hold, when guessing how many of them
//   would fit a persona, until the station says
static constexpr u32 skImplPersonaTownGuess = 400u;

// the kinds of statement that describe who was seen
static
auto impl_persona_sighting(logic::PoliceStatementKind const kind) -> bool
{
	return (
		kind == logic::PoliceStatementKind::ReportLive
		|| kind == logic::PoliceStatementKind::Report
		|| kind == logic::PoliceStatementKind::SeenInside
		|| kind == logic::PoliceStatementKind::SeenNear
	);
}

// -----------------------------------------------------------------------------
// -- persona
// -----------------------------------------------------------------------------

auto logic::PolicePersona::value(CharacterTrait const trait) const -> u32
{
	srat::array<f32, 8> const & values = votes[static_cast<u32>(trait)];
	u32 best = 0u;
	for (u32 value = 1u; value < 8u; ++value) {
		if (values[value] > values[best]) { best = value; }
	}
	return values[best] > 0.0f ? best : 0u;
}

auto logic::PolicePersona::strength(CharacterTrait const trait) const -> f32
{
	srat::array<f32, 8> const & values = votes[static_cast<u32>(trait)];
	u32 const best = value(trait);
	if (best == 0u) { return 0.0f; }
	f32 others = 0.0f;
	for (u32 value = 1u; value < 8u; ++value) {
		if (value != best) { others += values[value]; }
	}
	return std::max(values[best] - others, 0.0f);
}

auto logic::PolicePersona::looks() const -> CharacterTraits
{
	CharacterTraits traits {};
	for (u32 index = 0u; index < skCharacterTraitCount; ++index) {
		auto const trait = static_cast<CharacterTrait>(index);
		if (strength(trait) >= skImplPersonaStandsOut) {
			traits.set(trait, value(trait));
		}
	}
	return traits;
}

auto logic::police_persona_fit(
	PolicePersona const & persona,
	CharacterTraits const & looks
) -> PolicePersonaFit
{
	f32 total = 0.0f;
	f32 covered = 0.0f;
	f32 agree = 0.0f;
	f32 disagree = 0.0f;
	bool decisive = false;
	for (u32 index = 0u; index < skCharacterTraitCount; ++index) {
		auto const trait = static_cast<CharacterTrait>(index);
		f32 const strength = persona.strength(trait);
		if (strength < skImplPersonaStandsOut) { continue; }
		total += strength;
		u32 const value = looks.get(trait);
		if (value == 0u) { continue; }
		covered += strength;
		if (value == persona.value(trait)) {
			agree += strength;
		} else {
			disagree += strength;
			decisive = decisive || strength >= skImplPersonaDecisive;
		}
	}
	if (total <= 0.0f || covered <= 0.0f) {
		return PolicePersonaFit { .fit = 0u, .coverage = 0u, .clashes = false };
	}
	f32 const fit = std::clamp((agree - disagree) / covered, 0.0f, 1.0f);
	f32 const coverage = covered / total;
	return PolicePersonaFit {
		.fit = static_cast<u8>(std::lround(fit * 100.0f)),
		.coverage = static_cast<u8>(std::lround(coverage * 100.0f)),
		.clashes = (
			decisive
			|| (coverage >= skImplPersonaClashCoverage && disagree > agree)
		),
	};
}

auto logic::police_case_persona_person(PoliceCase & policeCase) -> u32
{
	if (policeCase.personaPerson != skPoliceNone) {
		return policeCase.personaPerson;
	}
	std::vector<PolicePerson> & people = impl_police().people;
	people.emplace_back(
		PolicePerson {
			.name = std::nullopt,
			.looks = {},
			.noted = policeCase.reported,
			.persona = true,
		}
	);
	policeCase.personaPerson = static_cast<u32>(people.size() - 1u);
	return policeCase.personaPerson;
}

auto logic::police_case_candidate(
	PoliceCase const & policeCase,
	u32 const person
) -> PoliceCandidate const *
{
	u32 const resolved = police_person_resolve(person);
	auto const it = std::ranges::find(
		policeCase.candidates,
		resolved,
		&PoliceCandidate::person
	);
	return it == policeCase.candidates.end() ? nullptr : &*it;
}

// -----------------------------------------------------------------------------
// -- candidates
// -----------------------------------------------------------------------------

// returns the persona the case's sightings add up to
static
auto impl_persona_build(logic::PoliceCase const & policeCase)
	-> logic::PolicePersona
{
	logic::PolicePersona persona {};
	for (logic::PoliceStatement const & statement : policeCase.statements) {
		if (!impl_persona_sighting(statement.kind)) { continue; }
		if (statement.looks.count() == 0u) { continue; }
		bool const inside = (
			statement.kind != logic::PoliceStatementKind::SeenNear
		);
		f32 const weight = (
			static_cast<f32>(statement.credibility) / 100.0f
			* static_cast<f32>(statement.looksConfidence) / 100.0f
			* skImplPersonaEyewitness
			* (inside ? 1.0f : skImplPersonaOutside)
		);
		for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
			auto const trait = static_cast<csim::CharacterTrait>(index);
			u32 const value = statement.looks.get(trait);
			if (value == 0u) { continue; }
			persona.votes[index][value] += weight;
		}
		persona.sightings += 1u;
	}
	return persona;
}

// returns everyone the case could be about: whoever was named, matched to
//   the description, held, or asked where they were
static
auto impl_persona_people(logic::PoliceCase const & policeCase)
	-> std::vector<u32>
{
	std::vector<u32> people {};
	auto const add = [&](u32 const person) {
		if (person == logic::skPoliceNone) { return; }
		u32 const resolved = logic::police_person_resolve(person);
		logic::PolicePerson const & data = logic::police_people()[resolved];
		bool const skip = (
			data.officer
			|| data.persona
			|| logic::impl_police_belongs_there(policeCase, resolved)
			|| std::ranges::contains(people, resolved)
		);
		if (!skip) { people.emplace_back(resolved); }
	};
	for (logic::PoliceStatement const & statement : policeCase.statements) {
		bool const about = (
			impl_persona_sighting(statement.kind)
			|| statement.kind == logic::PoliceStatementKind::Accusation
			|| statement.kind == logic::PoliceStatementKind::Arrested
			|| statement.kind == logic::PoliceStatementKind::Alibi
			|| statement.kind == logic::PoliceStatementKind::IdRefused
		);
		if (about) { add(statement.subject); }
	}
	for (logic::PoliceLink const & link : policeCase.links) {
		bool const matched = (
			link.reason == logic::PoliceLinkReason::LooksLike
			|| link.reason == logic::PoliceLinkReason::LooksMatch
		);
		if (matched && link.to.kind == logic::PoliceNodeKind::Person) {
			add(static_cast<u32>(link.to.index));
		}
	}
	return people;
}

// returns how many of everyone known fit the persona well enough, other than
//   those at home at the scene and the officers
static
auto impl_persona_fitting(
	logic::PoliceCase const & policeCase,
	logic::PolicePersona const & persona
) -> u32
{
	u32 count = 0u;
	srat::slice<logic::PolicePerson const> const people = logic::police_people();
	for (u32 index = 0u; index < people.size(); ++index) {
		logic::PolicePerson const & person = people[index];
		bool const skip = (
			person.sameAs != logic::skPoliceNone
			|| person.officer
			|| person.persona
			|| person.looks.count() == 0u
			|| logic::impl_police_belongs_there(policeCase, index)
		);
		if (skip) { continue; }
		logic::PolicePersonaFit const fit = (
			logic::police_persona_fit(persona, person.looks)
		);
		bool const fits = (
			static_cast<f32>(fit.fit) >= skImplPersonaFits * 100.0f
			&& static_cast<f32>(fit.coverage) >= skImplPersonaCovers * 100.0f
		);
		count += fits ? 1u : 0u;
	}
	return count;
}

// returns what share of the town would likely fit the persona, from how
//   common each of its traits is among everyone known
static
auto impl_persona_share(logic::PolicePersona const & persona) -> f32
{
	srat::slice<logic::PolicePerson const> const people = logic::police_people();
	f32 share = 1.0f;
	for (u32 index = 0u; index < csim::skCharacterTraitCount; ++index) {
		auto const trait = static_cast<csim::CharacterTrait>(index);
		if (persona.strength(trait) < skImplPersonaStandsOut) { continue; }
		u32 const wanted = persona.value(trait);
		u32 known = 0u;
		u32 same = 0u;
		for (logic::PolicePerson const & person : people) {
			bool const skip = (
				person.sameAs != logic::skPoliceNone
				|| person.officer
				|| person.persona
			);
			if (skip) { continue; }
			u32 const value = person.looks.get(trait);
			if (value == 0u) { continue; }
			known += 1u;
			same += value == wanted ? 1u : 0u;
		}
		// -- smoothed, so a trait nobody known has yet isn't taken as unique
		share *= (
			(static_cast<f32>(same) + 1.0f) / (static_cast<f32>(known) + 2.0f)
		);
	}
	return share;
}

// returns how many live in town
static
auto impl_persona_town() -> f32
{
	u32 const population = logic::impl_police().population;
	return static_cast<f32>(
		population == 0u ? skImplPersonaTownGuess : population
	);
}

// weighs one candidate against the persona, the names and the alibis
static
auto impl_persona_weigh(
	logic::PoliceCase const & policeCase,
	logic::PolicePersona const & persona,
	u32 const fitting,
	f32 const share,
	u32 const person
) -> logic::PoliceCandidate
{
	logic::PoliceCandidate candidate { .person = person };
	logic::PolicePerson const & data = logic::police_people()[person];
	auto const about = [&](logic::PoliceStatement const & statement) {
		return (
			statement.subject != logic::skPoliceNone
			&& logic::police_person_resolve(statement.subject) == person
		);
	};

	// -- the looks, against the persona
	logic::PolicePersonaFit const fit = (
		logic::police_persona_fit(persona, data.looks)
	);
	candidate.fit = fit.fit;
	candidate.coverage = fit.coverage;
	bool const fits = (
		static_cast<f32>(fit.fit) >= skImplPersonaFits * 100.0f
		&& static_cast<f32>(fit.coverage) >= skImplPersonaCovers * 100.0f
	);
	candidate.fitting = fits ? std::max(fitting, 1u) : fitting;

	// -- the more others who would fit as well, the less fitting says: of
	//   everyone who fits, it is any one of them
	f32 const others = std::max(
		static_cast<f32>(candidate.fitting) - 1.0f,
		share * impl_persona_town()
	);
	candidate.alike = static_cast<u32>(std::lround(others));
	// -- any trait that disagrees counts for a lot: the persona's traits are
	//   the ones the sightings agreed on
	f32 const agrees = static_cast<f32>(fit.fit) / 100.0f;
	f32 const looks = (
		agrees * agrees * agrees
		* static_cast<f32>(fit.coverage) / 100.0f
		* static_cast<f32>(std::max<u8>(data.looksConfidence, 50u)) / 100.0f
		/ (1.0f + others)
	);

	// -- who named them, and how sure they were
	f32 doubt = 1.0f;
	u32 namers = 0u;
	bool refused = false;
	for (logic::PoliceStatement const & statement : policeCase.statements) {
		if (!about(statement)) { continue; }
		bool const names = (
			impl_persona_sighting(statement.kind)
			|| statement.kind == logic::PoliceStatementKind::Accusation
		);
		if (names && statement.suspectedConfidence > 0u) {
			f32 const sure = (
				static_cast<f32>(statement.credibility) / 100.0f
				* static_cast<f32>(statement.suspectedConfidence) / 100.0f
				* skImplPersonaEyewitness
			);
			doubt *= 1.0f - sure;
			namers += 1u;
		}
		candidate.arrested = (
			candidate.arrested
			|| statement.kind == logic::PoliceStatementKind::Arrested
		);
		refused = refused || (
			statement.kind == logic::PoliceStatementKind::Refused
			&& statement.source == statement.subject
		);
	}
	f32 const named = 1.0f - doubt;
	candidate.named = static_cast<u8>(std::lround(named * 100.0f));

	// -- what others say of where they were
	for (logic::PoliceLink const & link : policeCase.links) {
		bool const them = (
			link.to.kind == logic::PoliceNodeKind::Person
			&& logic::police_person_resolve(static_cast<u32>(link.to.index))
				== person
		);
		if (!them) { continue; }
		if (link.reason == logic::PoliceLinkReason::Contradicts) {
			candidate.contradicted += 1u;
		}
		if (link.reason == logic::PoliceLinkReason::Corroborates) {
			candidate.corroborated += 1u;
		}
	}

	// -- together
	f32 match = 1.0f - (
		(1.0f - 0.85f * looks)
		* (1.0f - 0.6f * named)
		* (1.0f - (candidate.arrested ? 0.5f : 0.0f))
		* (1.0f - (refused ? 0.15f : 0.0f))
	);
	if (candidate.contradicted > 0u) {
		f32 const against = std::min(
			static_cast<f32>(candidate.contradicted) * 0.15f,
			0.3f
		);
		match += (1.0f - match) * against;
	}
	if (candidate.corroborated > 0u) { match *= 0.6f; }

	// -- or clearly not them
	std::string why {};
	if (fit.clashes) {
		candidate.ruledOut = true;
		why = "looks nothing like who was seen";
	}
	if (candidate.corroborated >= skImplPersonaCorroborated) {
		candidate.ruledOut = true;
		why = "was somewhere else, and others say so";
	}
	if (candidate.ruledOut) { match *= 0.2f; }
	candidate.match = static_cast<u8>(
		std::lround(std::clamp(match, 0.0f, 1.0f) * 100.0f)
	);

	// -- in a sentence
	std::vector<std::string> parts {};
	if (persona.sightings > 0u && fit.coverage > 0u) {
		parts.emplace_back(
			std::format(
				"fits {}% of the persona, {} sightings, {}% of it known",
				fit.fit,
				persona.sightings,
				fit.coverage
			)
		);
		if (fits) {
			parts.emplace_back(
				candidate.alike == 0u
				? std::string { "hardly anyone else would fit" }
				: std::format(
					"about {} others in town would fit too ({} known)",
					candidate.alike,
					candidate.fitting - 1u
				)
			);
		}
	} else if (persona.sightings > 0u) {
		parts.emplace_back("their looks aren't known yet");
	}
	if (namers > 0u) {
		parts.emplace_back(
			std::format(
				"named by {} {}",
				namers,
				named >= 0.5f ? "who were sure" : "who weren't sure"
			)
		);
	}
	if (candidate.arrested) { parts.emplace_back("caught running"); }
	if (refused) { parts.emplace_back("won't say where they were"); }
	if (candidate.contradicted > 0u) {
		parts.emplace_back(
			std::format("{} against their alibi", candidate.contradicted)
		);
	}
	if (candidate.corroborated > 0u) {
		parts.emplace_back(
			std::format("{} back up their alibi", candidate.corroborated)
		);
	}
	if (!why.empty()) { parts.emplace_back(std::format("ruled out: {}", why)); }
	for (usize index = 0u; index < parts.size(); ++index) {
		candidate.reason += index == 0u ? parts[index] : "; " + parts[index];
	}
	return candidate;
}

auto logic::police_case_suspects_update(PoliceCase & policeCase) -> void
{
	// -- the persona, and the person standing for it
	policeCase.persona = impl_persona_build(policeCase);
	if (policeCase.persona.sightings > 0u) {
		u32 const stand = police_case_persona_person(policeCase);
		PolicePerson & person = police_person_mut(stand);
		person.looks = policeCase.persona.looks();
		person.looksConfidence = 100u;
	}

	// -- everyone it could be, weighed
	u32 const fitting = impl_persona_fitting(policeCase, policeCase.persona);
	f32 const share = impl_persona_share(policeCase.persona);
	std::vector<PoliceCandidate> candidates {};
	for (u32 const person : impl_persona_people(policeCase)) {
		PoliceCandidate candidate = impl_persona_weigh(
			policeCase,
			policeCase.persona,
			fitting,
			share,
			person
		);
		auto const spent = std::ranges::find(
			policeCase.effort,
			person,
			&std::pair<u32, u32>::first
		);
		candidate.effort = spent == policeCase.effort.end() ? 0u : spent->second;
		candidates.emplace_back(std::move(candidate));
	}
	std::ranges::stable_sort(
		candidates,
		std::greater {},
		&PoliceCandidate::match
	);
	policeCase.candidates = std::move(candidates);

	// -- and those not ruled out, as suspects
	std::vector<PoliceSuspect> suspects {};
	for (PoliceCandidate const & candidate : policeCase.candidates) {
		if (candidate.ruledOut || candidate.match == 0u) { continue; }
		suspects.emplace_back(
			PoliceSuspect {
				.person = candidate.person,
				.score = static_cast<i32>(candidate.match),
			}
		);
	}
	policeCase.suspects = std::move(suspects);
}
