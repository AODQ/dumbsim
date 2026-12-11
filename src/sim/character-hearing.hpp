#pragma once

#include <sim/calendar.hpp>
#include <sim/communication-content.hpp>
#include <sim/conversation.hpp>
#include <sim/path.hpp>
#include <sim/sampler.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- character hearing
// -----------------------------------------------------------------------------
// what characters make out of speech around them

namespace csim
{
	enum struct CharacterHearingClarity : u8 {
		Clear,
		// with details missing or wrong
		Partial,
		// a sound and nothing more
		Muffled,
	};

	struct CharacterHearingEntry {
		// index into the speech log
		u32 speech;
		CharacterHearingClarity clarity;
	};

	static constexpr usize skCharacterHearingEntriesMax = 24u;

	// the last lines a character heard, latest last
	struct CharacterComponentHearing {
		std::vector<CharacterHearingEntry> entries;
	};

	// distance in tiles within which speech drowns out anything else
	static constexpr i32 skCharacterHearingBeside = 2;

	struct CharacterHearingInfo {
		// from the speaker, and how far it carries
		i32 distance;
		u32 range;
		// heard at once, this one and any of the listener's own included
		u32 conversations;
	};

	// returns how well speech that isn't meant for the listener is made out
	[[nodiscard]]
	auto character_hearing_clarity(
		CharacterHearingInfo const & hearingInfo,
		SampleStream & stream
	) -> CharacterHearingClarity;

	// returns the content as it comes across when only partly made out, the
	//   same every time for the same listener and line
	[[nodiscard]]
	auto character_hearing_distort(
		CommunicationContent const & content,
		entt::entity const listener,
		u32 const speech
	) -> CommunicationContent;

	// returns how many conversations the character hears at the moment, its
	//   own included
	[[nodiscard]]
	auto character_hearing_conversations(
		ZonePosition const & listener,
		Conversation const own,
		CalendarTimestamp const timestamp
	) -> u32;

	// returns how far talking carries, louder the more take part and the more
	//   they had to drink
	[[nodiscard]]
	auto character_speech_volume(
		u32 const participantCount,
		u32 const intoxication
	) -> u32;
}
