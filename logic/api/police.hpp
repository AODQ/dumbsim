#pragma once

#include <api/calendar.hpp>
#include <api/character-name.hpp>
#include <api/character-traits.hpp>
#include <api/memory-action.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <compare>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// -----------------------------------------------------------------------------
// -- police interface
// -----------------------------------------------------------------------------
// everything the police may know and do. The simulation implements the two
//   abstract classes below and hands them to police logic each tick; logic
//   never sees anything else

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

	enum struct PlaceKind : u8 {
		Home,
		Workplace,
		Store,
		Meeting,
		Other,
	};

	// the number on someone's id: the same person always has the same one,
	//   and it can only be had from an id they show, an arrest, caller id or
	//   the town's records
	struct IdNumber {
		u32 value;

		auto operator<=>(IdNumber const &) const = default;
	};

	// how someone comes across to anyone watching
	enum struct Demeanour : u8 {
		Calm,
		Following,
		Staring,
		Sneaking,
		Fleeing,
	};

	// someone the officer can see right now, only good for this tick
	struct Seen {
		u32 slot;
		// what the officer made out of their looks so far
		CharacterTraits looks;
		Demeanour demeanour;
		// in tiles, on the same floor
		u32 distance;
		// in the place the officer is looking into, rather than about it
		bool inside;
	};

	// how a witness describes someone
	struct Description {
		std::optional<CharacterName> name;
		CharacterTraits looks;
	};

	// an entry in the town's records
	struct Record {
		IdNumber id;
		CharacterName name;
		std::optional<Place> home;
	};

	// someone an officer knows by name and face
	struct Acquaintance {
		CharacterName name;
		CharacterTraits looks;
	};
}

// -----------------------------------------------------------------------------
// -- answers
// -----------------------------------------------------------------------------

namespace csim::api
{
	enum struct Answered : u8 {
		Told,
		// doesn't know, or saw nothing
		Ignorant,
		// won't say
		Refused,
		// couldn't be asked: gone, asleep in the street, too far
		Unable,
	};

	struct IdAnswer {
		Answered answered;
		// only when shown
		std::optional<Record> record;
		// everything about their looks, up close
		CharacterTraits looks;
	};

	struct SightingAnswer {
		Answered answered;
		Description who;
		// in the place, rather than about it
		bool inside;
		CalendarTimestamp at;
		// how sure they are, out of 100
		u8 confidence;
	};

	struct WhereaboutsAnswer {
		Answered answered;
		std::optional<Place> place;
		CalendarTimestamp at;
	};
}

// -----------------------------------------------------------------------------
// -- the station
// -----------------------------------------------------------------------------

namespace csim::api
{
	// one call to the tip line
	struct TipReport {
		// stands for this call when filing it, see Station::file
		u32 ticket;
		enum struct Kind : u8 {
			// seen happening right now
			Live,
			// found out about afterwards
			Past,
			// naming who the caller thinks did it
			Accusation,
		} kind;
		// from caller id, unless the caller won't give a name
		std::optional<Record> caller;
		MemoryAction action;
		Place place;
		CalendarTimestamp at;
		// who did it, if the caller says
		std::optional<Description> suspect;
		// the caller lives there
		bool victim;
		u8 confidence;
	};

	struct OfficerStatus {
		IdNumber id;
		CharacterName name;
		u32 pair;
		bool desk;
		bool onShift;
		bool atStation;
	};

	class Station {
	public:
		virtual ~Station() = default;

		[[nodiscard]] virtual auto now() const -> CalendarTimestamp = 0;

		[[nodiscard]]
		virtual auto placeName(Place const place) const -> std::string_view = 0;

		[[nodiscard]]
		virtual auto placeKind(Place const place) const -> PlaceKind = 0;

		// calls that came in since the last tick
		[[nodiscard]] virtual auto tipLine() -> std::vector<TipReport> = 0;

		[[nodiscard]]
		virtual auto officers() const -> srat::slice<OfficerStatus const> = 0;

		// -- the town's records
		[[nodiscard]]
		virtual auto residents(Place const home) const -> std::vector<Record> = 0;

		[[nodiscard]]
		virtual auto staff(Place const workplace) const
			-> std::vector<Record> = 0;

		[[nodiscard]]
		virtual auto recordsByName(CharacterName const name) const
			-> std::optional<Record> = 0;

		// -- requests, carried out by the world after this tick's logic
		// notes which case the call went into, so the world can keep its own
		//   debug account of what each case is really about
		virtual auto file(u32 const ticket, u32 const caseId) -> void = 0;

		// holds the person in the cell for so long, or until let go
		virtual auto sentence(
			IdNumber const id,
			u32 const caseId,
			std::optional<CalendarDuration> const length
		) -> void = 0;

		// lets go of anyone held only for the case
		virtual auto release(u32 const caseId) -> void = 0;
	};
}

// -----------------------------------------------------------------------------
// -- an officer
// -----------------------------------------------------------------------------

namespace csim::api
{
	class Officer {
	public:
		virtual ~Officer() = default;

		[[nodiscard]] virtual auto id() const -> IdNumber = 0;

		[[nodiscard]] virtual auto now() const -> CalendarTimestamp = 0;

		[[nodiscard]] virtual auto onShift() const -> bool = 0;

		// where it is, if anywhere in particular
		[[nodiscard]] virtual auto here() const -> std::optional<Place> = 0;

		[[nodiscard]] virtual auto atStation() const -> bool = 0;

		// everyone in sight, looking into the place it stands at or by
		[[nodiscard]] virtual auto seen() const -> srat::slice<Seen const> = 0;

		// people the officer knows by name and face who look like that
		[[nodiscard]]
		virtual auto acquaintances(CharacterTraits const & looks) const
			-> std::vector<Acquaintance> = 0;

		// -- talking, which happens straight away or not at all
		// whoever answers the door of the place it stands at, woken if asleep
		virtual auto knock() -> std::vector<Seen> = 0;

		virtual auto askId(Seen const & who) -> IdAnswer = 0;

		// what they saw at the place around the time
		virtual auto askWhatSeen(
			Seen const & who,
			Place const place,
			CalendarTimestamp const at
		) -> SightingAnswer = 0;

		// where they were at the time, or where the one named was
		virtual auto askWhereabouts(
			Seen const & who,
			std::optional<CharacterName> const about,
			CalendarTimestamp const at
		) -> WhereaboutsAnswer = 0;

		// -- requests, carried out by the world after this tick's logic
		virtual auto goTo(Place const place) -> void = 0;

		virtual auto goToStation() -> void = 0;

		// holds whoever it is until the case is decided, if still in sight,
		//   and returns who they are, as anyone arrested has to show their id
		virtual auto arrest(
			Seen const & who,
			u32 const caseId
		) -> std::optional<Record> = 0;

		// says something on the case over the pair's radio
		virtual auto radio(u32 const caseId, std::string text) -> void = 0;
	};
}
