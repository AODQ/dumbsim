#pragma once

#include <sim/calendar.hpp>
#include <sim/memory-persona.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- memory whereabouts
// -----------------------------------------------------------------------------
// where someone and the people it knows were, as far as it knows

namespace csim
{
	struct MemoryStay {
		// nothing when out and about
		std::optional<WorldSite> site;
		// first and last time it was noticed
		CalendarTimestamp from;
		CalendarTimestamp to;
	};

	// someone seen somewhere firsthand
	struct MemorySpotted {
		MemoryPersona persona;
		MemoryStay stay;
	};

	// anyone seen somewhere, strangers too, as they looked: a face in the
	//   crowd that might be asked about later
	struct MemoryGlimpse {
		// skMemoryPersonaSentinel once forgotten who it was
		MemoryPersona persona;
		CharacterTraits looks;
		WorldSite site;
		CalendarTimestamp from;
		CalendarTimestamp to;
	};

	// someone said to have been somewhere
	struct MemoryAccount {
		MemoryPersona persona;
		WorldSite site;
		// when they are said to have been there
		CalendarTimestamp at;
		// who said so, the same as the persona when about themself
		MemoryPersona teller;
		CalendarTimestamp heard;
	};

	// part of a day, such as the evening
	static constexpr u32 skMemoryDayParts = 4u;

	// where someone tends to be
	struct MemoryRoutine {
		MemoryPersona persona;
		u8 weekday;
		// from 0, the night, to 3, the evening
		u8 part;
		WorldSite site;
		// days it fit
		u16 days;
		u64 lastDay;
	};

	enum struct MemorySecretKind : u8 {
		// not being home for dinner
		Dinner,
		// not being at work
		Work,
		// being at a cult meeting
		Cult,
		// breaking in somewhere
		Crime,
		// spending time with someone others can't stand
		Company,
	};

	// something not to be told the truth about
	struct MemorySecret {
		MemorySecretKind kind;
		CalendarTimestamp from;
		CalendarTimestamp to;
		// skMemoryPersonaSentinel when hidden from everyone
		MemoryPersona hiddenFrom;
	};

	// something made up, to be stuck to
	struct MemoryLie {
		std::optional<WorldSite> site;
		CalendarTimestamp at;
	};

	// wondering where someone was
	struct MemoryInquiry {
		MemoryPersona persona;
		CalendarTimestamp at;
		// asked the person itself, and how many others
		bool asked;
		u8 others;
	};

	// what people ask each other
	enum struct MemoryTopic : u8 {
		Whereabouts,
		FavoritePlace,
		FavoriteTeam,
		Faith,
		// anything about others
		Rumor,
		// anyone seen about a house
		Prowler,
		// where someone lives, and when they are out
		Address,
		Schedule,
		// how to message someone directly
		Contact,
	};

	struct MemoryAsked {
		MemoryPersona persona;
		MemoryTopic topic;
		CalendarTimestamp timestamp;
	};

	// most people whose routines someone knows
	static constexpr usize skMemoryCloseMax = 8u;

	struct MemoryWhereabouts {
		// -- where it was, and saw others

		auto recordOwn(
			std::optional<WorldSite> const site,
			CalendarTimestamp const now
		) -> void;

		[[nodiscard]]
		auto own() const -> srat::slice<MemoryStay const>;

		// returns where it was at the time, if it remembers
		[[nodiscard]]
		auto ownAt(
			CalendarTimestamp const at
		) const -> std::optional<MemoryStay>;

		auto recordSpotted(
			MemoryPersona const persona,
			WorldSite const site,
			CalendarTimestamp const now
		) -> void;

		[[nodiscard]]
		auto spotted() const -> srat::slice<MemorySpotted const>;

		// returns where it saw the person at the time, if it did
		[[nodiscard]]
		auto spottedAt(
			MemoryPersona const persona,
			CalendarTimestamp const at
		) const -> std::optional<WorldSite>;

		// anyone it sees, as they looked, merged into the last time it saw
		//   them there
		auto recordGlimpse(
			MemoryPersona const persona,
			CharacterTraits const looks,
			WorldSite const site,
			CalendarTimestamp const now
		) -> void;

