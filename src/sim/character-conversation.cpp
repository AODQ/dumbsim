#include <sim/character-conversation.hpp>

#include <sim/bond.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-romance.hpp>
#include <sim/person.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-crime.hpp>
#include <sim/character-cult.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-perception.hpp>
#include <sim/character-gossip.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-question.hpp>
#include <sim/character-routine.hpp>
#include <sim/character-name.hpp>
#include <sim/faith.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-outing.hpp>
#include <sim/character-transit.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/conversation-space.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>

#include <algorithm>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance per tick that a free character greets someone it sees
static constexpr f32 skImplConversationGreetChance = 1.0f / 120.0f;

// how much likelier it greets those it lives with
static constexpr f32 skImplConversationHouseholdScale = 4.0f;

// and how much likelier someone it is trying to win over
static constexpr f32 skImplConversationTargetScale = 8.0f;

// how much less readily anyone greets someone busy on the phone
static constexpr f32 skImplConversationPhoneScale = 0.25f;

// time after an exchange before the same person is greeted again
static constexpr csim::CalendarDuration skImplConversationGreetCooldown {
	30u * csim::skCalendarTicksPerMinute
};

// time a participant has to take its place in the group
static constexpr csim::CalendarDuration skImplConversationPlaceTime { 30u };

static
auto impl_conversation_is_argument(
	csim::Conversation const conversation
) -> bool
{
	return (
		csim::conversation_kind(conversation)
		== csim::ConversationKind::Argument
	);
}

// returns how long saying a line of the kind takes
static
auto impl_conversation_line_duration(
	csim::CommunicationKind const kind,
	csim::SampleStream & stream
) -> csim::CalendarDuration
{
	switch (kind) {
		case csim::CommunicationKind::Greet:
			return { stream.nextU32Range(2u, 11u) };
		case csim::CommunicationKind::SmallTalk:
			return { stream.nextU32Range(4u, 16u) };
		case csim::CommunicationKind::Gossip:
		case csim::CommunicationKind::Opinion:
		case csim::CommunicationKind::Apologize:
		case csim::CommunicationKind::Invitation:
		case csim::CommunicationKind::Account:
		case csim::CommunicationKind::Question:
		case csim::CommunicationKind::Answer:
		case csim::CommunicationKind::Recruit:
		case csim::CommunicationKind::Gathering:
			return { stream.nextU32Range(8u, 17u) };
		case csim::CommunicationKind::Farewell:
			return { stream.nextU32Range(8u, 11u) };
		case csim::CommunicationKind::Flirt:
		case csim::CommunicationKind::FlirtBack:
		case csim::CommunicationKind::Spurn:
		case csim::CommunicationKind::ProposalYes:
		case csim::CommunicationKind::ProposalNo:
			return { stream.nextU32Range(6u, 13u) };
		case csim::CommunicationKind::Propose:
		case csim::CommunicationKind::BreakUp:
		case csim::CommunicationKind::RomanceGossip:
		case csim::CommunicationKind::Accuse:
		case csim::CommunicationKind::Deny:
		case csim::CommunicationKind::Admit:
		case csim::CommunicationKind::Confess:
			return { stream.nextU32Range(10u, 21u) };
		case csim::CommunicationKind::Argue:
			return { stream.nextU32Range(2u, 6u) };
		// -- not said within conversations yet
		case csim::CommunicationKind::Rebuff:
		case csim::CommunicationKind::Shout:
		case csim::CommunicationKind::Confront:
		case csim::CommunicationKind::MakeWay:
		case csim::CommunicationKind::Request:
		case csim::CommunicationKind::Accept:
		case csim::CommunicationKind::Decline:
		case csim::CommunicationKind::Offer:
		case csim::CommunicationKind::Order:
		case csim::CommunicationKind::Announcement:
		case csim::CommunicationKind::Response:
		case csim::CommunicationKind::TransitLap:
		case csim::CommunicationKind::Hours:
		case csim::CommunicationKind::PoliceReport:
		case csim::CommunicationKind::Radio:
		case csim::CommunicationKind::RecordsRequest:
		case csim::CommunicationKind::RecordsAnswer:
		case csim::CommunicationKind::Police:
			break;
	}
	SRAT_ASSERT(false && "no duration for this kind");
	return { 1u };
}

// resizes the conversation's footprint for a new number of participants,
//   keeping it when it is still a size the group can stand in
// returns false when the group no longer fits anywhere nearby
static
auto impl_conversation_space_fit(
	csim::Conversation const conversation,
	u32 const participantCount
) -> bool
{
	csim::ConversationFootprint const current = (
		csim::conversation_footprint(conversation)
	);
	i32 const side = current.bounds.max.x - current.bounds.min.x + 1;
	i32 const depth = current.bounds.max.y - current.bounds.min.y + 1;

	// -- two stand face to face
	if (participantCount == 2u) {
		if (side * depth == 2) { return true; }
		std::optional<csim::ConversationFootprint> const pair = (
			csim::conversation_space_pair_find(
				csim::ConversationSpacePairFindInfo {
					.zone = current.zone,
					.centerDoubled = (
						csim::conversation_center_doubled(conversation)
					),
					.ignore = conversation,
				}
			)
		);
		if (pair) { csim::conversation_footprint_set(conversation, *pair); }
		return true;
	}

	i32 const comfortable = (
		csim::conversation_space_side(participantCount, true)
	);
	i32 const uncomfortable = (
		csim::conversation_space_side(participantCount, false)
	);
	if (side == comfortable && depth == comfortable) { return true; }

	// -- move or resize around the same middle
	std::optional<csim::ConversationFootprint> const found = (
		csim::conversation_space_find(
			csim::ConversationSpaceFindInfo {
				.zone = current.zone,
				.centerDoubled = csim::conversation_center_doubled(conversation),
				.participantCount = participantCount,
				.ignore = conversation,
			}
		)
	);
	if (found) {
		csim::conversation_footprint_set(conversation, *found);
		return true;
	}
	return (
		side == depth && side >= uncomfortable && side <= comfortable
	);
}

