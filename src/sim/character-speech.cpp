#include <sim/character-speech.hpp>

#include <sim/character-romance.hpp>
#include <sim/person.hpp>
#include <sim/faith.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-appearance.hpp>
#include <sim/character-activity.hpp>
#include <sim/character-gossip.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-question.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/speech.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// what hearing someone speak unseen lets a listener make out
static constexpr u8 skImplSpeechCuesUnseen = (
	static_cast<u8>(csim::MemoryPersonaCue::Voice)
);

// what hearing someone speak nearby lets a listener make out
static constexpr u8 skImplSpeechCuesNearby = (
	static_cast<u8>(csim::MemoryPersonaCue::Face)
	| static_cast<u8>(csim::MemoryPersonaCue::Voice)
);

// adds a line to the last ones heard
static
auto impl_speech_hearing_add(
	entt::registry & registry,
	entt::entity const character,
	u32 const speech,
	csim::CharacterHearingClarity const clarity
) -> void
{
	auto * const hearing = (
		registry.try_get<csim::CharacterComponentHearing>(character)
	);
	if (!hearing) { return; }
	std::vector<csim::CharacterHearingEntry> & entries = hearing->entries;
	if (entries.size() >= csim::skCharacterHearingEntriesMax) {
		entries.erase(entries.begin());
	}
	entries.emplace_back(
		csim::CharacterHearingEntry { .speech = speech, .clarity = clarity }
	);
}

// how drunk someone has to be to grow twice as close to others
static constexpr i32 skImplSpeechDrunkBond = 20;

// friction below which people rub along fine
static constexpr u32 skImplSpeechFrictionLeast = 14u;

// chance of each line getting on the nerves of someone who doesn't fit
static constexpr f32 skImplSpeechFrictionChance = 1.0f / 20.0f;

// lets the speaker get on the character's nerves when they are too different,
//   less so while they are still polite
static
auto impl_speech_friction(
	entt::registry const & registry,
	entt::entity const character,
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const speaker,
	csim::SpeechAction const & action,
	u64 const worldSeed
) -> void
{
	// -- how badly they fit
	u32 const friction = csim::character_personality_friction(
		csim::character_personality_base(registry, character),
		csim::character_personality_base(registry, action.speaker)
	);
	if (friction <= skImplSpeechFrictionLeast) { return; }

	// -- now and then
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = action.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("speech-friction"),
		}
	);
	if (!stream.nextChance(skImplSpeechFrictionChance)) { return; }

	// -- the more familiar the less polite
	u32 const familiar = csim::memory_persona_familiarity_percent(
		memory.personas().data(speaker).familiarity
	);
	u32 const amount = (
		(friction - skImplSpeechFrictionLeast) * (25u + familiar) / 50u
	);
	memory.irritate(
		speaker,
		static_cast<i32>(amount),
		csim::MemoryAction::Friction,
		action.timestamp
	);
}

// chance of a line of small talk being funny or stupid, and of being funny
static constexpr f32 skImplSpeechBanterChance = 0.3f;
static constexpr f32 skImplSpeechBanterGood = 0.55f;

// lets the character like or dislike something said in passing
static
auto impl_speech_banter(
	entt::entity const character,
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const speaker,
	csim::SpeechAction const & action,
	u64 const worldSeed
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = action.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("speech-banter"),
		}
	);
	if (!stream.nextChance(skImplSpeechBanterChance)) { return; }
	bool const good = stream.nextChance(skImplSpeechBanterGood);
	i32 const size = static_cast<i32>(stream.nextU32Range(1u, 3u));
	memory.banter(speaker, good ? size : -size, action.timestamp);
}

// notices the speaker getting along with the others in the conversation
static
auto impl_speech_company(
	csim::CharacterComponentMemory & memory,
	entt::entity const character,
	csim::MemoryPersona const speaker,
	csim::SpeechAction const & action
) -> void
{
	if (!csim::conversation_valid(action.conversation)) { return; }
	for (
		entt::entity const other
		: csim::conversation_participants(action.conversation)
	) {
		// -- with the character itself
		if (other == action.speaker) { continue; }
		if (other == character) {
			memory.recordCompany(
				speaker,
				csim::skMemoryPersonaSelf,
				action.timestamp
			);
			continue;
		}

		// -- or with someone it knows
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(other)
		);
		if (!persona) { continue; }
		memory.recordCompany(speaker, *persona, action.timestamp);
	}
}

