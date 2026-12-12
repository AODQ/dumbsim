#pragma once

#include <sim/calendar.hpp>
#include <sim/character-personality.hpp>
#include <sim/executor.hpp>
#include <sim/memory-bond.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>
#include <sim/memory-report.hpp>
#include <sim/memory-tie.hpp>
#include <sim/memory-whereabouts.hpp>
#include <sim/schedule.hpp>
#include <sim/world-site.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- threading
// -----------------------------------------------------------------------------
// writes
//   CharacterComponentMemory, MemoryEvent
// reads
//   CharacterComponentPerception, CharacterComponentPosition,
//   CharacterComponentAppearance, CharacterComponentActivity, Conversation
// parallel per character
//   perceive, witness, consolidate

// -----------------------------------------------------------------------------
// -- memory fact
// -----------------------------------------------------------------------------
// something believed about a person, distilled from many sightings

namespace csim
{
	enum struct MemoryFactKind : u8 {
		WorksAt,
		LivesAt,
		OftenAt,
	};

	struct MemoryFact {
		MemoryPersona subject;
		MemoryFactKind kind;
		WorldSite site;
		// days of sightings it was distilled from
		u16 days;
	};
}

// -----------------------------------------------------------------------------
// -- character memory
// -----------------------------------------------------------------------------
// what a character knows about the people around it

namespace csim
{
	// days a person must be seen somewhere before it becomes a fact
	static constexpr u16 skMemoryFactDaysMin = 3u;

	// how often someone was seen at a site, counted once per day
	struct MemorySighting {
		MemoryPersona persona;
		WorldSite site;
		u16 days;
		u64 lastDay;
	};

	// someone in view, as who they were recognised as
	struct MemoryInView {
		entt::entity entity;
		MemoryPersona persona;
		// haven't made out the face yet
		bool guess = false;
		// traits made out so far
		CharacterTraits traits {};
		// ticks towards the next one, and towards the face after all of them
		u8 ticks = 0u;
		u8 faceTicks = 0u;
	};

	// distances in tiles within which clothes and faces are made out, twice as
	//   far while watching someone in particular
	static constexpr i32 skMemoryClothesRange = 6;
	static constexpr i32 skMemoryFaceRange = 2;

	// ticks it takes to make out each trait, less while talking, and finally the
	//   face that nobody shares, all half as long while watching someone
	static constexpr u8 skMemoryTraitTicks = 3u;
	static constexpr u8 skMemoryTraitTalkTicks = 2u;
	static constexpr u8 skMemoryFaceTicks = 4u;

	// returns true if someone turned that way shows their front to the viewer,
	//   within 45 degrees either way
	[[nodiscard]]
	auto memory_front_shown(
		i32v2 const facing,
		i32v2 const towardsViewer
	) -> bool;


	// talking with someone, folded in from relationships
	struct MemoryExchange {
		MemoryPersona persona;
		u32 count;
		CalendarTimestamp last;
		// conversations that day
		u32 talks { 1u };
	};

	// not being talked to
	struct MemoryRebuff {
		entt::entity by;
		CalendarTimestamp timestamp;
	};

	struct MemoryHearInfo {
		MemoryReport const & report;
		// who the character takes the teller to be
		MemoryPersona teller;
		// who it really is, only for debugging
		entt::entity tellerEntity;
		// the character's own name
		std::optional<CharacterName> name;
		CalendarTimestamp timestamp;
	};

	struct MemoryOpinionInfo {
		MemoryTieKind kind;
		i32 strength;
		// what it is about, unless it is a person
		MemorySubject about;
		// the listener's
		CharacterPersonality personality;
	};

	// something another person thinks the opposite of
	struct MemoryDisagreement {
		MemoryPersona with;
		MemorySubject about;
		CalendarTimestamp timestamp;
	};

	// something told to others
	struct MemoryTold {
		MemoryReport report;
		CalendarTimestamp timestamp;
	};

	// someone others are being talked about
	struct MemoryTopicHeard {
		MemoryPersona about;
		// what was said
		MemoryReport report;
		CalendarTimestamp timestamp;
	};

	struct CharacterComponentMemory {
		// -- people

		[[nodiscard]]
		auto personas() const -> MemoryPersonaTable const &;

		// recognises someone seen or heard, or guesses who it might be from too
		//   far away to make out the face
		auto observe(
			MemoryPersonaObservation const & observation,
			CalendarTimestamp const now
		) -> MemoryPersona;

		// learns of someone by name, returning the best known of the name and
		//   adding someone never met when there is none
		auto introduce(
			CharacterName const name,
			CalendarTimestamp const now
		) -> MemoryPersona;

