#include <sim/character-contacts.hpp>

#include <sim/bond.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appointment.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-outing.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-romance.hpp>
#include <sim/communication-content.hpp>
#include <sim/lore.hpp>
#include <sim/person.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>
#include <sim/venue.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <string>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how much someone has to like or fancy another before asking for their
//   contact, and how likely it asks on a turn, at middling sociability
static constexpr i32 skImplContactAskLeast = 30;
static constexpr f32 skImplContactAskChance = 0.15f;

// how likely it asks on a turn with someone it is flirting with or seeing
static constexpr f32 skImplContactAskSmitten = 0.6f;

// familiarity, out of 100, it takes to ask at all
static constexpr u32 skImplContactAskFamiliar = 5u;

// days before asking the same person again
static constexpr u64 skImplContactAskAgainDays = 3u;

// how willing someone has to be to give its contact
static constexpr i32 skImplContactWillingLeast = 15;

// how likely a check of the channels ends in messaging a contact, at middling
//   sociability, and how well liked a contact has to be
static constexpr f32 skImplContactChatChance = 1.0f / 8.0f;
static constexpr i32 skImplContactChatLiking = 10;

// how likely a check of the channels ends in inviting a contact out, at
//   middling sociability, how well liked they have to be, and how long
//   before inviting the same one again
static constexpr f32 skImplContactInviteChance = 1.0f / 24.0f;
static constexpr i32 skImplContactInviteLeast = 25;
static constexpr u64 skImplContactInviteAgainDays = 1u;

// how willing someone has to be to go out with a contact
static constexpr i32 skImplContactAcceptLeast = 15;

// what agreeing to meet does to both, and being turned down to the inviter,
//   at its most tolerant
static constexpr i32 skImplContactMeetLiking = 3;
static constexpr i32 skImplContactDeclinedLiking = 2;

// how much two contacts have to like each other, and how well they have to
//   know each other, to be friends, and how little liking ends it
static constexpr i32 skImplContactFriendLiking = 35;
static constexpr u32 skImplContactFriendFamiliar = 20u;
static constexpr i32 skImplContactFriendLost = 5;

// hour of the night friendships are settled
static constexpr u64 skImplContactFriendHour = 4u;

// what being given a contact does, to the one asking and the one giving
static constexpr i32 skImplContactGivenLiking = 6;
static constexpr i32 skImplContactGivenAttraction = 5;
static constexpr i32 skImplContactGaveLiking = 3;
static constexpr i32 skImplContactGaveAttraction = 3;

// what being turned down does to the one asking, at its most forgiving, and
//   how much more the less tolerant and patient it is
static constexpr i32 skImplContactRefusedLiking = 4;
static constexpr i32 skImplContactRefusedAttraction = 10;

struct ImplContactFeelings {
	i32 liking;
	i32 attraction;
	i32 respect;
	i32 fear;
	i32 irritation;
	u32 familiar;
};

// returns what the character feels for the other, all neutral if it doesn't
//   know them
[[nodiscard]]
static
auto impl_contact_feelings(
	csim::CharacterComponentMemory const & memory,
	csim::MemoryPersona const persona
) -> ImplContactFeelings
{
	csim::MemoryTieTable const & ties = memory.ties();
	csim::MemoryPersona const self = csim::skMemoryPersonaSelf;
	return ImplContactFeelings {
		.liking = memory.liking(persona),
		.attraction = (
			ties.strength(self, persona, csim::MemoryTieKind::Attraction)
		),
		.respect = ties.strength(self, persona, csim::MemoryTieKind::Respect),
		.fear = ties.strength(self, persona, csim::MemoryTieKind::Fear),
		.irritation = memory.irritation(persona),
		.familiar = csim::memory_persona_familiarity_percent(
			memory.personas().data(persona).familiarity
		),
	};
}