// liking others are thought to have from which being seen with someone is best
//   kept from them, and time around it that is
static constexpr i32 skImplSpeechSecretLiking = -20;
static constexpr csim::CalendarDuration skImplSpeechSecretTime = (
	csim::calendar_minutes(30u)
);

// makes talking with the speaker a secret from those close who can't stand it
static
auto impl_speech_secret(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const speaker,
	csim::CalendarTimestamp const now
) -> void
{
	std::vector<csim::MemoryPersona> minding {};
	for (csim::MemoryPersona const close : memory.whereabouts().close()) {
		i32 const liking = memory.ties().strength(
			close,
			speaker,
			csim::MemoryTieKind::Liking
		);
		if (liking <= skImplSpeechSecretLiking) { minding.emplace_back(close); }
	}
	u64 const around = std::min(now.tick, skImplSpeechSecretTime.ticks);
	for (csim::MemoryPersona const close : minding) {
		memory.whereaboutsMut().recordSecret(
			csim::MemorySecret {
				.kind = csim::MemorySecretKind::Company,
				.from = { now.tick - around },
				.to = now + skImplSpeechSecretTime,
				.hiddenFrom = close,
			}
		);
	}
}

// returns true if the listener made out the question being answered
static
auto impl_speech_heard_question(
	entt::registry const & registry,
	entt::entity const character,
	csim::SpeechAction const & answer
) -> bool
{
	auto const * const hearing = (
		registry.try_get<csim::CharacterComponentHearing>(character)
	);
	if (!hearing) { return false; }
	for (csim::CharacterHearingEntry const & entry : hearing->entries) {
		if (entry.clarity == csim::CharacterHearingClarity::Muffled) {
			continue;
		}
		csim::SpeechAction const & line = csim::speech_log()[entry.speech];
		bool const asked = (
			line.content.kind == csim::CommunicationKind::Question
			&& line.conversation.id == answer.conversation.id
			&& line.speaker == answer.addressee
			&& line.timestamp < answer.timestamp
			&& answer.timestamp <= line.timestamp + line.duration
				+ csim::CalendarDuration { 2u }
		);
		if (asked) { return true; }
	}
	return false;
}

