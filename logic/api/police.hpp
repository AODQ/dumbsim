#pragma once

#include <api/calendar.hpp>
#include <api/character-name.hpp>
#include <api/character-traits.hpp>
#include <api/memory-action.hpp>
#include <api/records.hpp>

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
	enum struct PlaceKind : u8 {
		Home,
		Workplace,
		Store,
		Meeting,
		Other,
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
		// on their way somewhere, rather than staying put
		bool moving { false };
	};

	// how a witness describes someone they saw: what they made out of their
	//   looks, which they are sure of, apart from who they think it was,
	//   which may be a guess
	struct Description {
		CharacterTraits looks;
		// how sure they are of the looks, out of 100
		u8 looksConfidence;
		std::optional<CharacterName> suspected {};
		// how sure they are of who it was, out of 100
		u8 suspectedConfidence { 0u };
		// they made out the face, rather than going by the rest
		bool faceSeen { false };
	};

	// someone an officer knows by name and face
	struct Acquaintance {
		CharacterName name;
		CharacterTraits looks;
	};

	// how someone is tied to the one asked about
	enum struct Relation : u8 {
		Family,
		Partner,
		Friend,
		Colleague,
	};

	// someone the one asked about knows, as far as whoever was asked knows
	struct Relative {
		CharacterName name;
		Relation relation;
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
	};

	// what someone knows of another's looks
	struct DescribeAnswer {
		Answered answered;
		CharacterTraits looks;
		// how well they know them, out of 100
		u8 confidence;
	};

	// who someone knows the one asked about to be close to
	struct RelativesAnswer {
		Answered answered;
		std::vector<Relative> relatives;
	};

	struct LooksLikeAnswer {
		Answered answered;
		// people the one asked knows by name whose looks fit, best first, at
		//   most 3
		std::vector<Acquaintance> people;
	};

	// what someone remembers of whoever they saw who fit a description
	struct SeenLikeAnswer {
		Answered answered;
		// as best they can describe them, which may be more than was asked
		//   about; nothing when they saw nobody like that
		CharacterTraits looks;
		// how sure they are of the looks, out of 100
		u8 confidence;
		// who they took them for, if they knew them
		std::optional<CharacterName> name;
		CalendarTimestamp at;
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

		// how many people live in town, as anyone at the station would know
		[[nodiscard]] virtual auto population() const -> u32 = 0;

		// the homes nearest the place, nearest first, a few at most
		[[nodiscard]]
		virtual auto neighbours(Place const place) const
			-> std::vector<Place> = 0;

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

		// returns true if it stands in the area, such as a floor of desks
		[[nodiscard]] virtual auto inArea(Area const area) const -> bool = 0;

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

		// what the one named looks like
		virtual auto askDescribe(
			Seen const & who,
			CharacterName const about
		) -> DescribeAnswer = 0;

		// who the one named is close to: family, partner, friends, colleagues
		virtual auto askRelatives(
			Seen const & who,
			CharacterName const about
		) -> RelativesAnswer = 0;

		// who they know that looks like that, a question anyone may ask
		virtual auto askWhoLooksLike(
			Seen const & who,
			CharacterTraits const & looks
		) -> LooksLikeAnswer = 0;

		// whether they saw someone who looks like that at the place around
		//   the time, a question anyone may ask
		virtual auto askSawSomeoneLike(
			Seen const & who,
			CharacterTraits const & looks,
			Place const place,
			CalendarTimestamp const at
		) -> SeenLikeAnswer = 0;

		// -- the town's records, asked for on city hall's records line and
		//   answered when someone there gets to it
		// returns the ticket the answer will carry
		virtual auto recordsAsk(RecordsQuery const & query) -> u32 = 0;

		// answers to what this officer or its partner asked, not taken yet
		[[nodiscard]]
		virtual auto recordsAnswers() -> std::vector<RecordsAnswer> = 0;

		// -- requests, carried out by the world after this tick's logic
		virtual auto goTo(Place const place) -> void = 0;

		// to an area of a place, such as someone's floor at work
		virtual auto goToArea(Area const area) -> void = 0;

		// walks up to someone in sight, close enough to talk to, for a
		//   little while: asked again for as long as it takes
		virtual auto approach(Seen const & who) -> void = 0;

		// turns around for a little while, to see all about it
		virtual auto lookAround() -> void = 0;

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
