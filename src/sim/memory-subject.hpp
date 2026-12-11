#pragma once

#include <sim/faith.hpp>
#include <sim/match.hpp>
#include <sim/memory-persona.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

// -----------------------------------------------------------------------------
// -- memory subject
// -----------------------------------------------------------------------------
// anything there can be feelings about

namespace csim
{
	enum struct MemorySubjectKind : u8 {
		Person,
		// -- the same to everyone
		Place,
		Faith,
		Team,
	};

	struct MemorySubject {
		MemorySubjectKind kind;
		// only for people
		MemoryPersona persona;
		// for anything else, such as the id of a place
		u64 id;

		// nobody
		constexpr MemorySubject()
			: MemorySubject(skMemoryPersonaSentinel)
		{
		}

		constexpr MemorySubject(MemoryPersona const person)
			: kind(MemorySubjectKind::Person)
			, persona(person)
			, id(0u)
		{
		}

		constexpr MemorySubject(WorldSite const site)
			: kind(MemorySubjectKind::Place)
			, persona(skMemoryPersonaSentinel)
			, id(site.id)
		{
		}

		constexpr MemorySubject(Faith const faith)
			: kind(MemorySubjectKind::Faith)
			, persona(skMemoryPersonaSentinel)
			, id(static_cast<u64>(faith))
		{
		}

		constexpr MemorySubject(Team const team)
			: kind(MemorySubjectKind::Team)
			, persona(skMemoryPersonaSentinel)
			, id(team.id)
		{
		}

		auto operator<=>(MemorySubject const &) const = default;
	};
}