// returns true if the character is out on a stroll, and has time to stop
static
auto impl_conversation_strolling(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	if (!agenda || agenda->entries().empty()) { return false; }
	csim::CharacterAgendaEntry const & entry = agenda->entries()[0];
	return entry.purpose == csim::CharacterAgendaPurpose::Stroll;
}

// returns true if the character is neither talking nor travelling, other than
//   for the fun of it
static
auto impl_conversation_character_free(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const & conversation = (
		registry.get<csim::CharacterComponentConversation>(character)
	);
	if (conversation.conversation.id != 0u) { return false; }

	// -- up to no good
	if (csim::character_shirking(registry, character)) { return false; }
	auto const * const burglar = (
		registry.try_get<csim::CharacterComponentBurglar>(character)
	);
	if (burglar && burglar->lurking) { return false; }
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	bool const walking = path.cursor < path.steps.size();
	if (walking && !impl_conversation_strolling(registry, character)) {
		return false;
	}

	// -- check if asleep
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	return (
		!activity
		|| (
			!csim::character_activity_unconscious(activity->kind)
			&& activity->kind != csim::CharacterActivityKind::Robbing
		)
	);
}

// puts the character into the conversation, rolling how long it wants to talk
static
auto impl_conversation_enter(
	entt::registry & registry,
	entt::entity const character,
	csim::Conversation const conversation,
	csim::CharactersConversationInfo const & conversationInfo
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = conversationInfo.worldSeed,
			.time = conversationInfo.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("conversation-turn-budget"),
		}
	);
	csim::conversation_enter(conversation, character);
	registry.get<csim::CharacterComponentConversation>(character) = (
		csim::CharacterComponentConversation {
			.conversation = conversation,
			.turnBudget = stream.nextU32Range(6u, 13u),
			.placeDeadline = (
				conversationInfo.timestamp + skImplConversationPlaceTime
			),
			.yieldUntil = {},
		}
	);
}

// -----------------------------------------------------------------------------
// -- start
// -----------------------------------------------------------------------------

// returns true if a character with the memory would talk with the other, along
//   with whoever the other is already talking with
static
auto impl_conversation_welcome(
	csim::CharacterComponentMemory const & memory,
	entt::entity const other,
	csim::Conversation const conversation,
	csim::CalendarTimestamp const now
) -> bool
{
	auto const avoided = [&](entt::entity const entity) {
		std::optional<csim::MemoryPersona> const persona = (
			memory.personas().believedPersona(entity)
		);
		return persona && memory.avoiding(*persona, now);
	};
	if (avoided(other)) { return false; }

	// -- the conversation it is in
	if (conversation.id == 0u) { return true; }
	if (!csim::conversation_valid(conversation)) { return false; }
	if (impl_conversation_is_argument(conversation)) { return false; }
	return std::ranges::none_of(
		csim::conversation_participants(conversation),
		avoided
	);
}

// most conversations in a day with someone hardly and very well known
static constexpr u32 skImplConversationTalksMin = 1u;
static constexpr u32 skImplConversationTalksMax = 4u;

// returns how many conversations a day are enough with the person
static
auto impl_conversation_talks_max(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona
) -> u32
{
	u32 const familiar = csim::memory_persona_familiarity_percent(
		memory.personas().data(persona).familiarity
	);
	u32 const range = skImplConversationTalksMax - skImplConversationTalksMin;
	return skImplConversationTalksMin + familiar * range / 100u;
}

// how drunk people have to be to talk in groups, and the largest they get
static constexpr u32 skImplConversationGroupDrunk = 12u;
static constexpr usize skImplConversationGroupMax = 5u;

// returns true if the character would join others who are talking, which only
//   families and drunk people do
static
auto impl_conversation_group_welcome(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const other,
	bool const household,
	usize const talking
) -> bool
{
	if (talking >= skImplConversationGroupMax) { return false; }
	if (household) { return true; }
	auto const drunk = [&](entt::entity const who) {
		return (
			csim::character_intoxication(registry, who)
			>= skImplConversationGroupDrunk
		);
	};
	return drunk(character) && drunk(other);
}

// least it takes to feel like answering someone
static constexpr f32 skImplConversationAnswerLeast = 0.03f;

// returns true if the character would rather talk than not to whoever greets it
static
auto impl_conversation_answers(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const greeter
) -> bool
{
	bool const after = csim::character_cult_after(registry, character, greeter);
	if (after) { return true; }
	f32 const eager = (
		csim::character_social_desire(registry, character)
		* csim::character_social_place(registry, character)
	);
	return eager >= skImplConversationAnswerLeast;
}

