#pragma once

#include <sim/calendar.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-name.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- memory persona
// -----------------------------------------------------------------------------
// a person as someone knows them, which may be wrong

namespace csim
{
	// handle into a persona table, only meaningful together with it
	struct MemoryPersona {
		u32 index;
		u32 generation;

		auto operator<=>(MemoryPersona const &) const = default;
	};

	// the owner of the table itself
	static constexpr MemoryPersona skMemoryPersonaSelf {
		.index = UINT32_MAX - 1u,
		.generation = 0u,
	};

	static constexpr MemoryPersona skMemoryPersonaSentinel {
		.index = UINT32_MAX,
		.generation = 0u,
	};

	// which of the things nobody shares an observation caught
	enum struct MemoryPersonaCue : u8 {
		Face = 1u << 0u,
		Voice = 1u << 1u,
		Name = 1u << 2u,
	};

	// familiarity of someone talked with every day for a few days
	static constexpr u16 skMemoryPersonaFamiliarityFull = 2000u;

	// returns familiarity as a share of full, from 0 to 100
	[[nodiscard]]
	auto memory_persona_familiarity_percent(u16 const familiarity) -> u32;

	struct MemoryPersonaData {
		// as last observed
		CharacterAppearance appearance;
		// MemoryPersonaCue bits ever observed
		u8 cues;
		std::optional<CharacterName> name;
		// who this is believed to be, may be wrong
		entt::entity believed;
		// grows with time spent around them, fades while asleep
		u16 familiarity;
		CalendarTimestamp lastSeen;
		// made an impression by the way they are already
		bool sizedUp = false;

		// returns true if there is nothing to know them by for certain
		[[nodiscard]]
		auto anonymous() const -> bool { return cues == 0u && !name; }
	};

	// one sighting or hearing of a person
	struct MemoryPersonaObservation {
		entt::entity entity;
		// only with the traits that were made out
		CharacterAppearance appearance;
		// MemoryPersonaCue bits
		u8 cues;
		// set when the name was heard
		std::optional<CharacterName> name;
	};

	// two personas found to be the same person
	struct MemoryPersonaMerge {
		MemoryPersona into;
		// no longer valid
		MemoryPersona from;
	};

	struct MemoryPersonaTable {
		// returns who someone seen from too far to be sure could be, the most
		//   familiar of those who look like it, if any
		[[nodiscard]]
		auto guess(
			MemoryPersonaObservation const & observation
		) const -> std::optional<MemoryPersona>;

		// makes both the same person
		auto merge(
			MemoryPersona const into,
			MemoryPersona const from
		) -> void;

		// returns personas merged since the last time
		[[nodiscard]]
		auto mergesTake() -> std::vector<MemoryPersonaMerge>;

		// returns the persona the observation matches, creating one for a
		//   stranger, and refreshes what is known about them
		// anyone else who turns out to be the same person is merged into it
		auto recognise(
			MemoryPersonaObservation const & observation,
			CalendarTimestamp const now
		) -> MemoryPersona;

		// returns the best known person of the name, adding someone never met
		//   when there is none
		auto introduce(
			CharacterName const name,
			CalendarTimestamp const now
		) -> MemoryPersona;

		// returns true if anyone's face is known to be that one
		[[nodiscard]]
		auto faceKnown(u16 const face) const -> bool;

		// returns the best known person of the name, if any
		[[nodiscard]]
		auto named(
			CharacterName const name
		) const -> std::optional<MemoryPersona>;

		// returns the persona believed to be the entity, if any
		[[nodiscard]]
		auto believedPersona(
			entt::entity const entity
		) const -> std::optional<MemoryPersona>;

		[[nodiscard]]
		auto valid(MemoryPersona const persona) const -> bool;

		[[nodiscard]]
		auto data(MemoryPersona const persona) const -> MemoryPersonaData const &;

		[[nodiscard]]
		auto dataMut(MemoryPersona const persona) -> MemoryPersonaData &;

		auto forget(MemoryPersona const persona) -> void;

		// every live persona, in no particular order
		[[nodiscard]]
		auto personas() const -> std::vector<MemoryPersona>;

	private:
		auto implMergeSame(
			MemoryPersona const into,
			MemoryPersonaObservation const & observation
		) -> void;

		auto implAdd(MemoryPersonaData const & data) -> MemoryPersona;

		std::vector<MemoryPersonaData> implData;
		// odd while alive, as in srat's handle pool
		std::vector<u32> implGenerations;
		std::vector<u32> implFree;
		std::vector<MemoryPersonaMerge> implMerges;
	};
}
