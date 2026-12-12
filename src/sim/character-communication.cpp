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

// accepts an invitation that fits the agenda, declines otherwise
static
auto impl_communication_react_invitation(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> void
{
	// -- only someone else's plan that hasn't started yet
	if (reactInfo.medium != csim::CharacterCommunicationMedium::Channel) {
		return;
	}
	if (reactInfo.sender == reactInfo.character) { return; }
	csim::CommunicationPlan const plan = reactInfo.content.plan;
	if (plan.start <= reactInfo.timestamp) { return; }
	auto * const agenda = (
		reactInfo.registry.try_get<csim::CharacterComponentAgenda>(
			reactInfo.character
		)
	);
	if (!agenda) { return; }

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
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = reactInfo.channel,
			.message = csim::CommsMessage {
				.content = {
					.kind = (
						accept
						? csim::CommunicationKind::Accept
						: csim::CommunicationKind::Decline
					),
					.plan = plan,
				},
				.sender = reactInfo.character,
				.timestamp = reactInfo.timestamp,
				.replyTo = reactInfo.message,
			},
			.worker = reactInfo.worker,
		}
	);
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

// takes a message from a contact as some time spent with them
static
auto impl_communication_react_direct(
	csim::CharacterCommunicationReactInfo const & reactInfo
) -> void
{
	if (reactInfo.medium != csim::CharacterCommunicationMedium::Channel) {
		return;
	}
	bool const direct = csim::character_contacts_direct(
		reactInfo.registry,
		reactInfo.character,
		reactInfo.channel
	);
	if (!direct) { return; }
	auto * const memory = (
		reactInfo.registry.try_get<csim::CharacterComponentMemory>(
			reactInfo.character
		)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(reactInfo.sender)
	);
	if (!persona) { return; }
	memory->recordExchange(*persona, reactInfo.timestamp);
	memory->banter(
		*persona,
		skImplCommunicationDirectBanter,
		reactInfo.timestamp
	);
}

// -----------------------------------------------------------------------------
// -- character communication
// -----------------------------------------------------------------------------

auto csim::character_communication_react(
	CharacterCommunicationReactInfo const & reactInfo
) -> void
{
	switch (reactInfo.content.kind) {
		case CommunicationKind::MakeWay:
			impl_communication_react_make_way(reactInfo);
			return;
		case CommunicationKind::Invitation:
			impl_communication_react_invitation(reactInfo);
			return;
		case CommunicationKind::Hours:
			impl_communication_react_hours(reactInfo);
			return;
		case CommunicationKind::SmallTalk:
			impl_communication_react_direct(reactInfo);
			return;
		// -- no reaction yet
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
		case CommunicationKind::Announcement:
		case CommunicationKind::Response:
		case CommunicationKind::TransitLap:
			return;
	}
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

// reads and reacts to every unread message in the character's channels
static
auto impl_comms_read_channels(
	csim::CharactersCommsReadInfo const & readInfo,
	entt::entity const character,
	u32 const worker
) -> void
{
	for (csim::CommsChannel const channel : csim::comms_channels()) {
		if (!csim::comms_channel_member_contains(channel, character)) {
			continue;
		}
		csim::CommsMessage const * const base = (
			csim::comms_channel_messages(channel).ptr()
		);
		srat::slice<csim::CommsMessage const> const unread = (
			csim::comms_channel_read(channel, character)
		);
		for (csim::CommsMessage const & message : unread) {
			if (message.sender == character) { continue; }
			csim::character_communication_react(
				csim::CharacterCommunicationReactInfo {
					.registry = readInfo.registry,
					.character = character,
					.content = message.content,
					.sender = message.sender,
					.medium = csim::CharacterCommunicationMedium::Channel,
					.senderPosition = {},
					.channel = channel,
					.message = static_cast<csim::CommsMessageIndex>(&message - base),
					.timestamp = readInfo.timestamp,
					.worldSeed = readInfo.worldSeed,
					.worker = worker,
				}
			);
		}
	}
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
				// -- read channels when due
				// a character only writes its own state and read cursors
				entt::entity const character = characters[index];
				CharacterComponentComms & component = comms.get(character);
				if (readInfo.timestamp < component.nextCheck) { continue; }
				auto const * const activity = (
					registry.try_get<CharacterComponentActivity>(character)
				);
				bool const asleep = (
					activity
					&& character_activity_unconscious(activity->kind)
				);
				if (asleep) { continue; }
				impl_comms_read_channels(readInfo, character, worker);

				// -- and messages a contact now and then
				std::optional<CharacterContact> const contact = (
					character_contact_chat_pick(
						registry,
						character,
						readInfo.timestamp,
						readInfo.worldSeed
					)
				);
				// -- or invites one out
				std::optional<CharacterContactInvite> const invite = (
					contact
					? std::nullopt
					: character_contact_invite_pick(
						registry,
						character,
						readInfo.timestamp,
						readInfo.worldSeed
					)
				);
				if (invite) {
					comms_post(
						CommsPostInfo {
							.channel = invite->contact.channel,
							.message = CommsMessage {
								.content = {
									.kind = CommunicationKind::Invitation,
									.plan = invite->plan,
								},
								.sender = character,
								.timestamp = readInfo.timestamp,
								.replyTo = skCommsMessageSentinel,
							},
							.worker = worker,
						}
					);
				}
				if (contact) {
					comms_post(
						CommsPostInfo {
							.channel = contact->channel,
							.message = CommsMessage {
								.content = {
									.kind = CommunicationKind::SmallTalk,
									.plan = {},
								},
								.sender = character,
								.timestamp = readInfo.timestamp,
								.replyTo = skCommsMessageSentinel,
							},
							.worker = worker,
						}
					);
				}

				// -- schedule the next check
				SampleStream stream = SampleStream::create(
					SampleStreamCreateInfo {
						.worldSeed = readInfo.worldSeed,
						.time = readInfo.timestamp.tick,
						.entity = entt::to_integral(character),
						.tag = hash_tag("comms-check"),
					}
				);
				u32 const interval = (
					stream.nextU32Range(
						skImplCommsCheckIntervalMin,
						skImplCommsCheckIntervalMax + 1u
					)
				);
				component.nextCheck = (
					readInfo.timestamp + CalendarDuration { interval }
				);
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
	srat::array<ScheduleSection, 14> const sections {{
		schedule_section_read<Venue>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentIntoxication>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentMood>(),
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