auto csim::characters_conversation_start(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	entt::registry & registry = conversationInfo.registry;
	auto const & conversations = (
		registry.storage<CharacterComponentConversation>()
	);
	entt::entity const * const characters = conversations.data();

	executor_parallel_for(
		conversationInfo.executor,
		static_cast<u32>(conversations.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- check if free to greet
				// a character only posts its own greeting
				entt::entity const character = characters[index];
				if (!impl_conversation_character_free(registry, character)) {
					continue;
				}
				// nor while on the phone
				if (character_phone_busy(registry, character)) { continue; }
				auto const & perception = (
					registry.get<CharacterComponentPerception>(character)
				);
				auto const & memory = (
					registry.get<CharacterComponentMemory>(character)
				);
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = conversationInfo.worldSeed,
						.time = conversationInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("conversation-start"),
					}
				);

				CharacterPersonality const personality = (
					character_personality(registry, character)
				);

				// -- how much it feels like talking, here of all places
				f32 const eager = (
					character_social_desire(registry, character)
					* character_social_place(registry, character)
				);
				if (eager <= 0.0f) { continue; }

				// -- first visible character worth greeting
				for (entt::entity const other : perception.visibleCharacters()) {
					// -- not someone who would rather not
					bool const unwelcome = memory.rebuffedBy(
						other,
						conversationInfo.timestamp
					);
					if (unwelcome) { continue; }

					// -- nor someone talked to recently
					std::optional<MemoryPersona> const persona = (
						memory.personas().believedPersona(other)
					);
					std::optional<MemoryExchange> const exchange = (
						persona ? memory.exchangeWith(*persona) : std::nullopt
					);
					bool const recent = (
						exchange
						&& (
							exchange->last + skImplConversationGreetCooldown
						) > conversationInfo.timestamp
					);
					if (recent) { continue; }

					// -- nor too often that day
					u64 const today = calendar_day_index(
						conversationInfo.timestamp
					);
					bool const often = (
						exchange
						&& calendar_day_index(exchange->last) == today
						&& exchange->talks >= impl_conversation_talks_max(
							memory,
							*persona
						)
					);
					if (often) { continue; }

					// -- free, or talking and open to joining
					auto const * const otherConversation = (
						registry.try_get<CharacterComponentConversation>(other)
					);
					if (!otherConversation) { continue; }
					bool const otherTalking = (
						otherConversation->conversation.id != 0u
					);
					bool const otherFree = (
						impl_conversation_character_free(registry, other)
					);
					if (!otherTalking && !otherFree) { continue; }

					// -- not arguing, or with anyone being avoided
					bool const welcome = (
						impl_conversation_welcome(
							memory,
							other,
							otherConversation->conversation,
							conversationInfo.timestamp
						)
					);
					if (!welcome) { continue; }
					// -- feels like it, more so the more they are liked
					f32 const liking = (
						persona
						? static_cast<f32>(memory.liking(*persona)) / 100.0f
						: 0.0f
					);
					bool const household = (
						persona
						&& memory.ties().strength(
							skMemoryPersonaSelf,
							*persona,
							MemoryTieKind::Household
						) > 0
					);
					// more so for sociable people, who also talk to strangers
					f32 const social = (
						static_cast<f32>(personality.sociability) / 50.0f
					);
					bool const stranger = !exchange;
					// and cautious people less so to strangers
					u32 const cautious = (
						std::min<u32>(personality.cautiousness, 100u)
					);
					f32 const wary = static_cast<f32>(150u - cautious) / 100.0f;
					f32 const open = stranger ? social * social * wary : social;

					// and join in with others, if there aren't too many yet
					usize const talking = (
						otherTalking
						? conversation_participants(
							otherConversation->conversation
						).size()
						: 1u
					);
					bool const group = impl_conversation_group_welcome(
						registry,
						character,
						other,
						household,
						talking
					);
					if (otherTalking && !group) { continue; }
					f32 const joining = otherTalking ? 0.8f : 1.0f;
					f32 const chance = (
						skImplConversationGreetChance
						* (1.0f + liking)
						* (household ? skImplConversationHouseholdScale : open)
						* joining
						* eager
						* (
							character_cult_after(registry, character, other)
							? skImplConversationTargetScale
							: 1.0f
						)
						* (
							character_phone_busy(registry, other)
							? skImplConversationPhoneScale
							: 1.0f
						)
					);
					if (!stream.nextChance(chance)) { continue; }

					// -- greet
					speech_post(
						SpeechPostInfo {
							.action = SpeechAction {
								.content = {
									.kind = CommunicationKind::Greet,
									.plan = {},
								},
								.speaker = character,
								.addressee = other,
								.conversation = otherConversation->conversation,
								.position = (
									registry.get<CharacterComponentPosition>(
										character
									).value
								),
								.range = skCharacterConversationRange,
								.timestamp = conversationInfo.timestamp,
								.duration = impl_conversation_line_duration(
									CommunicationKind::Greet,
									stream
								),
							},
							.worker = worker,
						}
					);
					break;
				}
			}
		}
	);
}

// -----------------------------------------------------------------------------
// -- form
// -----------------------------------------------------------------------------

// says hi back to someone who greeted the character into a conversation
static
auto impl_conversation_greet_back(
	csim::CharactersConversationInfo const & conversationInfo,
	entt::entity const character,
	entt::entity const greeter,
	csim::Conversation const conversation
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = conversationInfo.worldSeed,
			.time = conversationInfo.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("conversation-greet-back"),
		}
	);
	auto const & position = (
		conversationInfo.registry.get<csim::CharacterComponentPosition>(
			character
		)
	);
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = { .kind = csim::CommunicationKind::Greet, .plan = {} },
				.speaker = character,
				.addressee = greeter,
				.conversation = conversation,
				.position = position.value,
				.range = csim::skCharacterConversationRange,
				.timestamp = conversationInfo.timestamp,
				.duration = impl_conversation_line_duration(
					csim::CommunicationKind::Greet,
					stream
				),
			},
			.worker = csim::executor_worker_index(conversationInfo.executor),
		}
	);
}