// returns how much the character wants the other's contact
[[nodiscard]]
static
auto impl_contact_desire(ImplContactFeelings const & feelings) -> i32
{
	return (
		feelings.liking
		+ std::max(feelings.attraction, 0)
		+ feelings.respect / 2
		- feelings.irritation
	);
}

// returns true if the two live together, and share a household chat
[[nodiscard]]
static
auto impl_contact_housemates(
	entt::registry const & registry,
	entt::entity const a,
	entt::entity const b
) -> bool
{
	auto const * const x = (
		registry.try_get<csim::CharacterComponentHousehold>(a)
	);
	auto const * const y = (
		registry.try_get<csim::CharacterComponentHousehold>(b)
	);
	return x && y && x->household.id == y->household.id;
}

static
auto impl_contact_tie(
	csim::CharacterComponentMemory & memory,
	csim::MemoryPersona const persona,
	csim::MemoryTieKind const kind,
	i32 const change,
	csim::MemoryAction const why,
	csim::CalendarTimestamp const now
) -> void
{
	if (change == 0) { return; }
	memory.tiesMut().change(
		csim::skMemoryPersonaSelf,
		persona,
		kind,
		csim::MemoryTieReason {
			.action = why,
			.change = static_cast<i8>(change),
			.source = csim::skMemoryPersonaSelf,
			.timestamp = now,
		}
	);
}

// lets the asker and the one asked think differently of each other for the
//   answer
static
auto impl_contact_answered(
	entt::registry & registry,
	entt::entity const asker,
	entt::entity const asked,
	bool const given,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const askerMemory = (
		registry.try_get<csim::CharacterComponentMemory>(asker)
	);
	auto * const askedMemory = (
		registry.try_get<csim::CharacterComponentMemory>(asked)
	);
	if (!askerMemory || !askedMemory) { return; }
	std::optional<csim::MemoryPersona> const toAsked = (
		askerMemory->personas().believedPersona(asked)
	);
	std::optional<csim::MemoryPersona> const toAsker = (
		askedMemory->personas().believedPersona(asker)
	);
	using Kind = csim::MemoryTieKind;
	using Action = csim::MemoryAction;
	bool const askerFancies = (
		toAsked
		&& askerMemory->ties().strength(
			csim::skMemoryPersonaSelf,
			*toAsked,
			Kind::Attraction
		) > 0
	);
	bool const romance = (
		csim::character_romance_possible(registry, asker, asked)
	);

	// -- glad to have it, and flattered to be asked
	if (given) {
		if (toAsked) {
			impl_contact_tie(
				*askerMemory,
				*toAsked,
				Kind::Liking,
				skImplContactGivenLiking,
				Action::ContactShared,
				now
			);
			if (askerFancies) {
				impl_contact_tie(
					*askerMemory,
					*toAsked,
					Kind::Attraction,
					skImplContactGivenAttraction,
					Action::ContactShared,
					now
				);
			}
		}
		if (toAsker) {
			impl_contact_tie(
				*askedMemory,
				*toAsker,
				Kind::Liking,
				skImplContactGaveLiking,
				Action::ContactShared,
				now
			);
			if (romance) {
				impl_contact_tie(
					*askedMemory,
					*toAsker,
					Kind::Attraction,
					skImplContactGaveAttraction,
					Action::ContactShared,
					now
				);
			}
		}
		return;
	}

	// -- stung by the refusal, the more so the less tolerant, and irritated
	//   the more so the less patient
	if (toAsked) {
		csim::CharacterPersonality const own = (
			csim::character_personality_base(registry, asker)
		);
		i32 const stung = (
			skImplContactRefusedLiking + (100 - own.tolerance) / 10
		);
		impl_contact_tie(
			*askerMemory,
			*toAsked,
			Kind::Liking,
			-stung,
			Action::Rebuff,
			now
		);
		if (askerFancies) {
			impl_contact_tie(
				*askerMemory,
				*toAsked,
				Kind::Attraction,
				-skImplContactRefusedAttraction,
				Action::Rebuff,
				now
			);
		}
		askerMemory->irritate(
			*toAsked,
			(100 - own.patience) / 8,
			Action::Rebuff,
			now
		);
	}

	// -- and the unsociable find being asked pushy
	if (toAsker) {
		csim::CharacterPersonality const own = (
			csim::character_personality_base(registry, asked)
		);
		i32 const pushy = std::max(0, 50 - own.sociability) / 8;
		impl_contact_tie(
			*askedMemory,
			*toAsker,
			Kind::Liking,
			-pushy,
			Action::Rebuff,
			now
		);
	}
}

