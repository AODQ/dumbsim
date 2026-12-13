#pragma once

#include <api/calendar.hpp>
#include <api/character-name.hpp>

#include <srat/core-types.hpp>

#include <compare>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- records interface
// -----------------------------------------------------------------------------
// the town's records, kept at city hall. Anyone who needs them, such as the
//   police, asks on city hall's records line and waits for an answer; only a
//   city admin at work there can look anything up, through a CityAdmin the
//   world hands to city hall's logic and nobody else

// -----------------------------------------------------------------------------
// -- places and people
// -----------------------------------------------------------------------------

namespace csim::api
{
	// somewhere in town, such as a house, a store or the station
	struct Place {
		u64 id;

		auto operator<=>(Place const &) const = default;
	};

	// a part of a place, such as one floor of desks in an office
	struct Area {
		u64 id;

		auto operator<=>(Area const &) const = default;
	};

	// the number on someone's id: the same person always has the same one,
	//   and it can only be had from an id they show, an arrest, caller id or
	//   the town's records
	struct IdNumber {
		u32 value;

		auto operator<=>(IdNumber const &) const = default;
	};

	// an entry in the town's records
	struct Record {
		IdNumber id;
		CharacterName name;
		std::optional<Place> home {};
		// where they work, and the part of it they work in
		std::optional<Place> workplace {};
		std::optional<Area> workArea {};
	};
}

// -----------------------------------------------------------------------------
// -- records line
// -----------------------------------------------------------------------------

namespace csim::api
{
	enum struct RecordsQueryKind : u8 {
		// whoever has the name
		Person,
		// everyone living at a home
		Residents,
		// everyone working at a workplace
		Staff,
	};

	struct RecordsQuery {
		RecordsQueryKind kind;
		// for a person
		std::optional<CharacterName> name {};
		// for residents and staff
		std::optional<Place> place {};
	};

	// a question waiting on the records line
	struct RecordsRequest {
		u32 ticket;
		RecordsQuery query;
		CalendarTimestamp asked;
	};

	// what city hall answered, nobody when nothing is on file
	struct RecordsAnswer {
		u32 ticket;
		RecordsQuery query;
		std::vector<Record> records;
	};
}

// -----------------------------------------------------------------------------
// -- city admin
// -----------------------------------------------------------------------------

namespace csim::api
{
	// a city admin at work at city hall, the only way into the records
	class CityAdmin {
	public:
		virtual ~CityAdmin() = default;

		[[nodiscard]] virtual auto id() const -> IdNumber = 0;

		[[nodiscard]] virtual auto now() const -> CalendarTimestamp = 0;

		// questions on the records line nobody answered yet, oldest first
		[[nodiscard]]
		virtual auto requests() const -> std::vector<RecordsRequest> = 0;

		// what the records hold for the question
		[[nodiscard]]
		virtual auto lookUp(RecordsQuery const & query) const
			-> std::vector<Record> = 0;

		// writes the answer back on the records line
		virtual auto answer(RecordsAnswer const & answer) -> void = 0;
	};
}