// has the character brush the greeter off
static
auto impl_conversation_rebuff(
	csim::CharactersConversationInfo const & conversationInfo,
	entt::entity const character,
	entt::entity const greeter
) -> void
{
	entt::registry & registry = conversationInfo.registry;
	csim::CalendarTimestamp const now = conversationInfo.timestamp;
	registry.get<csim::CharacterComponentMemory>(greeter).recordRebuff(
		character,
		now
	);
	csim::speech_post(
		csim::SpeechPostInfo {
			.action = csim::SpeechAction {
				.content = {
					.kind = csim::CommunicationKind::Rebuff,
					.plan = {},
				},
				.speaker = character,
				.addressee = greeter,
				.conversation = {},
				.position = (
					registry.get<csim::CharacterComponentPosition>(character).value
				),
				.range = csim::skCharacterConversationRange,
				.timestamp = now,
				.duration = { 3u },
			},
			.worker = csim::executor_worker_index(conversationInfo.executor),
		}
	);
}

auto csim::character_conversation_free(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	return impl_conversation_character_free(registry, character);
}

auto csim::character_conversation_pair_start(
	CharactersConversationInfo const & conversationInfo,
	entt::entity const first,
	entt::entity const second,
	CalendarTimestamp const firstTurnDue
) -> bool
{
	entt::registry & registry = conversationInfo.registry;
	auto const & positions = registry.storage<CharacterComponentPosition>();
	ZonePosition const a = positions.get(first).value;
	ZonePosition const b = positions.get(second).value;
	if (a.zone.id != b.zone.id) { return false; }

	// -- room around the pair, nearest halfway between them
	std::optional<ConversationFootprint> const footprint = (
		conversation_space_pair_find(
			ConversationSpacePairFindInfo {
				.zone = a.zone,
				.centerDoubled = a.position + b.position,
				.ignore = { 0u },
			}
		)
	);
	if (!footprint) { return false; }
	Conversation const conversation = conversation_create(
		ConversationCreateInfo {
			.timestamp = conversationInfo.timestamp,
			.firstTurnDue = firstTurnDue,
			.footprint = *footprint,
		}
	);
	impl_conversation_enter(registry, first, conversation, conversationInfo);
	impl_conversation_enter(registry, second, conversation, conversationInfo);
	return true;
}

auto csim::characters_conversation_form(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	if (conversationInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = conversationInfo.registry;
	CalendarTimestamp const previous = (
		conversationInfo.timestamp - CalendarDuration { 1u }
	);

	// -- last tick's greetings, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		if (action.content.kind != CommunicationKind::Greet) { continue; }
		entt::entity const greeter = action.speaker;
		entt::entity const greeted = action.addressee;
		if (!registry.valid(greeter) || !registry.valid(greeted)) { continue; }
		if (!impl_conversation_character_free(registry, greeter)) { continue; }
		if (!impl_conversation_answers(registry, greeted, greeter)) {
			impl_conversation_rebuff(conversationInfo, greeted, greeter);
			continue;
		}

		// -- join the greeted character's conversation, if there is room
		Conversation const existing = (
			registry.get<CharacterComponentConversation>(greeted).conversation
		);
		if (existing.id != 0u) {
			if (!conversation_valid(existing)) { continue; }
			if (impl_conversation_is_argument(existing)) { continue; }
			u32 const count = (
				static_cast<u32>(conversation_participants(existing).size()) + 1u
			);
			if (!impl_conversation_space_fit(existing, count)) { continue; }
			impl_conversation_enter(
				registry,
				greeter,
				existing,
				conversationInfo
			);
			impl_conversation_greet_back(
				conversationInfo,
				greeted,
				greeter,
				existing
			);
			continue;
		}

		// -- or start a new one together
		if (!impl_conversation_character_free(registry, greeted)) { continue; }
		// once the greeting is over
		bool const starts = character_conversation_pair_start(
			conversationInfo,
			greeter,
			greeted,
			action.timestamp + action.duration
		);
		if (!starts) { continue; }
		impl_conversation_greet_back(
			conversationInfo,
			greeted,
			greeter,
			registry.get<CharacterComponentConversation>(greeted).conversation
		);
	}
}

// -----------------------------------------------------------------------------
// -- turn
// -----------------------------------------------------------------------------

// returns true if the character stands within the conversation's footprint
static
auto impl_conversation_placed(
	entt::registry const & registry,
	entt::entity const character,
	csim::ConversationFootprint const & footprint
) -> bool
{
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	return (
		position.zone.id == footprint.zone.id
		&& position.position.x >= footprint.bounds.min.x
		&& position.position.x <= footprint.bounds.max.x
		&& position.position.y >= footprint.bounds.min.y
		&& position.position.y <= footprint.bounds.max.y
	);
}

// returns true if every participant has taken its place or run out of time to
static
auto impl_conversation_gathered(
	entt::registry const & registry,
	csim::Conversation const conversation,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	csim::ConversationFootprint const footprint = (
		csim::conversation_footprint(conversation)
	);
	for (
		entt::entity const character
		: csim::conversation_participants(conversation)
	) {
		csim::CalendarTimestamp const deadline = (
			registry.get<csim::CharacterComponentConversation>(character)
			.placeDeadline
		);
		if (timestamp >= deadline) { continue; }
		if (!impl_conversation_placed(registry, character, footprint)) {
			return false;
		}
	}
	return true;
}