// -----------------------------------------------------------------------------
// -- character contacts
// -----------------------------------------------------------------------------

auto csim::CharacterComponentContacts::find(
	entt::entity const other
) const -> CharacterContact const *
{
	auto const it = std::ranges::find(list, other, &CharacterContact::who);
	return it == list.end() ? nullptr : &*it;
}

auto csim::character_contacts_direct(
	entt::registry const & registry,
	entt::entity const character,
	CommsChannel const channel
) -> bool
{
	auto const * const contacts = (
		registry.try_get<CharacterComponentContacts>(character)
	);
	if (!contacts) { return false; }
	return std::ranges::any_of(
		contacts->list,
		[channel](CharacterContact const & contact) {
			return contact.channel.id == channel.id;
		}
	);
}

auto csim::character_contacts_add(
	entt::registry & registry,
	entt::entity const a,
	entt::entity const b,
	CalendarTimestamp const now
) -> void
{
	if (a == b) { return; }
	auto & contactsA = registry.get<csim::CharacterComponentContacts>(a);
	auto & contactsB = registry.get<csim::CharacterComponentContacts>(b);
	if (contactsA.find(b) || contactsB.find(a)) { return; }
	auto const label = [&](entt::entity const who) {
		auto const * const name = (
			registry.try_get<csim::CharacterComponentName>(who)
		);
		return name ? csim::character_name_text(name->value) : std::string {};
	};
	std::string const name = std::format("{} & {}", label(a), label(b));
	csim::CommsChannel const channel = csim::comms_channel_create(
		csim::CommsChannelCreateInfo {
			.name = name.c_str(),
			.kind = csim::CommsChannelKind::Direct,
		}
	);
	csim::comms_channel_member_add(channel, a);
	csim::comms_channel_member_add(channel, b);
	contactsA.list.emplace_back(
		csim::CharacterContact { .who = b, .channel = channel, .since = now }
	);
	contactsB.list.emplace_back(
		csim::CharacterContact { .who = a, .channel = channel, .since = now }
	);
}

auto csim::characters_contacts_clear(entt::registry & registry) -> void
{
	auto const view = registry.view<CharacterComponentContacts>();
	for (auto const [character, contacts] : view.each()) {
		// -- each channel once, by whichever of the two comes first
		for (CharacterContact const & contact : contacts.list) {
			if (contact.who < character) { continue; }
			if (!comms_channel_valid(contact.channel)) { continue; }
			comms_channel_destroy(contact.channel);
		}
		contacts.list.clear();
	}
}