		// returns what it makes of a report, learning of anyone named in it it
		//   didn't know of
		auto understand(
			MemoryReport const & report,
			MemoryPersona const teller,
			std::optional<CharacterName> const name,
			CalendarTimestamp const now
		) -> MemoryClaim;

		// finds out that both are the same person
		auto identify(
			MemoryPersona const into,
			MemoryPersona const from
		) -> void;

		// replaces who is in view
		auto inViewAssign(srat::slice<MemoryInView const> const inView) -> void;

		// people in view at the last perceive, in no particular order
		[[nodiscard]]
		auto inView() const -> srat::slice<MemoryInView const>;

		// grows familiarity with everyone in view
		auto inViewFamiliarize(u16 const amount) -> void;

		// grows familiarity with one person
		auto personaFamiliarize(
			MemoryPersona const persona,
			u16 const amount
		) -> void;

		// grows familiarity with someone overheard, twice as much when paying
		//   attention to them
		auto recordOverheard(
			MemoryPersona const persona,
			bool const watched
		) -> void;

		// lets the person make an impression, the more so the less it is known
		// only sticks when lasting
		auto impress(
			MemoryPersona const persona,
			i32 const impression,
			MemoryAction const why,
			CalendarTimestamp const now,
			bool const lasting = true
		) -> void;

		// lets the person come across the way it is, only the first time, on
		//   top of any feeling about them there is for no good reason
		auto sizeUp(
			MemoryPersona const persona,
			i32 const impression,
			CalendarTimestamp const now,
			i32 const disposition = 0
		) -> void;

		// likes or dislikes something they said, which matters much more while
		//   they are hardly known
		auto banter(
			MemoryPersona const persona,
			i32 const change,
			CalendarTimestamp const now
		) -> void;

		// returns true if the person has yet to come across the way it is
		[[nodiscard]]
		auto sizesUp(MemoryPersona const persona) const -> bool;

		// -- talking

		// records an exchange in conversation, which builds familiarity
		// the more so the larger the scale
		auto recordExchange(
			MemoryPersona const persona,
			CalendarTimestamp const now,
			i32 const scale = 1
		) -> void;

		[[nodiscard]]
		auto exchangeWith(
			MemoryPersona const persona
		) const -> std::optional<MemoryExchange>;

		// gets brushed off, which hurts coming from someone it lives with
		auto recordRebuff(
			entt::entity const other,
			CalendarTimestamp const now
		) -> void;

		// returns true if it was brushed off not long ago
		[[nodiscard]]
		auto rebuffedBy(
			entt::entity const other,
			CalendarTimestamp const now
		) const -> bool;

		// -- bonds

		// what it believes people are to each other, itself included
		[[nodiscard]]
		auto bonds() const -> MemoryBondTable const &;

		[[nodiscard]]
		auto bondsMut() -> MemoryBondTable &;

		// -- ties

		[[nodiscard]]
		auto ties() const -> MemoryTieTable const &;

		[[nodiscard]]
		auto tiesMut() -> MemoryTieTable &;

		// returns how much they or it is liked, from -100 to 100
		[[nodiscard]]
		auto liking(MemorySubject const subject) const -> i32;

		// returns true if the person is kept away from for now
		[[nodiscard]]
		auto avoiding(
			MemoryPersona const persona,
			CalendarTimestamp const now
		) const -> bool;

		// notices someone enjoying a person's company or a place, which may be
		//   itself doing so
		// of others, it only adds to what is already believed of them
		auto recordCompany(
			MemoryPersona const from,
			MemorySubject const to,
			CalendarTimestamp const now,
			i32 const scale = 1
		) -> void;

		// returns how irritated it is with the person, from 0 to 100
		[[nodiscard]]
		auto irritation(MemoryPersona const persona) const -> i32;

		auto irritate(
			MemoryPersona const persona,
			i32 const amount,
			MemoryAction const why,
			CalendarTimestamp const now
		) -> void;

		// returns true if there is an argument with the person to make up for
		[[nodiscard]]
		auto unresolved(
			MemoryPersona const persona,
			CalendarTimestamp const now
		) const -> bool;

		// -- events

		// remembers something seen, adding to what was already seen of it
		auto witness(MemoryEpisode const & episode) -> void;

		// in the order they were seen
		[[nodiscard]]
		auto episodes() const -> srat::slice<MemoryEpisode const>;

		// takes in what someone is said to think of someone else or a place
		auto hearOpinion(
			MemoryHearInfo const & hearInfo,
			MemoryOpinionInfo const & opinionInfo
		) -> void;

		// the last thing disagreed about, if anything yet
		[[nodiscard]]
		auto disagreement() const -> std::optional<MemoryDisagreement> const &;