auto csim::characters_conversation_turn(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	entt::registry const & registry = conversationInfo.registry;
	srat::slice<Conversation const> const active = conversations_active();

	executor_parallel_for(
		conversationInfo.executor,
		static_cast<u32>(active.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- wait for a full group and the previous line to finish
				// a conversation only advances its own turn
				Conversation const conversation = active[index];
				if (conversation_participants(conversation).size() < 2u) {
					continue;
				}
				CalendarTimestamp const due = conversation_turn_due(conversation);
				if (conversationInfo.timestamp < due) { continue; }

				// -- wait for the group to gather
				bool const gathered = (
					impl_conversation_gathered(
						registry,
						conversation,
						conversationInfo.timestamp
					)
				);
				if (!gathered) { continue; }

				// -- whoever was asked something speaks first
				bool const argument = impl_conversation_is_argument(conversation);
				std::optional<ConversationQuestion> const asked = (
					conversation_question(conversation)
				);
				conversation_question_set(conversation, std::nullopt);
				bool const answered = (
					asked && asked->content.kind == CommunicationKind::Answer
				);
				bool const bothThere = (
					asked
					&& !argument
					&& std::ranges::contains(
						conversation_participants(conversation),
						asked->asked
					)
					&& std::ranges::contains(
						conversation_participants(conversation),
						asked->asker
					)
				);
				bool const answers = bothThere && !answered;

				// -- and then whoever asked, if there is anything to say to that
				std::optional<CommunicationContent> const reply = (
					bothThere && answered
					? character_question_reply(registry, *asked)
					: std::nullopt
				);

				// -- the speaker says farewell once it has talked enough
				entt::entity const speaker = (
					bothThere
					? asked->asked
					: conversation_turn_speaker(conversation)
				);
				u32 const budget = (
					registry.get<CharacterComponentConversation>(speaker)
					.turnBudget
				);
				bool const spent = (
					!bothThere && conversation_turn_count(conversation) >= budget
				);
				if (argument && spent) { continue; }

				// -- or makes up with someone
				entt::entity const sorryTo = (
					argument || spent || answers || reply
					? entt::entity { entt::null }
					: character_apology_pick(
						CharacterGossipPickInfo {
							.registry = registry,
							.speaker = speaker,
							.participants = conversation_participants(conversation),
							.timestamp = conversationInfo.timestamp,
							.worldSeed = conversationInfo.worldSeed,
						}
					)
				);
				bool const sorry = sorryTo != entt::null;

				// -- or asks something
				bool const busy = argument || spent || sorry || answers || reply;
				CharacterGossipPickInfo const pickInfo {
					.registry = registry,
					.speaker = speaker,
					.participants = conversation_participants(conversation),
					.timestamp = conversationInfo.timestamp,
					.worldSeed = conversationInfo.worldSeed,
					.rumorAsked = conversation_rumor_asked(conversation),
				};
				std::optional<CultLine> const cult = (
					busy ? std::nullopt : character_cult_line_pick(pickInfo)
				);
				std::optional<ConversationQuestion> const prowler = (
					busy || cult
					? std::nullopt
					: character_crime_question_pick(pickInfo)
				);
				std::optional<ConversationQuestion> const question = (
					busy || cult || prowler
					? prowler
					: character_question_pick(pickInfo)
				);

				// -- or tells about its day
				std::optional<CommunicationContent> const account = (
					busy || cult || question
					? std::nullopt
					: character_account_pick(pickInfo)
				);
				bool const taken = busy || cult || question || account;

				// -- or passes something on
				std::optional<MemoryReport> const gossip = (
					taken
					? std::nullopt
					: character_gossip_pick(
						CharacterGossipPickInfo {
							.registry = registry,
							.speaker = speaker,
							.participants = conversation_participants(conversation),
							.timestamp = conversationInfo.timestamp,
							.worldSeed = conversationInfo.worldSeed,
						}
					)
				);

				// -- or says what it thinks of someone
				std::optional<CharacterOpinion> const opinion = (
					taken || gossip
					? std::nullopt
					: character_opinion_pick(
						CharacterGossipPickInfo {
							.registry = registry,
							.speaker = speaker,
							.participants = conversation_participants(conversation),
							.timestamp = conversationInfo.timestamp,
							.worldSeed = conversationInfo.worldSeed,
						}
					)
				);

				// -- or invites everyone out
				std::optional<CommunicationPlan> const plan = (
					taken || gossip || opinion
					? std::nullopt
					: character_outing_invite_pick(
						CharacterOutingInvitePickInfo {
							.registry = registry,
							.speaker = speaker,
							.participantCount = static_cast<u32>(
								conversation_participants(conversation).size()
							),
							.timestamp = conversationInfo.timestamp,
							.worldSeed = conversationInfo.worldSeed,
						}
					)
				);
				CommunicationKind const chatKind = (
					plan
					? CommunicationKind::Invitation
					: CommunicationKind::SmallTalk
				);
				CommunicationKind const thinkKind = (
					opinion ? CommunicationKind::Opinion : chatKind
				);
				CommunicationKind const talkKind = (
					gossip ? CommunicationKind::Gossip : thinkKind
				);
				MemoryReport const said = (
					opinion
					? opinion->about
					: gossip.value_or(MemoryReport {})
				);
				CommunicationKind const sociableKind = (
					sorry ? CommunicationKind::Apologize : talkKind
				);
				CommunicationKind const calmKind = (
					spent ? CommunicationKind::Farewell : sociableKind
				);
				CommunicationKind const plainKind = (
					argument ? CommunicationKind::Argue : calmKind
				);
				CommunicationContent const plain {
					.kind = plainKind,
					.plan = plan.value_or(CommunicationPlan {}),
					.report = said,
					.opinion = (
						opinion ? opinion->opinion : CommunicationOpinion {}
					),
				};
				CommunicationContent const asking = (
					question ? question->content : account.value_or(plain)
				);
				CommunicationContent const unasked = cult ? cult->content : asking;
				bool const rumor = (
					answers && asked->content.question.topic == MemoryTopic::Rumor
				);
				std::optional<MemoryReport> const told = (
					rumor ? character_rumor_pick(pickInfo) : std::nullopt
				);
				CommunicationContent const toldContent {
					.kind = CommunicationKind::Gossip,
					.plan = {},
					.report = told.value_or(MemoryReport {}),
				};
				CommunicationContent const answer = (
					answers
					? character_question_answer(
						registry,
						*asked
					)
					: reply.value_or(unasked)
				);
				CommunicationContent const content = told ? toldContent : answer;
				entt::entity const plainTo = question ? question->asked : sorryTo;
				entt::entity const askedOf = cult ? cult->addressee : plainTo;
				entt::entity const addressee = answers ? asked->asker : askedOf;

				// -- how long the line takes to say
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = conversationInfo.worldSeed,
						.time = conversationInfo.timestamp.tick,
						.entity = entt::to_integral(speaker),
						.tag = hash_tag("conversation-line"),
					}
				);
				CalendarDuration const duration = (
					impl_conversation_line_duration(content.kind, stream)
				);

				// -- speak to the group
				speech_post(
					SpeechPostInfo {
						.action = SpeechAction {
							.content = content,
							.speaker = speaker,
							.addressee = addressee,
							.conversation = conversation,
							.position = (
								registry.get<CharacterComponentPosition>(
									speaker
								).value
							),
							.range = (
								argument
								? skCharacterArgumentRange
								: character_speech_volume(
									static_cast<u32>(
										conversation_participants(conversation).size()
									),
									character_intoxication(registry, speaker)
								)
							),
							.timestamp = conversationInfo.timestamp,
							.duration = duration,
						},
						.worker = worker,
					}
				);
				bool const asksRumor = (
					question
					&& question->content.question.topic == MemoryTopic::Rumor
				);
				if (asksRumor) { conversation_rumor_asked_set(conversation); }

				// -- which leaves the next word to whoever is asked, or asked
				bool const tells = (
					content.kind == CommunicationKind::Answer
					&& content.question.answer == CommunicationAnswer::Told
					&& content.question.topic != MemoryTopic::Whereabouts
					&& !character_crime_topic(content.question.topic)
				);
				std::optional<ConversationQuestion> const follows = (
					tells
					? std::optional {
						ConversationQuestion {
							.asker = speaker,
							.asked = asked->asker,
							.content = content,
						}
					}
					: question
				);
				conversation_question_set(conversation, follows);
				conversation_turn_advance(
					conversation,
					conversationInfo.timestamp + duration
				);
			}
		}
	);
}