auto csim::character_contact_ask_pick(
	CharacterGossipPickInfo const & pickInfo
) -> entt::entity
{
	entt::registry const & registry = pickInfo.registry;
	entt::entity const speaker = pickInfo.speaker;
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(speaker)
	);
	auto const * const contacts = (
		registry.try_get<CharacterComponentContacts>(speaker)
	);
	if (!memory || !contacts) { return entt::null; }

	// -- feels like asking, all the more so of someone it is flirting with
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(speaker),
			.tag = hash_tag("contact-ask"),
		}
	);
	f32 const sociable = (
		static_cast<f32>(character_personality(registry, speaker).sociability)
		/ 50.0f
	);
	PersonId const self = character_person(registry, speaker);
	bool const smitten = std::ranges::any_of(
		pickInfo.participants,
		[&](entt::entity const other) {
			if (other == speaker || contacts->find(other)) { return false; }
			PersonId const them = character_person(registry, other);
			if (!person_valid(self) || !person_valid(them)) { return false; }
			std::optional<Bond> const romance = (
				bond_find(self, them, BondKind::Romance)
			);
			return romance && romance_stage_current(romance->stage);
		}
	);
	f32 const chance = (
		smitten ? skImplContactAskSmitten : skImplContactAskChance * sociable
	);
	if (!stream.nextChance(chance)) { return entt::null; }

	// -- whoever it wants it from the most, not asked lately
	entt::entity best = entt::null;
	i32 bestDesire = skImplContactAskLeast - 1;
	u64 const today = calendar_day_index(pickInfo.timestamp);
	for (entt::entity const other : pickInfo.participants) {
		if (other == speaker || contacts->find(other)) { continue; }
		if (!registry.all_of<CharacterComponentContacts>(other)) { continue; }
		if (impl_contact_housemates(registry, speaker, other)) { continue; }
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(other)
		);
		if (!persona) { continue; }
		std::optional<CalendarTimestamp> const asked = (
			memory->whereabouts().askedAt(*persona, MemoryTopic::Contact)
		);
		bool const lately = (
			asked
			&& calendar_day_index(*asked) + skImplContactAskAgainDays > today
		);
		if (lately) { continue; }
		ImplContactFeelings const feelings = (
			impl_contact_feelings(*memory, *persona)
		);
		if (feelings.familiar < skImplContactAskFamiliar) { continue; }
		i32 const desire = impl_contact_desire(feelings);
		if (desire <= bestDesire) { continue; }
		best = other;
		bestDesire = desire;
	}
	return best;
}

auto csim::character_contact_willing(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const asker
) -> bool
{
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!memory) { return false; }
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(asker)
	);
	if (!persona) { return false; }
	ImplContactFeelings const feelings = (
		impl_contact_feelings(*memory, *persona)
	);
	CharacterPersonality const personality = (
		character_personality(registry, character)
	);
	i32 const willing = (
		feelings.liking
		+ std::max(feelings.attraction, 0) / 2
		+ feelings.respect / 3
		- feelings.fear / 2
		- feelings.irritation / 2
		+ (personality.sociability - 50) / 2
		+ static_cast<i32>(feelings.familiar) / 5
	);
	return willing >= skImplContactWillingLeast;
}

auto csim::character_contact_chat_pick(
	entt::registry const & registry,
	entt::entity const character,
	CalendarTimestamp const timestamp,
	u64 const worldSeed
) -> std::optional<CharacterContact>
{
	auto const * const contacts = (
		registry.try_get<CharacterComponentContacts>(character)
	);
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!contacts || !memory || contacts->list.empty()) {
		return std::nullopt;
	}

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = hash_tag("contact-chat"),
		}
	);
	f32 const sociable = (
		static_cast<f32>(character_personality(registry, character).sociability)
		/ 50.0f
	);
	if (!stream.nextChance(skImplContactChatChance * sociable)) {
		return std::nullopt;
	}

	// -- any of those liked enough, the better liked the likelier
	std::vector<CharacterContact> liked {};
	std::vector<u32> weights {};
	u32 total = 0u;
	for (CharacterContact const & contact : contacts->list) {
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(contact.who)
		);
		if (!persona) { continue; }
		i32 const desire = (
			impl_contact_desire(impl_contact_feelings(*memory, *persona))
		);
		if (desire < skImplContactChatLiking) { continue; }
		liked.emplace_back(contact);
		weights.emplace_back(static_cast<u32>(desire));
		total += static_cast<u32>(desire);
	}
	if (liked.empty()) { return std::nullopt; }
	u32 pick = stream.nextU32Range(0u, total);
	for (usize index = 0u; index < liked.size(); ++index) {
		if (pick < weights[index]) { return liked[index]; }
		pick -= weights[index];
	}
	return liked.back();
}

