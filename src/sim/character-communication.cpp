#include <sim/character-communication.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-contacts.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-household.hpp>
#include <sim/character-intoxication.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-mood.hpp>
#include <sim/character-personality.hpp>
#include <sim/character.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>

#include <srat/core-array.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// chance of accepting an invitation that fits the agenda
static constexpr f32 skImplCommunicationInvitationAcceptChance = 0.6f;

// how long someone making way stays out of its place in a conversation
static constexpr csim::CalendarDuration skImplCommunicationYieldTime { 10u };

// how long after backing up the next one who asks is let through instead
static constexpr csim::CalendarDuration skImplCommunicationBackedTime { 40u };

// returns true if the character could step onto the tile
static
auto impl_communication_tile_free(csim::ZonePosition const & tile) -> bool
{
	return (
		csim::tile_standable(csim::zone_tile(tile.zone, tile.position))
		&& !csim::zone_stairs_at(tile.zone, tile.position)
		&& (
			csim::zone_occupant(tile.zone, tile.position)
			== csim::skOccupantSentinel
		)
	);
}

// makes way for whoever speaks from a neighbouring tile: to either side, else
//   straight back, else by trading places
static
auto impl_communication_step_aside(
	entt::registry & registry,
	entt::entity const character,
	entt::entity const sender,
	csim::ZonePosition const & senderPosition,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- the way the sender is headed
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (position.zone.id != senderPosition.zone.id) { return; }
	i32v2 const offset = position.position - senderPosition.position;
	i32v2 const ahead {
		std::clamp(offset.x, -1, 1),
		std::clamp(offset.y, -1, 1),
	};

	// -- to either side, above before below and left before right
	i32v2 const side { -std::abs(ahead.y), -std::abs(ahead.x) };
	bool const diagonal = ahead.x != 0 && ahead.y != 0;
	i32v2 const first = diagonal ? i32v2 { 0, ahead.y } : side;
	i32v2 const second = (
		diagonal ? i32v2 { ahead.x, 0 } : i32v2 { -side.x, -side.y }
	);
	for (i32v2 const direction : { first, second }) {
		csim::ZonePosition const next {
			.zone = position.zone,
			.position = position.position + direction,
		};
		if (!impl_communication_tile_free(next)) { continue; }
		csim::character_path_set(registry, character, { &next, 1u });
		return;
	}

	// -- straight back, once
	auto & movement = registry.get<csim::CharacterComponentMovement>(character);
	csim::ZonePosition const back {
		.zone = position.zone,
		.position = position.position + ahead,
	};
	bool const backsUp = (
		timestamp >= movement.backedUntil
		&& impl_communication_tile_free(back)
	);
	if (backsUp) {
		movement.backedUntil = timestamp + skImplCommunicationBackedTime;
		csim::character_path_set(registry, character, { &back, 1u });
		return;
	}

	// -- or trade places
	movement.tradeWith = sender;
}

// steps aside when standing still
static
auto impl_communication_react_make_way(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> void
{
	if (reactInfo.medium != csim::CharacterCommunicationMedium::Spoken) {
		return;
	}
	auto const & path = (
		reactInfo.registry.get<csim::CharacterComponentPath>(reactInfo.character)
	);
	if (path.cursor < path.steps.size()) { return; }
	impl_communication_step_aside(
		reactInfo.registry,
		reactInfo.character,
		reactInfo.sender,
		reactInfo.senderPosition,
		reactInfo.timestamp
	);

	// -- stay out of its place in a conversation for a while
	auto * const conversation = (
		reactInfo.registry.try_get<csim::CharacterComponentConversation>(
			reactInfo.character
		)
	);
	if (conversation && conversation->conversation.id != 0u) {
		conversation->yieldUntil = (
			reactInfo.timestamp + skImplCommunicationYieldTime
		);
	}
}

// accepts an invitation that fits the agenda, declines otherwise, and returns
//   the answer to write back
static
auto impl_communication_react_invitation(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> std::optional<csim::CharacterCommunicationReply>
{
	// -- only someone else's plan that hasn't started yet
	if (reactInfo.medium != csim::CharacterCommunicationMedium::Channel) {
		return std::nullopt;
	}
	if (reactInfo.sender == reactInfo.character) { return std::nullopt; }
	csim::CommunicationPlan const plan = reactInfo.content.plan;
	if (plan.start <= reactInfo.timestamp) { return std::nullopt; }
	auto * const agenda = (
		reactInfo.registry.try_get<csim::CharacterComponentAgenda>(
			reactInfo.character
		)
	);
	if (!agenda) { return std::nullopt; }

	// -- decide
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = reactInfo.worldSeed,
			.time = reactInfo.timestamp.tick,
			.entity = entt::to_integral(reactInfo.character),
			.tag = csim::hash_tag("invitation-reply"),
		}
	);
	bool const free = !agenda->overlapsFirm(plan.start, plan.end);
	bool const direct = csim::character_contacts_direct(
		reactInfo.registry,
		reactInfo.character,
		reactInfo.channel
	);
	bool const wants = (
		direct
		? csim::character_contact_accepts(
			reactInfo.registry,
			reactInfo.character,
			reactInfo.sender
		)
		: stream.nextChance(skImplCommunicationInvitationAcceptChance)
	);
	bool const accept = free && wants;
	if (accept) {
		agenda->clearCasual(plan.start, plan.end);
		bool const added = agenda->add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = plan.region,
				.start = plan.start,
				.end = plan.end,
			}
		);
		SRAT_ASSERT(added);
	}

	// -- reply in the same channel
	return csim::CharacterCommunicationReply {
		.content = {
			.kind = (
				accept
				? csim::CommunicationKind::Accept
				: csim::CommunicationKind::Decline
			),
			.plan = plan,
		},
		.replyTo = reactInfo.message,
	};
}