// -----------------------------------------------------------------------------
// -- end
// -----------------------------------------------------------------------------

auto csim::character_conversation_exit(
	entt::registry & registry,
	entt::entity const character
) -> void
{
	auto & component = registry.get<CharacterComponentConversation>(character);
	conversation_exit(component.conversation, character);
	component = CharacterComponentConversation {
		.conversation = {},
		.turnBudget = 0u,
		.placeDeadline = {},
		.yieldUntil = {},
	};
}

// returns true if an argument has run its course
static
auto impl_conversation_argument_over(
	entt::registry const & registry,
	csim::Conversation const conversation,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	if (!impl_conversation_is_argument(conversation)) { return false; }
	srat::slice<entt::entity const> const participants = (
		csim::conversation_participants(conversation)
	);
	if (participants.size() == 0u) { return true; }
	u32 const budget = (
		registry.get<csim::CharacterComponentConversation>(participants[0])
		.turnBudget
	);
	return (
		csim::conversation_turn_count(conversation) >= budget
		&& timestamp >= csim::conversation_turn_due(conversation)
	);
}

// longest a farewell takes to say
static constexpr u64 skImplConversationFarewellMax = 10u;

// returns true if the character has finished saying farewell
static
auto impl_conversation_farewell_finished(
	entt::entity const character,
	csim::Conversation const conversation,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	// -- search recent speech
	srat::slice<csim::SpeechAction const> const log = csim::speech_log();
	for (usize index = log.size(); index > 0u; --index) {
		csim::SpeechAction const & action = log[index - 1u];
		u64 const age = timestamp.tick - action.timestamp.tick;
		if (age > skImplConversationFarewellMax) { break; }
		bool const farewell = (
			action.speaker == character
			&& action.conversation.id == conversation.id
			&& action.content.kind == csim::CommunicationKind::Farewell
		);
		if (farewell) { return action.timestamp + action.duration <= timestamp; }
	}
	return false;
}

// returns true if an agenda entry in progress needs the character elsewhere
static
auto impl_conversation_agenda_calling(
	entt::registry const & registry,
	entt::entity const character,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	auto const * const agenda = (
		registry.try_get<csim::CharacterComponentAgenda>(character)
	);
	if (!agenda) { return false; }
	std::optional<csim::CharacterAgendaEntry> const entry = (
		agenda->agendaAtTimestamp(timestamp)
	);
	if (!entry) { return false; }
	bool const strolling = (
		entry->purpose == csim::CharacterAgendaPurpose::Stroll
	);
	if (strolling) { return false; }

	// -- not while there is time to spare on the way
	if (csim::character_transit_idle(registry, character)) { return false; }
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	return !csim::zone_region_contains(entry->region, position);
}

// furthest a participant may stand outside its conversation's footprint
static constexpr i32 skImplConversationStrayMax = 1;