auto csim::character_contact_invite_pick(
	entt::registry const & registry,
	entt::entity const character,
	CalendarTimestamp const timestamp,
	u64 const worldSeed
) -> std::optional<CharacterContactInvite>
{
	auto const * const contacts = (
		registry.try_get<CharacterComponentContacts>(character)
	);
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!contacts || !memory || contacts->list.empty()) {
		return std::nullopt;
	}

	// -- feels like it
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = worldSeed,
			.time = timestamp.tick,
			.entity = entt::to_integral(character),
			.tag = hash_tag("contact-invite"),
		}
	);
	f32 const sociable = (
		static_cast<f32>(character_personality(registry, character).sociability)
		/ 50.0f
	);
	if (!stream.nextChance(skImplContactInviteChance * sociable)) {
		return std::nullopt;
	}

	// -- anyone liked enough, not invited lately, the better liked the likelier
	u64 const today = calendar_day_index(timestamp);
	std::vector<CharacterContact> liked {};
	std::vector<u32> weights {};
	u32 total = 0u;
	for (CharacterContact const & contact : contacts->list) {
		if (impl_contact_housemates(registry, character, contact.who)) {
			continue;
		}
		std::optional<MemoryPersona> const persona = (
			memory->personas().believedPersona(contact.who)
		);
		if (!persona) { continue; }
		i32 const desire = (
			impl_contact_desire(impl_contact_feelings(*memory, *persona))
		);
		if (desire < skImplContactInviteLeast) { continue; }
		srat::slice<CommsMessage const> const said = (
			comms_channel_messages(contact.channel)
		);
		bool const lately = std::ranges::any_of(
			said,
			[&](CommsMessage const & message) {
				return (
					message.sender == character
					&& message.content.kind == CommunicationKind::Invitation
					&& calendar_day_index(message.timestamp)
						+ skImplContactInviteAgainDays > today
				);
			}
		);
		if (lately) { continue; }
		liked.emplace_back(contact);
		weights.emplace_back(static_cast<u32>(desire));
		total += static_cast<u32>(desire);
	}
	if (liked.empty()) { return std::nullopt; }
	u32 pick = stream.nextU32Range(0u, total);
	usize chosen = liked.size() - 1u;
	for (usize index = 0u; index < liked.size(); ++index) {
		if (pick < weights[index]) {
			chosen = index;
			break;
		}
		pick -= weights[index];
	}

	// -- and somewhere to go together
	std::optional<CommunicationPlan> const plan = character_outing_invite_pick(
		CharacterOutingInvitePickInfo {
			.registry = registry,
			.speaker = character,
			.participantCount = 2u,
			.timestamp = timestamp,
			.worldSeed = worldSeed,
			.eager = true,
		}
	);
	if (!plan) { return std::nullopt; }
	return CharacterContactInvite { .contact = liked[chosen], .plan = *plan };
}

auto csim::character_contact_accepts(
	entt::registry const & registry,
	entt::entity const character,
	entt::entity const inviter
) -> bool
{
	auto const * const memory = (
		registry.try_get<CharacterComponentMemory>(character)
	);
	if (!memory) { return false; }
	std::optional<MemoryPersona> const persona = (
		memory->personas().believedPersona(inviter)
	);
	if (!persona) { return false; }
	i32 const willing = (
		impl_contact_desire(impl_contact_feelings(*memory, *persona))
		+ (character_personality(registry, character).sociability - 50) / 2
	);
	return willing >= skImplContactAcceptLeast;
}

