#include <sim/character-hearing.hpp>

#include <sim/character-name.hpp>
#include <sim/speech.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance of making out some of one of two conversations
static constexpr f32 skImplHearingTwoChance = 0.3f;

// chances of a detail being lost, or a name misheard, when only partly heard
static constexpr f32 skImplHearingLostChance = 0.4f;
static constexpr f32 skImplHearingWrongChance = 0.25f;

// how long after its last line a conversation still counts as going on
static constexpr csim::CalendarDuration skImplHearingPause { 24u };

// how far two people talking carries, how much further for each one more, and
//   the furthest
static constexpr u32 skImplHearingVolume = 4u;
static constexpr u32 skImplHearingVolumePerPerson = 2u;
static constexpr u32 skImplHearingVolumeMax = 30u;

// -----------------------------------------------------------------------------
// -- character hearing
// -----------------------------------------------------------------------------

auto csim::character_hearing_clarity(
	CharacterHearingInfo const & hearingInfo,
	SampleStream & stream
) -> CharacterHearingClarity
{
	// -- right beside it
	bool const noisy = hearingInfo.conversations > 2u;
	if (hearingInfo.distance <= skCharacterHearingBeside) {
		return (
			noisy
			? CharacterHearingClarity::Partial
			: CharacterHearingClarity::Clear
		);
	}

	// -- nothing but noise, or hardly anything
	if (noisy) { return CharacterHearingClarity::Muffled; }
	if (hearingInfo.conversations == 2u) {
		return (
			stream.nextChance(skImplHearingTwoChance)
			? CharacterHearingClarity::Partial
			: CharacterHearingClarity::Muffled
		);
	}

	// -- or only fainter further away
	bool const close = (
		hearingInfo.distance * 2 <= static_cast<i32>(hearingInfo.range)
	);
	return (
		close ? CharacterHearingClarity::Clear : CharacterHearingClarity::Partial
	);
}

auto csim::character_hearing_distort(
	CommunicationContent const & content,
	entt::entity const listener,
	u32 const speech
) -> CommunicationContent
{
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = 0u,
			.time = speech,
			.entity = entt::to_integral(listener),
			.tag = hash_tag("hearing-distort"),
		}
	);
	CommunicationContent heard = content;

	// -- who it is about, lost or misheard
	for (u32 index = 0u; index < heard.report.actorCount; ++index) {
		MemoryReportActor & actor = heard.report.actors[index];
		if (actor.kind == MemoryReportActorKind::Teller) { continue; }
		f32 const roll = stream.nextF32();
		if (roll < skImplHearingLostChance) {
			actor.kind = MemoryReportActorKind::Unknown;
			continue;
		}
		bool const wrong = (
			roll < skImplHearingLostChance + skImplHearingWrongChance
			&& actor.kind == MemoryReportActorKind::Named
		);
		if (wrong) {
			// the family name is right
			actor.name.given = character_name_sample(stream).given;
		}
	}

	// -- and where
	if (stream.nextChance(skImplHearingLostChance)) {
		heard.report.site = std::nullopt;
	}
	bool const answer = heard.kind == CommunicationKind::Answer;
	if (answer && stream.nextChance(skImplHearingLostChance)) {
		heard.question.answer = CommunicationAnswer::Ignorant;
	}
	heard.report.confidence = static_cast<u8>(heard.report.confidence / 2u);
	heard.opinion.strength = static_cast<i8>(heard.opinion.strength / 2);
	return heard;
}

auto csim::character_hearing_conversations(
	ZonePosition const & listener,
	Conversation const own,
	CalendarTimestamp const timestamp
) -> u32
{
	std::vector<u64> heard {};
	if (own.id != 0u) { heard.emplace_back(own.id); }

	// -- everything going on close enough
	srat::slice<SpeechAction const> const log = speech_log();
	CalendarTimestamp const oldest {
		timestamp.tick - std::min(timestamp.tick, skImplHearingPause.ticks)
	};
	for (usize index = log.size(); index > 0u; --index) {
		SpeechAction const & action = log[index - 1u];
		if (action.timestamp < oldest) { break; }
		bool const counts = (
			action.conversation.id != 0u
			&& !std::ranges::contains(heard, action.conversation.id)
			&& speech_audible(action, listener)
		);
		if (counts) { heard.emplace_back(action.conversation.id); }
	}
	return static_cast<u32>(heard.size());
}

auto csim::character_speech_volume(
	u32 const participantCount,
	u32 const intoxication
) -> u32
{
	u32 const more = participantCount > 2u ? participantCount - 2u : 0u;
	u32 const volume = (
		skImplHearingVolume
		+ more * skImplHearingVolumePerPerson
		+ intoxication / 10u
	);
	return std::min(volume, skImplHearingVolumeMax);
}