// takes note of the hours a building posted, in place of older ones
static
auto impl_communication_react_hours(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> void
{
	auto * const comms = (
		reactInfo.registry.try_get<csim::CharacterComponentComms>(
			reactInfo.character
		)
	);
	if (!comms) { return; }
	csim::PublicHours const & posted = reactInfo.content.hours;
	for (csim::PublicHours & known : comms->hours) {
		if (known.site == posted.site) {
			known = posted;
			return;
		}
	}
	comms->hours.emplace_back(posted);
}

// how much a message from a contact counts as talking with them
static constexpr i32 skImplCommunicationDirectBanter = 2;

// chance of texting back a contact's message, and a message that was itself
//   texting back, which keeps a back and forth from going on for ever
static constexpr f32 skImplCommunicationTextBackChance = 0.5f;
static constexpr f32 skImplCommunicationTextBackReplyChance = 0.25f;

// takes a message from a contact as some time spent with them, and now and
//   then texts back
static
auto impl_communication_react_direct(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> std::optional<csim::CharacterCommunicationReply>
{
	if (reactInfo.medium != csim::CharacterCommunicationMedium::Channel) {
		return std::nullopt;
	}
	bool const direct = csim::character_contacts_direct(
		reactInfo.registry,
		reactInfo.character,
		reactInfo.channel
	);
	if (!direct) { return std::nullopt; }
	auto * const memory = (
		reactInfo.registry.try_get<csim::CharacterComponentMemory>(
			reactInfo.character
		)
	);
	if (!memory) { return std::nullopt; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(reactInfo.sender)
	);
	if (!persona) { return std::nullopt; }
	memory->recordExchange(*persona, reactInfo.timestamp);
	memory->banter(
		*persona,
		skImplCommunicationDirectBanter,
		reactInfo.timestamp
	);

	// -- text back, less readily to an answer
	csim::CommsMessage const & message = (
		csim::comms_channel_messages(reactInfo.channel)[reactInfo.message]
	);
	bool const answer = message.replyTo != csim::skCommsMessageSentinel;
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = reactInfo.worldSeed,
			.time = reactInfo.timestamp.tick,
			.entity = entt::to_integral(reactInfo.character),
			// a roll of its own for each message
			.tag = csim::hash_tag("text-back") + reactInfo.message,
		}
	);
	f32 const chance = (
		answer
		? skImplCommunicationTextBackReplyChance
		: skImplCommunicationTextBackChance
	);
	if (!stream.nextChance(chance)) { return std::nullopt; }
	return csim::CharacterCommunicationReply {
		.content = { .kind = csim::CommunicationKind::SmallTalk, .plan = {} },
		.replyTo = reactInfo.message,
	};
}

// -----------------------------------------------------------------------------
// -- character communication
// -----------------------------------------------------------------------------