// remembers the speaker of a line the character heard, by name when it was
//   a greeting the character took part in or overheard while free, and
//   counts lines in the character's own conversation as exchanges
static
auto impl_speech_learn(
	entt::registry & registry,
	entt::entity const character,
	u32 const speech,
	csim::CalendarTimestamp const timestamp,
	u64 const worldSeed
) -> void
{
	// -- fetch listener and speaker
	csim::SpeechAction action = csim::speech_log()[speech];
	if (action.speaker == character) {
		csim::character_question_said(registry, character, action);
		return;
	}
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	auto const * const appearance = (
		registry.try_get<csim::CharacterComponentAppearance>(action.speaker)
	);
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(action.speaker)
	);
	if (!memory || !appearance || !name) { return; }

	// -- how the listener is involved
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	csim::Conversation const own = (
		conversation ? conversation->conversation : csim::Conversation { 0u }
	);
	bool const ownConversation = (
		own.id != 0u && action.conversation.id == own.id
	);
	bool const greeted = action.addressee == character;
	bool const free = own.id == 0u;
	bool const greeting = (
		action.content.kind == csim::CommunicationKind::Greet
	);

	// -- how well it is made out, for those it isn't meant for
	csim::ZonePosition const listener = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	i32v2 const offset = action.position.position - listener.position;
	i32 const distance = std::max(std::abs(offset.x), std::abs(offset.y));
	bool const involved = ownConversation || greeted;
	bool const toOthers = (
		!involved && action.content.kind == csim::CommunicationKind::MakeWay
	);
	if (toOthers) { return; }
	csim::CharacterHearingClarity clarity = (
		csim::CharacterHearingClarity::Clear
	);
	// watching someone leaves out everyone they aren't talking with
	auto const * const watch = (
		registry.try_get<csim::CharacterComponentWatch>(character)
	);
	entt::entity const subject = watch ? watch->subject : entt::null;
	bool const watching = registry.valid(subject);
	bool const watched = watching && action.speaker == subject;
	auto const * const subjectTalk = (
		watching
		? registry.try_get<csim::CharacterComponentConversation>(subject)
		: nullptr
	);
	bool const withSubject = (
		subjectTalk
		&& action.conversation.id != 0u
		&& subjectTalk->conversation.id == action.conversation.id
	);
	bool const leftOut = watching && !watched && !withSubject && !involved;
	if (leftOut) { clarity = csim::CharacterHearingClarity::Muffled; }

	// -- on the phone, only what is very close is heard at all, and it is
	//   made out as though from further away
	i32 const hearing = (
		csim::character_phone_hearing_percent(registry, character)
	);
	i32 const heardFrom = distance * 100 / hearing;
	bool const tunedOut = (
		!involved
		&& !leftOut
		&& heardFrom > static_cast<i32>(action.range)
	);
	if (tunedOut) { clarity = csim::CharacterHearingClarity::Muffled; }
	if (!involved && !watched && !leftOut && !tunedOut) {
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = worldSeed,
				.time = speech,
				.entity = entt::to_integral(character),
				.tag = csim::hash_tag("speech-overhear"),
			}
		);
		clarity = csim::character_hearing_clarity(
			csim::CharacterHearingInfo {
				.distance = heardFrom,
				.range = action.range,
				.conversations = (
					withSubject
					? 1u
					: csim::character_hearing_conversations(
						listener,
						own,
						timestamp
					)
				),
			},
			stream
		);
	}
	impl_speech_hearing_add(registry, character, speech, clarity);
	if (clarity == csim::CharacterHearingClarity::Muffled) { return; }
	bool const partly = clarity == csim::CharacterHearingClarity::Partial;
	if (partly) {
		action.content = (
			csim::character_hearing_distort(action.content, character, speech)
		);
	}
	bool const learnsName = greeting && !partly && (involved || free);

	// -- remember them, by name if introduced
	// as much of them as could be made out so far
	auto const * const perception = (
		registry.try_get<csim::CharacterComponentPerception>(character)
	);
	srat::slice<csim::MemoryInView const> const inView = memory->inView();
	auto const seen = (
		std::ranges::find(inView, action.speaker, &csim::MemoryInView::entity)
	);
	bool const visible = (
		seen != inView.end()
		&& perception
		&& perception->sees(action.speaker)
	);
	csim::CharacterAppearance caught = appearance->value;
	u8 cues = skImplSpeechCuesNearby;
	if (perception) {
		bool const face = visible && !seen->guess;
		cues = face ? skImplSpeechCuesNearby : skImplSpeechCuesUnseen;
		caught.traits = appearance->value.traits.within(
			csim::character_trait_group_bits(csim::CharacterTraitGroup::Voice)
		);
		if (visible) { caught.traits.learn(seen->traits); }
	}
	csim::MemoryPersona const speaker = memory->observe(
		csim::MemoryPersonaObservation {
			.entity = action.speaker,
			.appearance = caught,
			.cues = cues,
			.name = (
				learnsName
				? std::optional { name->value }
				: std::nullopt
			),
		},
		action.timestamp
	);
	bool const arguing = (
		action.content.kind == csim::CommunicationKind::Argue
	);
	if (!ownConversation) { memory->recordOverheard(speaker, watched); }

	// -- how they come across the first time
	if (ownConversation && memory->sizesUp(speaker)) {
		memory->sizeUp(
			speaker,
			csim::character_personality_impression(
				registry,
				character,
				action.speaker
			),
			action.timestamp,
			csim::character_personality_disposition(character, action.speaker)
		);
		csim::character_romance_meet(
			csim::CharacterRomanceMeetInfo {
				.registry = registry,
				.character = character,
				.other = action.speaker,
				.persona = speaker,
				.timestamp = action.timestamp,
			},
			*memory
		);
	}
	bool const chatter = (
		ownConversation
		&& action.content.kind == csim::CommunicationKind::SmallTalk
	);
	if (chatter) {
		impl_speech_banter(character, *memory, speaker, action, worldSeed);
	}
	if (ownConversation && !arguing) {
		// drinking together brings people closer
		u32 const drunk = csim::character_intoxication(registry, character);
		memory->recordExchange(
			speaker,
			action.timestamp,
			1 + static_cast<i32>(drunk) / skImplSpeechDrunkBond
		);
		impl_speech_company(*memory, character, speaker, action);
		impl_speech_friction(
			registry,
			character,
			*memory,
			speaker,
			action,
			worldSeed
		);

		// -- and enjoys the place, if it is somewhere to go
		std::optional<csim::WorldSite> const place = (
			csim::world_site_at(action.position)
		);
		bool const venue = (
			place
			&& csim::world_site_kind(*place) == csim::WorldSiteKind::Meeting
		);
		if (venue) {
			memory->recordCompany(
				csim::skMemoryPersonaSelf,
				*place,
				action.timestamp
			);
		}
	}

	// -- keep company with someone others can't stand to themself
	if (ownConversation && !arguing) {
		impl_speech_secret(*memory, speaker, action.timestamp);
	}

	// -- something nobody was supposed to hear
	bool const cult = (
		action.content.kind == csim::CommunicationKind::Recruit
		|| action.content.kind == csim::CommunicationKind::Gathering
	);
	if (cult && !involved && !partly) {
		memory->whereaboutsMut().recordCultist(speaker);
	}

	// -- anything about a break-in
	csim::character_crime_hear(
		csim::CharacterCrimeHearInfo {
			.registry = registry,
			.listener = character,
			.action = action,
			.clear = !partly,
		}
	);

	// -- take in what they were asked
	bool const told = (
		action.content.kind == csim::CommunicationKind::Answer
		|| action.content.kind == csim::CommunicationKind::Account
	);
	if (told) {
		csim::character_question_hear(
			csim::CharacterQuestionHearInfo {
				.registry = registry,
				.listener = character,
				.speaker = speaker,
				.action = action,
				.heardQuestion = (
					involved
					|| action.content.kind == csim::CommunicationKind::Account
					|| impl_speech_heard_question(registry, character, action)
				),
			}
		);
	}

	// -- take in what is said about others
	bool const gossip = (
		action.content.kind == csim::CommunicationKind::Gossip
		|| action.content.kind == csim::CommunicationKind::Opinion
	);
	if (!gossip) { return; }
	csim::character_gossip_hear(
		csim::CharacterGossipHearInfo {
			.registry = registry,
			.listener = character,
			.speaker = speaker,
			.action = action,
		}
	);
}

