#include <sim/character-contacts.hpp>

#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-name.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-romance.hpp>
#include <sim/communication-content.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>

#include <algorithm>
#include <format>
#include <string>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how much someone has to like or fancy another before asking for their
//   contact, and how likely it asks on a turn, at middling sociability
static constexpr i32 skImplContactAskLeast = 30;
static constexpr f32 skImplContactAskChance = 0.15f;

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
		csim::CommsChannelCreateInfo { .name = name.c_str() }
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

	// -- feels like asking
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
	if (!stream.nextChance(skImplContactAskChance * sociable)) {
		return entt::null;
	}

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
}