auto csim::character_communication_react(
	CharacterCommunicationReactInfo const & reactInfo
) -> std::optional<CharacterCommunicationReply>
{
	switch (reactInfo.content.kind) {
		case CommunicationKind::MakeWay:
			impl_communication_react_make_way(reactInfo);
			return std::nullopt;
		case CommunicationKind::Invitation:
			return impl_communication_react_invitation(reactInfo);
		case CommunicationKind::Hours:
			impl_communication_react_hours(reactInfo);
			return std::nullopt;
		case CommunicationKind::SmallTalk:
			return impl_communication_react_direct(reactInfo);
		// -- no reaction yet
		case CommunicationKind::PoliceReport:
		case CommunicationKind::Radio:
		case CommunicationKind::RecordsRequest:
		case CommunicationKind::RecordsAnswer:
		case CommunicationKind::Police:
		case CommunicationKind::Greet:
		case CommunicationKind::Gossip:
		case CommunicationKind::Opinion:
		case CommunicationKind::Apologize:
		case CommunicationKind::Farewell:
		case CommunicationKind::Rebuff:
		case CommunicationKind::Argue:
		case CommunicationKind::Question:
		case CommunicationKind::Answer:
		case CommunicationKind::Account:
		case CommunicationKind::Recruit:
		case CommunicationKind::Gathering:
		case CommunicationKind::Shout:
		case CommunicationKind::Confront:
		case CommunicationKind::Flirt:
		case CommunicationKind::FlirtBack:
		case CommunicationKind::Spurn:
		case CommunicationKind::Propose:
		case CommunicationKind::ProposalYes:
		case CommunicationKind::ProposalNo:
		case CommunicationKind::BreakUp:
		case CommunicationKind::RomanceGossip:
		case CommunicationKind::Accuse:
		case CommunicationKind::Deny:
		case CommunicationKind::Admit:
		case CommunicationKind::Confess:
		case CommunicationKind::Request:
		case CommunicationKind::Accept:
		case CommunicationKind::Decline:
		case CommunicationKind::Offer:
		case CommunicationKind::Order:
		case CommunicationKind::Announcement:
		case CommunicationKind::Response:
		case CommunicationKind::TransitLap:
			return std::nullopt;
	}
	return std::nullopt;
}

// -----------------------------------------------------------------------------
// -- character comms
// -----------------------------------------------------------------------------

// range of time between two checks of a character's channels
static constexpr u32 skImplCommsCheckIntervalMin = (
	static_cast<u32>(
		csim::calendar_minutes(5u).ticks
	)
);
static constexpr u32 skImplCommsCheckIntervalMax = (
	static_cast<u32>(
		csim::calendar_minutes(30u).ticks
	)
);

// how many times more seldom someone at work checks its channels
static constexpr u32 skImplCommsWorkingScale = 3u;

// how much being interrupted on the phone puts someone out, in percent of
//   happiness, and how irritated it gets with whoever did it
static constexpr i32 skImplPhoneInterruptMood = -5;
static constexpr i32 skImplPhoneInterruptIrritation = 15;

// how long someone who interrupted has to become known to be held against
static constexpr csim::CalendarDuration skImplPhoneInterrupterTime { 4u };

// returns how long the step takes
static
auto impl_phone_step_time(
	csim::CharacterPhoneStep const & step
) -> csim::CalendarDuration
{
	return (
		step.kind == csim::CharacterPhoneStepKind::Read
		? csim::skCharacterPhoneReadTime
		: csim::skCharacterPhoneWriteTime
	);
}

// returns true if the character is asleep or passed out
static
auto impl_phone_unconscious(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	return activity && csim::character_activity_unconscious(activity->kind);
}

// returns true if the character is taking part in a conversation
static
auto impl_phone_talking(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	return conversation && conversation->conversation.id != 0u;
}

// returns whoever greeted the character last tick, or null
static
auto impl_phone_greeter(
	entt::entity const character,
	csim::CalendarTimestamp const timestamp
) -> entt::entity
{
	if (timestamp.tick == 0u) { return entt::null; }
	csim::CalendarTimestamp const previous = (
		timestamp - csim::CalendarDuration { 1u }
	);
	for (csim::SpeechAction const & action : csim::speech_log_at(previous)) {
		bool const greets = (
			action.content.kind == csim::CommunicationKind::Greet
			&& action.addressee == character
			&& action.speaker != character
		);
		if (greets) { return action.speaker; }
	}
	return entt::null;
}

