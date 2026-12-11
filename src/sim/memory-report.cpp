#include <sim/memory-report.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// most time between two accounts of the same thing
static constexpr csim::CalendarDuration skImplMemoryClaimTimeMax = (
	csim::calendar_hours(2u)
);

// traits it takes to describe someone
static constexpr u32 skImplMemoryLooksLeast = 3u;

// returns the only person who looks as described, other than those excluded,
//   or skMemoryPersonaSentinel when several do or nobody does
static
auto impl_memory_looks_find(
	csim::MemoryPersonaTable const & personas,
	csim::CharacterTraits const & looks,
	std::vector<csim::MemoryPersona> const & excluded
) -> csim::MemoryPersona
{
	csim::MemoryPersona only = csim::skMemoryPersonaSentinel;
	for (csim::MemoryPersona const persona : personas.personas()) {
		// -- check if they fit
		csim::MemoryPersonaData const & data = personas.data(persona);
		csim::CharacterTraits const & traits = data.appearance.traits;
		if (traits.shared(looks) < skImplMemoryLooksLeast) { continue; }
		if (!traits.agrees(looks)) { continue; }
		if (std::ranges::contains(excluded, persona)) { continue; }

		// -- could be anyone if more than one does
		if (only != csim::skMemoryPersonaSentinel) {
			return csim::skMemoryPersonaSentinel;
		}
		only = persona;
	}
	return only;
}

// -----------------------------------------------------------------------------
// -- memory report
// -----------------------------------------------------------------------------

// returns how the believer would describe the persona
static
auto impl_memory_report_actor(
	csim::MemoryPersonaTable const & personas,
	csim::MemoryPersona const persona
) -> csim::MemoryReportActor
{
	// -- the teller, or nobody in particular
	csim::MemoryReportActor actor {
		.kind = csim::MemoryReportActorKind::Unknown,
		.name = {},
		.looks = {},
	};
	if (persona == csim::skMemoryPersonaSelf) {
		actor.kind = csim::MemoryReportActorKind::Teller;
		return actor;
	}
	if (!personas.valid(persona)) { return actor; }

	// -- by name if known, else by looks
	csim::MemoryPersonaData const & data = personas.data(persona);
	if (data.name) {
		actor.kind = csim::MemoryReportActorKind::Named;
		actor.name = *data.name;
		return actor;
	}
	if (data.appearance.traits.count() >= skImplMemoryLooksLeast) {
		actor.kind = csim::MemoryReportActorKind::Looks;
		actor.looks = data.appearance.traits;
	}
	return actor;
}

auto csim::memory_report_create(
	MemoryReportCreateInfo const & createInfo
) -> MemoryReport
{
	MemoryClaim const & claim = createInfo.claim;
	std::array<MemoryReportActor, skMemoryEventActorsMax> actors {};
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		actors[actor] = (
			impl_memory_report_actor(
				createInfo.personas,
				claim.actors[actor]
			)
		);
	}
	return MemoryReport {
		.action = claim.action,
		.actorCount = claim.actorCount,
		.actors = actors,
		.site = claim.site,
		.timestamp = claim.timestamp,
		.confidence = createInfo.confidence,
		.event = createInfo.event,
	};
}

auto csim::memory_report_understand(
	MemoryReportUnderstandInfo const & understandInfo
) -> MemoryClaim
{
	MemoryReport const & report = understandInfo.report;
	MemoryPersonaTable & personas = understandInfo.personas;
	std::array<MemoryPersona, skMemoryEventActorsMax> actors {};
	actors.fill(skMemoryPersonaSentinel);

	// -- the teller and anyone named
	std::vector<MemoryPersona> certain { understandInfo.teller };
	for (u32 index = 0u; index < report.actorCount; ++index) {
		MemoryReportActor const & actor = report.actors[index];
		if (actor.kind == MemoryReportActorKind::Teller) {
			actors[index] = understandInfo.teller;
		}
		if (actor.kind == MemoryReportActorKind::Named) {
			bool const self = (
				understandInfo.name && *understandInfo.name == actor.name
			);
			actors[index] = (
				self
				? skMemoryPersonaSelf
				: personas.introduce(actor.name, understandInfo.timestamp)
			);
			certain.emplace_back(actors[index]);
		}
	}

	// -- anyone described, who can't be one of those
	for (u32 index = 0u; index < report.actorCount; ++index) {
		MemoryReportActor const & actor = report.actors[index];
		if (actor.kind != MemoryReportActorKind::Looks) { continue; }
		actors[index] = impl_memory_looks_find(personas, actor.looks, certain);
		certain.emplace_back(actors[index]);
	}
	return MemoryClaim {
		.action = report.action,
		.actorCount = report.actorCount,
		.actors = actors,
		.site = report.site,
		.timestamp = report.timestamp,
	};
}

// -----------------------------------------------------------------------------
// -- memory claim agreement
// -----------------------------------------------------------------------------

auto csim::memory_claim_fits(
	MemoryClaim const & a,
	MemoryClaim const & b
) -> bool
{
	// -- the same kind of thing
	if (a.action != b.action || a.actorCount != b.actorCount) { return false; }

	// -- in the same place, at about the same time
	if (a.site && b.site && a.site->id != b.site->id) { return false; }
	CalendarDuration const apart = (
		a.timestamp > b.timestamp
		? a.timestamp - b.timestamp
		: b.timestamp - a.timestamp
	);
	if (apart > skImplMemoryClaimTimeMax) { return false; }

	// -- between people who could be the same
	for (u32 actor = 0u; actor < a.actorCount; ++actor) {
		bool const unknown = (
			a.actors[actor] == skMemoryPersonaSentinel
			|| b.actors[actor] == skMemoryPersonaSentinel
		);
		if (!unknown && a.actors[actor] != b.actors[actor]) { return false; }
	}
	return true;
}

auto csim::memory_claim_complete(
	MemoryClaim & claim,
	MemoryClaim const & other
) -> void
{
	if (!claim.site) { claim.site = other.site; }
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		if (claim.actors[actor] != skMemoryPersonaSentinel) { continue; }
		claim.actors[actor] = other.actors[actor];
	}
}