// returns true if the character is away from the group once it should be
//   there
static
auto impl_conversation_strayed(
	entt::registry const & registry,
	entt::entity const character,
	csim::Conversation const conversation,
	csim::CalendarTimestamp const timestamp
) -> bool
{
	// -- check if still taking its place
	csim::CalendarTimestamp const deadline = (
		registry.get<csim::CharacterComponentConversation>(character)
		.placeDeadline
	);
	if (timestamp < deadline) { return false; }

	// -- fetch footprint and position
	csim::ConversationFootprint const footprint = (
		csim::conversation_footprint(conversation)
	);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (position.zone.id != footprint.zone.id) { return true; }

	// -- distance outside the footprint
	i32v2 const below = footprint.bounds.min - position.position;
	i32v2 const above = position.position - footprint.bounds.max;
	i32 const outsideX = std::max(std::max(below.x, above.x), 0);
	i32 const outsideY = std::max(std::max(below.y, above.y), 0);
	return std::max(outsideX, outsideY) > skImplConversationStrayMax;
}

auto csim::characters_conversation_end(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	entt::registry & registry = conversationInfo.registry;
	CalendarTimestamp const now = conversationInfo.timestamp;

	// -- copied, as dissolving conversations changes the active list
	srat::slice<Conversation const> const activeSlice = conversations_active();
	std::vector<Conversation> const active(
		activeSlice.begin(),
		activeSlice.end()
	);

	for (Conversation const conversation : active) {
		// -- copied, as exiting changes the participants
		srat::slice<entt::entity const> const participantSlice = (
			conversation_participants(conversation)
		);
		std::vector<entt::entity> const participants(
			participantSlice.begin(),
			participantSlice.end()
		);

		// -- arguments end all at once, without a goodbye
		if (impl_conversation_argument_over(registry, conversation, now)) {
			for (entt::entity const character : participants) {
				character_conversation_exit(registry, character);
			}
			conversation_destroy(conversation);
			continue;
		}

		for (entt::entity const character : participants) {
			// -- finished saying farewell
			bool const farewellFinished = (
				impl_conversation_farewell_finished(character, conversation, now)
			);
			if (farewellFinished) {
				character_conversation_exit(registry, character);
				continue;
			}

			// -- needed elsewhere, leaves with an exit line unless arguing
			bool const calling = (
				impl_conversation_agenda_calling(registry, character, now)
			);
			if (calling && impl_conversation_is_argument(conversation)) {
				character_conversation_exit(registry, character);
				continue;
			}
			if (calling) {
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = conversationInfo.worldSeed,
						.time = now.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("conversation-exit-line"),
					}
				);
				speech_post(
					SpeechPostInfo {
						.action = SpeechAction {
							.content = {
								.kind = CommunicationKind::Farewell,
								.plan = {},
							},
							.speaker = character,
							.addressee = entt::null,
							.conversation = conversation,
							.position = (
								registry.get<CharacterComponentPosition>(
									character
								).value
							),
							.range = skCharacterConversationRange,
							.timestamp = now,
							.duration = impl_conversation_line_duration(
								CommunicationKind::Farewell,
								stream
							),
						},
						.worker = executor_worker_index(
							conversationInfo.executor
						),
					}
				);
				character_conversation_exit(registry, character);
				continue;
			}

			// -- away from the group
			bool const strayed = (
				impl_conversation_strayed(registry, character, conversation, now)
			);
			if (strayed) {
				character_conversation_exit(registry, character);
			}
		}

		// -- fit the footprint to whoever remains, once someone has left
		u32 const remaining = (
			static_cast<u32>(conversation_participants(conversation).size())
		);
		if (remaining >= 2u) {
			if (remaining < participants.size()) {
				impl_conversation_space_fit(conversation, remaining);
			}
			continue;
		}

		// -- dissolve once nobody is left to talk to
		srat::slice<entt::entity const> const lastSlice = (
			conversation_participants(conversation)
		);
		std::vector<entt::entity> const last(lastSlice.begin(), lastSlice.end());
		for (entt::entity const character : last) {
			character_conversation_exit(registry, character);
		}
		conversation_destroy(conversation);
	}
}

// -----------------------------------------------------------------------------
// -- gather
// -----------------------------------------------------------------------------

// returns the free spot nearest the position, or the spot count if none
static
auto impl_conversation_spot_nearest(
	std::vector<csim::ZonePosition> const & spots,
	std::vector<bool> const & taken,
	csim::ZonePosition const & position
) -> usize
{
	usize nearest = spots.size();
	i32 nearestDistance = INT32_MAX;
	for (usize index = 0u; index < spots.size(); ++index) {
		if (taken[index]) { continue; }
		i32v2 const offset = spots[index].position - position.position;
		i32 const distance = offset.x * offset.x + offset.y * offset.y;
		if (distance >= nearestDistance) { continue; }
		nearest = index;
		nearestDistance = distance;
	}
	return nearest;
}

// walks the character to the spot
static
auto impl_conversation_walk_to(
	entt::registry & registry,
	entt::entity const character,
	csim::ZonePosition const & spot,
	u32 const worker
) -> void
{
	// -- check if already there
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (position == spot) { return; }

	// -- check if already on the way
	auto const & path = registry.get<csim::CharacterComponentPath>(character);
	bool const travelling = path.cursor < path.steps.size();
	if (travelling && path.steps.back() == spot) { return; }

	// -- search for path
	srat::slice<csim::ZonePosition const> const steps = csim::world_path_find(
		csim::WorldPathFindInfo {
			.src = position,
			.dst = spot,
			.scratch = csim::path_scratch_worker(worker),
		}
	);
	if (steps.empty()) { return; }

	// -- set and use new path
	csim::character_path_set(registry, character, steps);
}