// queues a read of every channel holding something unread from someone else,
//   that isn't queued yet
static
auto impl_phone_queue_reads(
	csim::CharacterComponentComms & comms,
	entt::entity const character
) -> void
{
	for (csim::CommsChannel const channel : csim::comms_channels()) {
		if (!csim::comms_channel_member_contains(channel, character)) {
			continue;
		}
		bool const queued = std::ranges::any_of(
			comms.steps,
			[channel](csim::CharacterPhoneStep const & step) {
				return (
					step.kind == csim::CharacterPhoneStepKind::Read
					&& step.channel.id == channel.id
				);
			}
		);
		if (queued) { continue; }
		bool const unread = std::ranges::any_of(
			csim::comms_channel_unread(channel, character),
			[character](csim::CommsMessage const & message) {
				return message.sender != character;
			}
		);
		if (!unread) { continue; }
		comms.steps.emplace_back(
			csim::CharacterPhoneStep {
				.kind = csim::CharacterPhoneStepKind::Read,
				.channel = channel,
				.content = {},
				.replyTo = csim::skCommsMessageSentinel,
			}
		);
	}
}

// reads and reacts to every unread message in the channel, queuing replies
static
auto impl_phone_read(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms,
	csim::CommsChannel const channel,
	u32 const worker
) -> void
{
	csim::CommsMessage const * const base = (
		csim::comms_channel_messages(channel).ptr()
	);
	srat::slice<csim::CommsMessage const> const unread = (
		csim::comms_channel_read(channel, character)
	);
	for (csim::CommsMessage const & message : unread) {
		if (message.sender == character) { continue; }
		std::optional<csim::CharacterCommunicationReply> const reply = (
			csim::character_communication_react(
				csim::CharacterCommunicationReactInfo {
					.registry = readInfo.registry,
					.character = character,
					.content = message.content,
					.sender = message.sender,
					.medium = csim::CharacterCommunicationMedium::Channel,
					.senderPosition = {},
					.channel = channel,
					.message = (
						static_cast<csim::CommsMessageIndex>(&message - base)
					),
					.timestamp = readInfo.timestamp,
					.worldSeed = readInfo.worldSeed,
					.worker = worker,
				}
			)
		);
		if (!reply) { continue; }
		comms.steps.emplace_back(
			csim::CharacterPhoneStep {
				.kind = csim::CharacterPhoneStepKind::Write,
				.channel = channel,
				.content = reply->content,
				.replyTo = reply->replyTo,
			}
		);
	}
}

// moves the step under way on by a tick, and returns how it turned out
static
auto impl_phone_step_advance(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms,
	u32 const worker
) -> csim::CharacterPhoneOutcome
{
	entt::registry & registry = readInfo.registry;
	csim::CalendarTimestamp const now = readInfo.timestamp;

	// -- whatever ends the session
	if (impl_phone_unconscious(registry, character)) {
		return csim::CharacterPhoneOutcome::Unconscious;
	}
	bool const interrupted = (
		impl_phone_talking(registry, character)
		|| impl_phone_greeter(character, now) != entt::null
	);
	if (interrupted) { return csim::CharacterPhoneOutcome::Interrupted; }
	if (now >= comms.sessionEnd) {
		return csim::CharacterPhoneOutcome::TimedOut;
	}

	// -- the step under way, once it is done
	if (now < comms.stepDone) { return csim::CharacterPhoneOutcome::Pending; }
	csim::CharacterPhoneStep const step = comms.steps.front();
	if (!csim::comms_channel_valid(step.channel)) {
		return csim::CharacterPhoneOutcome::ChannelGone;
	}
	// -- anyone may write to an open channel
	bool const allowed = (
		csim::comms_channel_member_contains(step.channel, character)
		|| (
			step.kind == csim::CharacterPhoneStepKind::Write
			&& csim::comms_channel_open(step.channel)
		)
	);
	if (!allowed) { return csim::CharacterPhoneOutcome::NotMember; }
	switch (step.kind) {
		case csim::CharacterPhoneStepKind::Read:
			impl_phone_read(readInfo, character, comms, step.channel, worker);
			break;
		case csim::CharacterPhoneStepKind::Write:
			csim::comms_post(
				csim::CommsPostInfo {
					.channel = step.channel,
					.message = csim::CommsMessage {
						.content = step.content,
						.sender = character,
						.timestamp = now,
						.replyTo = step.replyTo,
					},
					.worker = worker,
				}
			);
			break;
	}
	return csim::CharacterPhoneOutcome::Done;
}