auto csim::characters_contacts_exchange(
	CharactersContactsInfo const & contactsInfo
) -> void
{
	if (contactsInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = contactsInfo.registry;
	CalendarTimestamp const previous = (
		contactsInfo.timestamp - CalendarDuration { 1u }
	);

	// -- last tick's answers, in log order
	for (SpeechAction const & action : speech_log_at(previous)) {
		if (action.content.kind != CommunicationKind::Answer) { continue; }
		if (action.content.question.topic != MemoryTopic::Contact) { continue; }
		entt::entity const asked = action.speaker;
		entt::entity const asker = action.addressee;
		bool const valid = (
			registry.valid(asked)
			&& registry.valid(asker)
			&& registry.all_of<CharacterComponentContacts>(asked)
			&& registry.all_of<CharacterComponentContacts>(asker)
		);
		if (!valid) { continue; }
		bool const given = (
			action.content.question.answer == CommunicationAnswer::Told
		);
		if (given) {
			character_contacts_add(
				registry,
				asker,
				asked,
				contactsInfo.timestamp
			);
		}
		impl_contact_answered(
			registry,
			asker,
			asked,
			given,
			contactsInfo.timestamp
		);
	}
}

// settles a meeting the invitee agreed to
static
auto impl_contact_meet_agreed(
	entt::registry & registry,
	entt::entity const inviter,
	entt::entity const invitee,
	csim::CommunicationPlan const & plan,
	csim::CalendarTimestamp const now
) -> void
{
	// -- seats, if there are any left
	srat::slice<csim::Venue const> const live = csim::venues();
	auto const venue = std::ranges::find_if(
		live,
		[&](csim::Venue const candidate) {
			return csim::venue_info(candidate).region == plan.region;
		}
	);
	if (venue != live.end()) {
		[[maybe_unused]] bool const booked = csim::venue_book(
			*venue,
			csim::VenueBooking {
				.start = plan.start,
				.end = plan.end,
				.seats = 2u,
			}
		);
	}

	// -- the inviter goes unless something firm came up, and expects the
	//   other there
	csim::character_appointment_add(
		csim::CharacterAppointment {
			.region = plan.region,
			.start = plan.start,
			.length = plan.end - plan.start,
			.people = { inviter, invitee },
		}
	);
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(inviter);
	if (!agenda.overlapsFirm(plan.start, plan.end)) {
		agenda.clearCasual(plan.start, plan.end);
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Meet,
				.region = plan.region,
				.start = plan.start,
				.end = plan.end,
			}
		);
		SRAT_ASSERT(added);
	}

	// -- glad of it, both of them
	std::array<std::pair<entt::entity, entt::entity>, 2> const pairs {{
		{ inviter, invitee },
		{ invitee, inviter },
	}};
	for (auto const & [from, to] : pairs) {
		auto * const memory = (
			registry.try_get<csim::CharacterComponentMemory>(from)
		);
		if (!memory) { continue; }
		std::optional<csim::MemoryPersona> const persona = (
			memory->personas().believedPersona(to)
		);
		if (!persona) { continue; }
		impl_contact_tie(
			*memory,
			*persona,
			csim::MemoryTieKind::Liking,
			skImplContactMeetLiking,
			csim::MemoryAction::Invited,
			now
		);
	}
}

// lets the inviter mind being turned down, the more so the less tolerant
static
auto impl_contact_meet_declined(
	entt::registry & registry,
	entt::entity const inviter,
	entt::entity const invitee,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(inviter)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(invitee)
	);
	if (!persona) { return; }
	csim::CharacterPersonality const own = (
		csim::character_personality_base(registry, inviter)
	);
	impl_contact_tie(
		*memory,
		*persona,
		csim::MemoryTieKind::Liking,
		-(skImplContactDeclinedLiking + (100 - own.tolerance) / 25),
		csim::MemoryAction::Rebuff,
		now
	);
}