auto csim::characters_conversation_gather(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	entt::registry & registry = conversationInfo.registry;
	srat::slice<Conversation const> const active = conversations_active();
	executor_parallel_for(
		conversationInfo.executor,
		static_cast<u32>(active.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- fetch conversation spots
				// a conversation only moves its own participants
				Conversation const conversation = active[index];
				srat::slice<entt::entity const> const participants = (
					conversation_participants(conversation)
				);
				std::vector<ZonePosition> const spots = (
					conversation_space_spots(conversation_footprint(conversation))
				);
				std::vector<bool> taken(spots.size(), false);
				std::vector<usize> assigned(participants.size(), spots.size());

				// -- keep spots already stood on
				for (usize p = 0u; p < participants.size(); ++p) {
					ZonePosition const position = (
						registry.get<CharacterComponentPosition>(participants[p])
						.value
					);
					for (usize s = 0u; s < spots.size(); ++s) {
						if (taken[s] || !(spots[s] == position)) { continue; }
						taken[s] = true;
						assigned[p] = s;
						break;
					}
				}

				for (usize p = 0u; p < participants.size(); ++p) {
					entt::entity const character = participants[p];

					// -- take the nearest free spot
					if (assigned[p] == spots.size()) {
						ZonePosition const position = (
							registry.get<CharacterComponentPosition>(character).value
						);
						assigned[p] = (
							impl_conversation_spot_nearest(spots, taken, position)
						);
						if (assigned[p] == spots.size()) { continue; }
						taken[assigned[p]] = true;
					}

					// -- check if needed elsewhere
					bool const calling = (
						impl_conversation_agenda_calling(
							registry,
							character,
							conversationInfo.timestamp
						)
					);
					if (calling) { continue; }

					// -- check if making way for someone
					CalendarTimestamp const yieldUntil = (
						registry.get<CharacterComponentConversation>(character)
						.yieldUntil
					);
					if (conversationInfo.timestamp < yieldUntil) { continue; }

					// -- walk to spot
					impl_conversation_walk_to(
						registry,
						character,
						spots[assigned[p]],
						worker
					);
				}
			}
		}
	);
}

// -----------------------------------------------------------------------------
// -- make room
// -----------------------------------------------------------------------------

auto csim::characters_conversation_make_room(
	CharactersConversationInfo const & conversationInfo
) -> void
{
	entt::registry & registry = conversationInfo.registry;
	auto const & conversations = (
		registry.storage<CharacterComponentConversation>()
	);
	entt::entity const * const characters = conversations.data();
	executor_parallel_for(
		conversationInfo.executor,
		static_cast<u32>(conversations.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// -- check if standing idle in someone else's space
				// a character only writes its own path
				entt::entity const character = characters[index];
				if (!impl_conversation_character_free(registry, character)) {
					continue;
				}
				ZonePosition const position = (
					registry.get<CharacterComponentPosition>(character).value
				);
				if (conversation_space_reserved(position).id == 0u) { continue; }

				// -- walk to the nearest unreserved tile
				std::optional<ZonePosition> const outside = (
					conversation_space_nearest_unreserved(position)
				);
				if (!outside) { continue; }
				impl_conversation_walk_to(registry, character, *outside, worker);
			}
		}
	);
}

// -----------------------------------------------------------------------------
// -- schedule
// -----------------------------------------------------------------------------

static
auto impl_conversation_info(
	csim::ScheduleSystemContext const & context,
	u64 const worldSeed
) -> csim::CharactersConversationInfo
{
	return csim::CharactersConversationInfo {
		.registry = context.registry,
		.executor = context.executor,
		.timestamp = context.timestamp,
		.worldSeed = worldSeed,
	};
}

auto csim::characters_conversation_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- start
	srat::array<ScheduleSection, 16> const startSections {{
		schedule_section_read<CharacterComponentComms>(),
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentCult>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<CharacterComponentPerception>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_append<SpeechAction>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-start",
			.sections = { startSections.ptr(), startSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_start(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);

	// -- form
	srat::array<ScheduleSection, 16> const formSections {{
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentCult>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_append<SpeechAction>(),
		schedule_section_read<CharacterComponentPath>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<Conversation>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-form",
			.sections = { formSections.ptr(), formSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_form(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);

	// -- gather
	srat::array<ScheduleSection, 10> const gatherSections {{
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentConversation>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-gather",
			.sections = { gatherSections.ptr(), gatherSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_gather(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);

	// -- make room
	srat::array<ScheduleSection, 11> const makeRoomSections {{
		schedule_section_read<CharacterComponentBurglar>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<Conversation>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_read<Occupant>(),
		schedule_section_write<CharacterComponentPath>(),
		schedule_section_write<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentAgenda>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-make-room",
			.sections = { makeRoomSections.ptr(), makeRoomSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_make_room(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);

	// -- end
	srat::array<ScheduleSection, 9> const endSections {{
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentTransit>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<Tile>(),
		schedule_section_write<CharacterComponentConversation>(),
		schedule_section_write<Conversation>(),
		schedule_section_append<SpeechAction>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-end",
			.sections = { endSections.ptr(), endSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_end(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);

	// -- turn
	srat::array<ScheduleSection, 23> const turnSections {{
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<CharacterComponentRomance>(),
		schedule_section_read<CharacterComponentPerson>(),
		schedule_section_read<Bond>(),
		schedule_section_read<Crime>(),
		schedule_section_read<CharacterComponentWitness>(),
		schedule_section_read<CharacterComponentInvestigation>(),
		schedule_section_read<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentCult>(),
		schedule_section_read<CharacterComponentFaith>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<CharacterComponentName>(),
		schedule_section_read<Team>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentAgenda>(),
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_write<Conversation>(),
		schedule_section_append<SpeechAction>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-conversation-turn",
			.sections = { turnSections.ptr(), turnSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_conversation_turn(
					impl_conversation_info(context, worldSeed)
				);
			},
		}
	);
}