// puts the character out with whoever interrupted it, once it knows them
static
auto impl_phone_hold_interrupter(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms
) -> void
{
	if (comms.interrupter == entt::null) { return; }
	auto * const memory = (
		readInfo.registry.try_get<csim::CharacterComponentMemory>(character)
	);
	std::optional<csim::MemoryPersona> const persona = (
		memory
		? memory->personas().believedPersona(comms.interrupter)
		: std::nullopt
	);
	if (persona) {
		memory->irritate(
			*persona,
			skImplPhoneInterruptIrritation,
			csim::MemoryAction::Interruption,
			readInfo.timestamp
		);
		comms.interrupter = entt::null;
		return;
	}

	// -- or forget about it
	bool const late = (
		readInfo.timestamp >= comms.interruptedAt + skImplPhoneInterrupterTime
	);
	if (late) { comms.interrupter = entt::null; }
}

// schedules the next check of the character's channels
static
auto impl_phone_next_check(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms
) -> void
{
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = readInfo.worldSeed,
			.time = readInfo.timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = csim::hash_tag("comms-check"),
		}
	);
	u32 const interval = (
		stream.nextU32Range(
			skImplCommsCheckIntervalMin,
			skImplCommsCheckIntervalMax + 1u
		)
	);

	// -- much less often at work
	auto const * const activity = (
		readInfo.registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const working = (
		activity && activity->kind == csim::CharacterActivityKind::Working
	);
	u32 const scale = working ? skImplCommsWorkingScale : 1u;
	comms.nextCheck = (
		readInfo.timestamp + csim::CalendarDuration { interval * scale }
	);
}

// moves the messages other systems asked for onto the phone
static
auto impl_phone_take_outbox(csim::CharacterComponentComms & comms) -> void
{
	comms.steps.insert(
		comms.steps.end(),
		comms.outbox.begin(),
		comms.outbox.end()
	);
	comms.outbox.clear();
}

// takes the phone out to read what is unread and write what it wants to, if
//   there is any of either
static
auto impl_phone_start(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms
) -> void
{
	entt::registry & registry = readInfo.registry;
	csim::CalendarTimestamp const now = readInfo.timestamp;

	// -- not while asleep, talking or robbing
	if (impl_phone_unconscious(registry, character)) { return; }
	if (impl_phone_talking(registry, character)) { return; }
	auto const * const activity = (
		registry.try_get<csim::CharacterComponentActivity>(character)
	);
	bool const robbing = (
		activity && activity->kind == csim::CharacterActivityKind::Robbing
	);
	if (robbing) { return; }

	// -- write what it was asked to first, then read anything unread
	impl_phone_take_outbox(comms);
	impl_phone_queue_reads(comms, character);

	// -- and message a contact now and then, or invite one out
	std::optional<csim::CharacterContact> const contact = (
		csim::character_contact_chat_pick(
			registry,
			character,
			now,
			readInfo.worldSeed
		)
	);
	std::optional<csim::CharacterContactInvite> const invite = (
		contact
		? std::nullopt
		: csim::character_contact_invite_pick(
			registry,
			character,
			now,
			readInfo.worldSeed
		)
	);
	if (invite) {
		comms.steps.emplace_back(
			csim::CharacterPhoneStep {
				.kind = csim::CharacterPhoneStepKind::Write,
				.channel = invite->contact.channel,
				.content = {
					.kind = csim::CommunicationKind::Invitation,
					.plan = invite->plan,
				},
				.replyTo = csim::skCommsMessageSentinel,
			}
		);
	}
	if (contact) {
		comms.steps.emplace_back(
			csim::CharacterPhoneStep {
				.kind = csim::CharacterPhoneStepKind::Write,
				.channel = contact->channel,
				.content = {
					.kind = csim::CommunicationKind::SmallTalk,
					.plan = {},
				},
				.replyTo = csim::skCommsMessageSentinel,
			}
		);
	}

	// -- nothing to do on it
	if (comms.steps.empty()) {
		impl_phone_next_check(readInfo, character, comms);
		return;
	}
	comms.sessionEnd = now + csim::skCharacterPhoneSessionMax;
	comms.stepDone = now + impl_phone_step_time(comms.steps.front());
	comms.tally.sessions += 1u;
}