auto csim::characters_contacts_meet(
	CharactersContactsInfo const & contactsInfo
) -> void
{
	if (contactsInfo.timestamp.tick == 0u) { return; }
	entt::registry & registry = contactsInfo.registry;
	CalendarTimestamp const previous = (
		contactsInfo.timestamp - CalendarDuration { 1u }
	);

	// -- every channel between contacts once, by whichever comes first
	struct Reply {
		entt::entity inviter;
		entt::entity invitee;
		CommunicationContent content;
	};
	std::vector<Reply> replies {};
	auto const view = registry.view<CharacterComponentContacts const>();
	for (auto const [character, contacts] : view.each()) {
		for (CharacterContact const & contact : contacts.list) {
			if (contact.who < character) { continue; }
			srat::slice<CommsMessage const> const said = (
				comms_channel_messages(contact.channel)
			);

			// -- last tick's replies, the newest messages being last
			for (usize index = said.size(); index > 0u; --index) {
				CommsMessage const & message = said[index - 1u];
				if (message.timestamp < previous) { break; }
				if (message.timestamp != previous) { continue; }
				bool const reply = (
					message.content.kind == CommunicationKind::Accept
					|| message.content.kind == CommunicationKind::Decline
				);
				if (!reply) { continue; }
				entt::entity const invitee = message.sender;
				bool const mine = invitee == character;
				replies.emplace_back(
					Reply {
						.inviter = mine ? contact.who : character,
						.invitee = invitee,
						.content = message.content,
					}
				);
			}
		}
	}

	// -- in a set order, so that seats go the same way every time
	std::ranges::sort(
		replies,
		[](Reply const & a, Reply const & b) {
			return (
				std::pair { a.inviter, a.invitee }
				< std::pair { b.inviter, b.invitee }
			);
		}
	);
	for (Reply const & reply : replies) {
		bool const valid = (
			registry.valid(reply.inviter) && registry.valid(reply.invitee)
		);
		if (!valid) { continue; }
		if (reply.content.kind == CommunicationKind::Decline) {
			impl_contact_meet_declined(
				registry,
				reply.inviter,
				reply.invitee,
				contactsInfo.timestamp
			);
			continue;
		}
		if (reply.content.plan.start <= contactsInfo.timestamp) { continue; }
		impl_contact_meet_agreed(
			registry,
			reply.inviter,
			reply.invitee,
			reply.content.plan,
			contactsInfo.timestamp
		);
	}
}

// returns true if the two are something closer than friends, family or
//   lovers
[[nodiscard]]
static
auto impl_contact_closer(
	csim::PersonId const a,
	csim::PersonId const b
) -> bool
{
	std::optional<csim::Bond> const romance = (
		csim::bond_find(a, b, csim::BondKind::Romance)
	);
	return (
		csim::bond_find(a, b, csim::BondKind::Parent)
		|| csim::bond_find(b, a, csim::BondKind::Parent)
		|| csim::bond_find(a, b, csim::BondKind::Sibling)
		|| (romance && csim::romance_stage_current(romance->stage))
	);
}

// returns how much the one likes the other and how well it knows them, if
//   it knows them at all
[[nodiscard]]
static
auto impl_contact_regard(
	entt::registry const & registry,
	entt::entity const from,
	entt::entity const to
) -> std::optional<std::pair<i32, u32>>
{
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(from)
	);
	if (!memory) { return std::nullopt; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(to)
	);
	if (!persona) { return std::nullopt; }
	ImplContactFeelings const feelings = (
		impl_contact_feelings(*memory, *persona)
	);
	return std::pair { feelings.liking, feelings.familiar };
}

// lets the one believe it is friends with the other, or no longer
static
auto impl_contact_friend_believe(
	entt::registry & registry,
	entt::entity const from,
	entt::entity const to,
	bool const friends,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(from)
	);
	if (!memory) { return; }
	std::optional<csim::MemoryPersona> const persona = (
		memory->personas().believedPersona(to)
	);
	if (!persona) { return; }
	if (!friends) {
		memory->bondsMut().disbelieve(
			csim::skMemoryPersonaSelf,
			*persona,
			csim::BondKind::Friend
		);
		return;
	}
	memory->bondsMut().believe(
		csim::MemoryBondBelief {
			.a = csim::skMemoryPersonaSelf,
			.b = *persona,
			.kind = csim::BondKind::Friend,
			.source = csim::skMemoryPersonaSelf,
			.confidence = 100u,
			.timestamp = now,
		}
	);
}