		[[nodiscard]]
		auto glimpses() const -> srat::slice<MemoryGlimpse const>;

		// -- what it was told

		auto recordAccount(MemoryAccount const & account) -> void;

		// in the order they were heard
		[[nodiscard]]
		auto accounts() const -> srat::slice<MemoryAccount const>;

		// -- routines

		// always counts the person among those closest, if any
		auto pin(std::optional<MemoryPersona> const persona) -> void;

		// closest first
		[[nodiscard]]
		auto close() const -> srat::slice<MemoryPersona const>;

		[[nodiscard]]
		auto routines() const -> srat::slice<MemoryRoutine const>;

		// returns where the person tends to be at that time of day, if it knows
		[[nodiscard]]
		auto expectedAt(
			MemoryPersona const persona,
			CalendarTimestamp const at
		) const -> std::optional<WorldSite>;

		// -- secrets

		// adds to the last one when it is more of the same
		auto recordSecret(MemorySecret const & secret) -> void;

		[[nodiscard]]
		auto secrets() const -> srat::slice<MemorySecret const>;

		// returns the secret to keep from the person about the time, if any
		[[nodiscard]]
		auto secretAt(
			CalendarTimestamp const at,
			MemoryPersona const from
		) const -> std::optional<MemorySecret>;

		auto recordLie(MemoryLie const & lie) -> void;

		[[nodiscard]]
		auto lies() const -> srat::slice<MemoryLie const>;

		// returns what it already made up about the time, if anything
		[[nodiscard]]
		auto lieAt(
			CalendarTimestamp const at
		) const -> std::optional<MemoryLie>;

		// -- questions

		// wonders where the person was, unless it already does
		auto inquire(
			MemoryPersona const persona,
			CalendarTimestamp const at
		) -> void;

		[[nodiscard]]
		auto inquiries() const -> srat::slice<MemoryInquiry const>;

		// stops wondering
		auto inquiryClose(
			MemoryPersona const persona,
			CalendarTimestamp const at
		) -> void;

		// notes having asked the person about itself
		auto recordAsked(MemoryAsked const & asked) -> void;

		// notes having asked someone where somebody else was
		auto recordAskedAbout(
			MemoryPersona const about,
			CalendarTimestamp const at
		) -> void;

		// returns when it last asked the person, if it did
		[[nodiscard]]
		auto askedAt(
			MemoryPersona const persona,
			MemoryTopic const topic
		) const -> std::optional<CalendarTimestamp>;

		// -- lies seen through, until someone takes them

		auto recordCaught(MemoryPersona const liar) -> void;

		[[nodiscard]]
		auto caughtTake() -> std::vector<MemoryPersona>;

		// -- cultists overheard, until someone takes them

		auto recordCultist(MemoryPersona const cultist) -> void;

		[[nodiscard]]
		auto cultistsTake() -> std::vector<MemoryPersona>;

		// -- upkeep

		// learns routines of those closest, and forgets what is long past
		auto consolidate(
			CalendarTimestamp const now,
			std::vector<MemoryPersona> const & close
		) -> void;

		auto forget(MemoryPersona const persona) -> void;

		// makes one person the other
		auto replace(
			MemoryPersona const from,
			MemoryPersona const into
		) -> void;

	private:
		std::vector<MemoryStay> implOwn;
		std::vector<MemorySpotted> implSpotted;
		std::vector<MemoryGlimpse> implGlimpses;
		std::vector<MemoryAccount> implAccounts;
		std::vector<MemoryPersona> implClose;
		std::vector<MemoryRoutine> implRoutines;
		std::vector<MemorySecret> implSecrets;
		std::vector<MemoryLie> implLies;
		std::vector<MemoryInquiry> implInquiries;
		std::vector<MemoryAsked> implAsked;
		std::vector<MemoryPersona> implCaught;
		std::vector<MemoryPersona> implCultists;
		std::optional<MemoryPersona> implPinned;
	};

	// returns the part of the day
	[[nodiscard]]
	auto memory_day_part(CalendarTimestamp const timestamp) -> u8;
}