		// remembers something told, folding it into what it already heard
		auto hear(MemoryHearInfo const & hearInfo) -> void;

		// notes having told others
		auto recordTold(
			MemoryReport const & report,
			CalendarTimestamp const now
		) -> void;

		// returns true if it told that to anyone within the time
		[[nodiscard]]
		auto toldWithin(
			MemoryReport const & report,
			CalendarDuration const time,
			CalendarTimestamp const now
		) const -> bool;

		// who the last thing it was told is about
		[[nodiscard]]
		auto topic() const -> std::optional<MemoryTopicHeard> const &;

		auto topicAssign(MemoryTopicHeard const & topic) -> void;

		// in the order they were first heard
		[[nodiscard]]
		auto hearsay() const -> srat::slice<MemoryHearsay const>;

		// -- places

		// counts the person as seen at the site today
		auto recordSighting(
			MemoryPersona const persona,
			WorldSite const site,
			CalendarTimestamp const now
		) -> void;

		[[nodiscard]]
		auto sightingsOf(
			MemoryPersona const persona
		) const -> std::vector<MemorySighting>;

		[[nodiscard]]
		auto whereabouts() const -> MemoryWhereabouts const &;

		[[nodiscard]]
		auto whereaboutsMut() -> MemoryWhereabouts &;

		// returns how sure it is of being lied to by the person, from 0 to 100
		[[nodiscard]]
		auto distrust(MemoryPersona const persona) const -> i32;

		// negative amounts bring trust back
		auto distrustChange(
			MemoryPersona const persona,
			i32 const amount,
			CalendarTimestamp const now
		) -> void;

		// believes the person to like it or them at least as much
		auto believe(
			MemoryPersona const persona,
			MemorySubject const likes,
			i32 const strength,
			MemoryTieReason const & reason
		) -> void;

		// returns what of the kind it believes the person likes the most, if
		//   anything
		[[nodiscard]]
		auto favoriteOf(
			MemoryPersona const persona,
			MemorySubjectKind const kind
		) const -> std::optional<MemorySubject>;

		// -- facts

		[[nodiscard]]
		auto factsAbout(
			MemoryPersona const persona
		) const -> std::vector<MemoryFact>;

		[[nodiscard]]
		auto facts() const -> srat::slice<MemoryFact const>;

		// -- history

		// moves whatever it remembers happening after the cap back to it, so
		//   that history made up when building the world counts as long past
		auto timestampsCap(CalendarTimestamp const cap) -> void;

		// -- consolidation

		// distills facts from sightings, fades familiarity and forgets what
		//   no longer matters
		auto consolidate(
			CalendarTimestamp const now,
			CharacterPersonality const & personality = {}
		) -> void;

	private:
		// makes one person the other, everywhere
		auto implReplace(MemoryPersonaMerge const & merge) -> void;

		// forgets everything about the person
		auto implForget(MemoryPersona const persona) -> void;

		MemoryPersonaTable implPersonas;
		std::vector<MemoryInView> implInView;
		std::vector<MemorySighting> implSightings;
		std::vector<MemoryExchange> implExchanges;
		std::vector<MemoryRebuff> implRebuffs;
		MemoryTieTable implTies;
		MemoryBondTable implBonds;
		std::optional<MemoryDisagreement> implDisagreement;
		std::vector<MemoryEpisode> implEpisodes;
		std::vector<MemoryHearsay> implHearsay;
		std::vector<MemoryTold> implTold;
		std::optional<MemoryTopicHeard> implTopic;
		std::vector<MemoryFact> implFacts;
		MemoryWhereabouts implWhereabouts;
		// the day consolidation last ran
		std::optional<u64> implConsolidatedDay;
	};
}

// -----------------------------------------------------------------------------
// -- character memory systems
// -----------------------------------------------------------------------------

namespace csim
{
	struct CharactersMemoryInfo {
		entt::registry & registry;
		Executor executor;
		CalendarTimestamp timestamp;
	};

	// recognises who each character sees, building familiarity and counting
	//   where people are seen
	auto characters_memory_perceive(
		CharactersMemoryInfo const & memoryInfo
	) -> void;

	// lets every character remember the arguments it takes part in or sees
	auto characters_memory_witness(
		CharactersMemoryInfo const & memoryInfo
	) -> void;

	// destroys events nobody remembers, once a day
	auto characters_memory_events_sweep(
		CharactersMemoryInfo const & memoryInfo
	) -> void;

	// consolidates the memory of every sleeping character, once a night
	auto characters_memory_consolidate(
		CharactersMemoryInfo const & memoryInfo
	) -> void;

	// adds the memory systems to the schedule
	auto characters_memory_schedule_add(Schedule const schedule) -> void;
}