auto csim::character_friendship_update(
	entt::registry & registry,
	entt::entity const a,
	entt::entity const b,
	CalendarTimestamp const now
) -> void
{
	PersonId const self = character_person(registry, a);
	PersonId const other = character_person(registry, b);
	if (!person_valid(self) || !person_valid(other) || self == other) {
		return;
	}
	std::optional<std::pair<i32, u32>> const mine = (
		impl_contact_regard(registry, a, b)
	);
	std::optional<std::pair<i32, u32>> const theirs = (
		impl_contact_regard(registry, b, a)
	);
	if (!mine || !theirs) { return; }
	i32 const liking = std::min(mine->first, theirs->first);
	u32 const familiar = std::min(mine->second, theirs->second);
	bool const already = bond_find(self, other, BondKind::Friend).has_value();

	// -- close enough now, unless they are family or lovers already
	bool const become = (
		!already
		&& !impl_contact_closer(self, other)
		&& liking >= skImplContactFriendLiking
		&& familiar >= skImplContactFriendFamiliar
	);
	if (become) {
		bond_set(
			BondSetInfo {
				.a = self,
				.b = other,
				.kind = BondKind::Friend,
				.timestamp = now,
			}
		);
	}

	// -- or not any more
	bool const lost = already && liking < skImplContactFriendLost;
	if (lost) { bond_end(self, other, BondKind::Friend); }
	if (!become && !lost) { return; }
	lore_record(
		LoreRecordInfo {
			.kind = become ? LoreKind::Befriended : LoreKind::FellOut,
			.actors = { self, other, skPersonIdSentinel },
			.timestamp = now,
		}
	);
	impl_contact_friend_believe(registry, a, b, become, now);
	impl_contact_friend_believe(registry, b, a, become, now);
}

auto csim::characters_contacts_friendships(
	CharactersContactsInfo const & contactsInfo
) -> void
{
	// -- once a night
	CalendarTimestamp const now = contactsInfo.timestamp;
	u64 const hour = calendar_hours(skImplContactFriendHour).ticks;
	if (now.tick % skCalendarTicksPerDay != hour) { return; }
	entt::registry & registry = contactsInfo.registry;

	// -- every pair of contacts once
	std::vector<std::pair<entt::entity, entt::entity>> pairs {};
	auto const view = registry.view<CharacterComponentContacts const>();
	for (auto const [character, contacts] : view.each()) {
		for (CharacterContact const & contact : contacts.list) {
			if (contact.who < character) { continue; }
			pairs.emplace_back(character, contact.who);
		}
	}
	for (auto const & [a, b] : pairs) {
		character_friendship_update(registry, a, b, now);
	}
}

auto csim::characters_contacts_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 6> const sections {{
		schedule_section_read<SpeechAction>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_read<CharacterComponentName>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentContacts>(),
		schedule_section_write<CommsChannel>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-contacts-exchange",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_contacts_exchange(
					CharactersContactsInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- meetings agreed over messages
	srat::array<ScheduleSection, 8> const meetSections {{
		schedule_section_read<CommsChannel>(),
		schedule_section_read<CommsMessage>(),
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<CharacterComponentPersonality>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<CharacterAppointment>(),
		schedule_section_write<Venue>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-contacts-meet",
			.sections = { meetSections.ptr(), meetSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_contacts_meet(
					CharactersContactsInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);

	// -- friendships, once a night
	srat::array<ScheduleSection, 4> const friendSections {{
		schedule_section_read<CharacterComponentContacts>(),
		schedule_section_read<CharacterComponentPerson>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<Bond>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-contacts-friendships",
			.sections = { friendSections.ptr(), friendSections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				characters_contacts_friendships(
					CharactersContactsInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
					}
				);
			},
		}
	);
}