// -----------------------------------------------------------------------------
// -- character speech
// -----------------------------------------------------------------------------

auto csim::characters_speech_respond(
	CharactersSpeechRespondInfo const & respondInfo
) -> void
{
	entt::registry & registry = respondInfo.registry;
	auto & paths = registry.storage<CharacterComponentPath>();
	auto const & positions = registry.storage<CharacterComponentPosition>();
	entt::entity const * const characters = paths.data();

	executor_parallel_for(
		respondInfo.executor,
		static_cast<u32>(paths.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch speech heard
				// a character only writes its own path and movement
				entt::entity const character = characters[index];
				std::vector<u32> const heard = (
					speech_heard_indices(
						positions.get(character).value,
						respondInfo.timestamp,
						character_watch_subject(registry, character)
					)
				);

				// -- learn who is speaking
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const asleep = (
					activity
					&& character_activity_unconscious(activity->kind)
				);
				if (asleep) { continue; }
				for (u32 const speech : heard) {
					impl_speech_learn(
						registry,
						character,
						speech,
						respondInfo.timestamp,
						respondInfo.worldSeed
					);
				}

				// -- actions directed at the character
				for (u32 const speech : heard) {
					SpeechAction const & action = speech_log()[speech];
					if (action.addressee != character) { continue; }
					character_communication_react(
						CharacterCommunicationReactInfo {
							.registry = registry,
							.character = character,
							.content = action.content,
							.sender = action.speaker,
							.medium = CharacterCommunicationMedium::Spoken,
							.senderPosition = action.position,
							.channel = {},
							.message = skCommsMessageSentinel,
							.timestamp = respondInfo.timestamp,
							.worldSeed = respondInfo.worldSeed,
							.worker = worker,
						}
					);
				}
			}
		}
	);
}

auto csim::characters_speech_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	// occupancy is read to find a free tile to step aside onto
	// those on the phone hear less
	srat::array<ScheduleSection, 23> const sections {{
		schedule_section_read<CharacterComponentComms>(),
		schedule_section_read<CharacterComponentPerson>(),
		schedule_section_write<CharacterComponentInvestigation>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentFaith>(),
		schedule_section_read<CharacterComponentWatch>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_write<CharacterComponentHearing>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<CharacterComponentAppearance>(),
		schedule_section_read<CharacterComponentName>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_append<CommsMessage>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-speech-respond",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_speech_respond(
					CharactersSpeechRespondInfo {
						.registry = context.registry,
						.executor = context.executor,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
					}
				);
			},
		}
	);
}