// moves the character's session on by a tick, putting the phone away once
//   there is nothing left to do
static
auto impl_phone_session(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	csim::CharacterComponentComms & comms,
	u32 const worker
) -> void
{
	comms.tally.ticks += 1u;
	impl_phone_take_outbox(comms);
	csim::CharacterPhoneOutcome const outcome = (
		impl_phone_step_advance(readInfo, character, comms, worker)
	);
	if (outcome == csim::CharacterPhoneOutcome::Pending) { return; }
	comms.outcome = outcome;

	// -- tally, and drop what can't be done anymore
	csim::CharacterPhoneTally & tally = comms.tally;
	bool ended = false;
	switch (outcome) {
		case csim::CharacterPhoneOutcome::Pending:
			return;
		case csim::CharacterPhoneOutcome::Done: {
			bool const read = (
				comms.steps.front().kind == csim::CharacterPhoneStepKind::Read
			);
			tally.reads += read ? 1u : 0u;
			tally.writes += read ? 0u : 1u;
			comms.steps.erase(comms.steps.begin());
			break;
		}
		case csim::CharacterPhoneOutcome::ChannelGone:
		case csim::CharacterPhoneOutcome::NotMember:
			tally.failures += 1u;
			comms.steps.erase(comms.steps.begin());
			break;
		case csim::CharacterPhoneOutcome::Interrupted: {
			tally.interruptions += 1u;
			entt::entity const greeter = (
				impl_phone_greeter(character, readInfo.timestamp)
			);
			if (greeter != entt::null) {
				csim::character_mood_shift(
					readInfo.registry,
					character,
					skImplPhoneInterruptMood
				);
				comms.interrupter = greeter;
				comms.interruptedAt = readInfo.timestamp;
			}
			ended = true;
			break;
		}
		case csim::CharacterPhoneOutcome::Unconscious:
			ended = true;
			break;
		case csim::CharacterPhoneOutcome::TimedOut:
			tally.timeouts += 1u;
			ended = true;
			break;
	}
	if (ended) { comms.steps.clear(); }

	// -- read whatever came in meanwhile
	if (!ended && comms.steps.empty()) {
		impl_phone_queue_reads(comms, character);
	}

	// -- on to the next step, or put the phone away
	if (!comms.steps.empty()) {
		comms.stepDone = (
			readInfo.timestamp + impl_phone_step_time(comms.steps.front())
		);
		return;
	}
	impl_phone_next_check(readInfo, character, comms);
}

auto csim::character_phone_send(
	entt::registry & registry,
	entt::entity const character,
	CommsChannel const channel,
	CommunicationContent const & content
) -> bool
{
	auto * const comms = registry.try_get<CharacterComponentComms>(character);
	if (!comms) { return false; }
	comms->outbox.emplace_back(
		CharacterPhoneStep {
			.kind = CharacterPhoneStepKind::Write,
			.channel = channel,
			.content = content,
			.replyTo = skCommsMessageSentinel,
		}
	);
	return true;
}

auto csim::character_phone_busy(
	entt::registry const & registry,
	entt::entity const character
) -> bool
{
	auto const * const comms = (
		registry.try_get<CharacterComponentComms>(character)
	);
	return comms && !comms->steps.empty();
}

auto csim::character_phone_sight_percent(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	return (
		character_phone_busy(registry, character)
		? skCharacterPhoneSightPercent
		: 100
	);
}

auto csim::character_phone_hearing_percent(
	entt::registry const & registry,
	entt::entity const character
) -> i32
{
	return (
		character_phone_busy(registry, character)
		? skCharacterPhoneHearingPercent
		: 100
	);
}

auto csim::characters_comms_read(
	CharactersCommsReadInfo const & readInfo
) -> void
{
	entt::registry & registry = readInfo.registry;
	auto & comms = registry.storage<CharacterComponentComms>();
	entt::entity const * const characters = comms.data();

	executor_parallel_for(
		readInfo.executor,
		static_cast<u32>(comms.size()),
		[&](u32 const begin, u32 const end, u32 const worker) {
			for (u32 index = begin; index < end; ++index) {
				// a character only writes its own state and read cursors
				entt::entity const character = characters[index];
				CharacterComponentComms & component = comms.get(character);
				impl_phone_hold_interrupter(readInfo, character, component);

				// -- on the phone, or taking it out when due
				if (!component.steps.empty()) {
					impl_phone_session(readInfo, character, component, worker);
					continue;
				}
				bool const due = (
					readInfo.timestamp >= component.nextCheck
					|| !component.outbox.empty()
				);
				if (!due) { continue; }
				impl_phone_start(readInfo, character, component);
			}
		}
	);
}

auto csim::characters_comms_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	// channel read cursors live with the comms messages
	// being interrupted on the phone is found from conversations and greetings
	srat::array<ScheduleSection, 16> const sections {{
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentComms>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CommsChannel>(),
		schedule_section_append<CommsMessage>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-comms-read",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_comms_read(
					CharactersCommsReadInfo {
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
