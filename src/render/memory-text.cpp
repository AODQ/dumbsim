#include <render/memory-text.hpp>

#include <sim/character-name.hpp>

#include <format>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// returns the people joined by the action, in role order
static
auto impl_memory_sentence(
	csim::MemoryAction const action,
	std::vector<std::string> const & people
) -> std::string
{
	std::string text {};
	if (people.size() == 1u) {
		return std::format(
			"{} {}",
			people[0],
			csim::render_memory_action_text(action)
		);
	}
	for (usize index = 0u; index < people.size(); ++index) {
		if (index == 1u) {
			text += std::format(" {} ", csim::render_memory_action_text(action));
		}
		if (index > 1u) { text += " and "; }
		text += people[index];
	}
	return text;
}

// -----------------------------------------------------------------------------
// -- memory text
// -----------------------------------------------------------------------------

auto csim::render_traits_text(CharacterTraits const & traits) -> std::string
{
	auto const name = [&](CharacterTrait const trait) {
		return character_trait_value_name(trait, traits.get(trait));
	};

	// -- what stands out about the body, leaving out what doesn't
	std::string text { "a" };
	u32 const height = traits.get(CharacterTrait::Height);
	u32 const weight = traits.get(CharacterTrait::Weight);
	if (height != 0u && height != 3u) {
		text += std::format(" {}", name(CharacterTrait::Height));
	}
	if (weight != 0u && weight != 3u) {
		text += std::format(" {}", name(CharacterTrait::Weight));
	}
	if (traits.get(CharacterTrait::Posture) >= 3u) {
		text += std::format(" {}", name(CharacterTrait::Posture));
	}
	if (traits.get(CharacterTrait::Age) != 0u) {
		text += std::format(" {}", name(CharacterTrait::Age));
	}
	text += " stranger";
	if (text.starts_with("a older") || text.starts_with("a elderly")) {
		text.insert(1u, "n");
	}

	// -- hair, and anything on the face
	std::vector<std::string> features {};
	u32 const hair = traits.get(CharacterTrait::HairColor);
	u32 const length = traits.get(CharacterTrait::HairLength);
	bool const bald = length == 1u;
	if (bald) { features.emplace_back("a bald head"); }
	if (hair != 0u && !bald) {
		features.emplace_back(
			std::format(
				"{}{} hair",
				length == 4u ? "long " : "",
				name(CharacterTrait::HairColor)
			)
		);
	}
	for (
		CharacterTrait const trait
		: {
			CharacterTrait::Scar,
			CharacterTrait::Beard,
			CharacterTrait::Glasses,
			CharacterTrait::Hat,
		}
	) {
		// the first of each is not having any
		if (traits.get(trait) < 2u) { continue; }
		bool const several = (
			trait == CharacterTrait::Glasses || traits.get(trait) == 2u
		);
		bool const plain = trait == CharacterTrait::Beard && several;
		bool const article = trait != CharacterTrait::Glasses && !plain;
		features.emplace_back(
			std::format("{}{}", article ? "a " : "", name(trait))
		);
	}
	for (usize index = 0u; index < features.size(); ++index) {
		bool const last = index + 1u == features.size();
		char const * const joint = index == 0u ? " with " : last ? " and " : ", ";
		text += joint + features[index];
	}

	// -- and clothes
	if (traits.get(CharacterTrait::Top) != 0u) {
		text += std::format(" in {}", name(CharacterTrait::Top));
	}
	return text;
}

auto csim::render_memory_persona_text(
	MemoryPersonaTable const & table,
	MemoryPersona const persona
) -> std::string
{
	if (persona == skMemoryPersonaSelf) { return "me"; }
	if (persona == skMemoryPersonaSentinel) { return "someone"; }
	if (!table.valid(persona)) { return "forgotten"; }
	MemoryPersonaData const & data = table.data(persona);
	if (data.name) { return character_name_text(*data.name); }
	return std::format("stranger #{}", persona.index);
}

auto csim::render_memory_subject_text(
	MemoryPersonaTable const & table,
	MemorySubject const subject
) -> std::string
{
	if (subject.kind == MemorySubjectKind::Person) {
		return render_memory_persona_text(table, subject.persona);
	}
	switch (subject.kind) {
		case MemorySubjectKind::Person: break;
		case MemorySubjectKind::Place: {
			WorldSite const site { subject.id };
			if (!world_site_valid(site)) { return "somewhere gone"; }
			return std::string { world_site_name(site) };
		}
		case MemorySubjectKind::Faith:
			return std::string { faith_name(static_cast<Faith>(subject.id)) };
		case MemorySubjectKind::Team: {
			Team const team { subject.id };
			if (!team_valid(team)) { return "some team"; }
			return "the " + team_data(team).name;
		}
	}
	return "something";
}

auto csim::render_memory_action_text(
	MemoryAction const action
) -> std::string_view
{
	switch (action) {
		case MemoryAction::Conversation: return "talked with";
		case MemoryAction::Argument: return "argued with";
		case MemoryAction::Opinion: return "spoke about";
		case MemoryAction::Cohabitation: return "lives with";
		case MemoryAction::Friction: return "annoyed";
		case MemoryAction::Upbringing: return "was raised with";
		case MemoryAction::History: return "has a history with";
		case MemoryAction::ContactShared: return "swapped numbers with";
		case MemoryAction::Invited: return "made plans with";
		case MemoryAction::Flirt: return "flirted with";
		case MemoryAction::Proposal: return "proposed to";
		case MemoryAction::BreakUp: return "broke up with";
		case MemoryAction::Cheating: return "cheated on";
		case MemoryAction::Drunk: return "was completely wasted";
		case MemoryAction::PassedOut: return "passed out drunk";
		case MemoryAction::Stare: return "stared at";
		case MemoryAction::Stalk: return "was following";
		case MemoryAction::Prowl: return "was snooping around a house";
		case MemoryAction::Cult: return "is in a cult";
		case MemoryAction::Lie: return "lied to";
		case MemoryAction::Presence: return "was seen";
		case MemoryAction::Worship: return "worshipped with";
		case MemoryAction::Rebuff: return "brushed off";
		case MemoryAction::Interruption: return "was interrupted by";
		case MemoryAction::Banter: return "joked with";
		case MemoryAction::Taste: return "shares tastes with";
		case MemoryAction::Impression: return "met";
		case MemoryAction::StoodUp: return "stood up";
		case MemoryAction::Lateness: return "was late for work";
		case MemoryAction::Victory: return "beat";
		case MemoryAction::Defeat: return "lost to";
		case MemoryAction::Reconciliation: return "made up with";
		case MemoryAction::Punch: return "punched";
		case MemoryAction::Stab: return "stabbed";
		case MemoryAction::ShotWithGun: return "shot";
		case MemoryAction::Theft: return "stole from";
		case MemoryAction::BreakIn: return "broke in on";
	}
	return "did something to";
}

auto csim::render_memory_claim_text(
	MemoryClaim const & claim,
	MemoryPersonaTable const & table
) -> std::string
{
	std::vector<std::string> people {};
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		people.emplace_back(
			render_memory_persona_text(table, claim.actors[actor])
		);
	}
	return impl_memory_sentence(claim.action, people);
}

// returns how the person is described, where they come in the sentence
static
auto impl_memory_report_actor_text(
	csim::MemoryReportActor const & actor,
	u32 const role
) -> std::string
{
	switch (actor.kind) {
		case csim::MemoryReportActorKind::Unknown: return "someone";
		case csim::MemoryReportActorKind::Teller: return role == 0u ? "I" : "me";
		case csim::MemoryReportActorKind::Named:
			return csim::character_name_text(actor.name);
		case csim::MemoryReportActorKind::Looks: break;
	}

	return csim::render_traits_text(actor.looks);
}

auto csim::render_memory_report_text(
	MemoryReport const & report
) -> std::string
{
	std::vector<std::string> people {};
	for (u32 actor = 0u; actor < report.actorCount; ++actor) {
		people.emplace_back(
			impl_memory_report_actor_text(report.actors[actor], actor)
		);
	}
	return impl_memory_sentence(report.action, people);
}

// strength from which a feeling is a strong one
static constexpr i32 skImplMemoryTieStrong = 60;

auto csim::render_memory_tie_text(
	MemoryTieKind const kind,
	i32 const strength
) -> std::string_view
{
	if (kind == MemoryTieKind::Household) { return "lives with"; }
	if (kind == MemoryTieKind::Irritation) { return "is fed up with"; }
	if (kind == MemoryTieKind::Distrust) { return "doesn't believe"; }
	if (kind == MemoryTieKind::Fear) {
		bool const terrified = strength >= skImplMemoryTieStrong;
		return terrified ? "is terrified of" : "is wary of";
	}
	if (kind == MemoryTieKind::Attraction) {
		if (strength >= skImplMemoryTieStrong) { return "is smitten with"; }
		if (strength > 0) { return "fancies"; }
		if (strength <= -skImplMemoryTieStrong) { return "is repulsed by"; }
		return "is put off by";
	}
	if (kind == MemoryTieKind::Respect) {
		if (strength >= skImplMemoryTieStrong) { return "looks up to"; }
		if (strength > 0) { return "respects"; }
		if (strength <= -skImplMemoryTieStrong) { return "has contempt for"; }
		return "looks down on";
	}
	if (strength >= skImplMemoryTieStrong) { return "adores"; }
	if (strength > 0) { return "likes"; }
	if (strength <= -skImplMemoryTieStrong) { return "despises"; }
	return "dislikes";
}

auto csim::render_memory_opinion_text(
	MemoryReport const & report,
	CommunicationOpinion const & opinion
) -> std::string
{
	MemoryTieKind const kind = opinion.kind;
	bool const person = opinion.about.kind == MemorySubjectKind::Person;
	std::string const from = impl_memory_report_actor_text(report.actors[0], 0u);
	std::string const to = (
		person
		? impl_memory_report_actor_text(report.actors[1], 1u)
		: render_memory_subject_text({}, opinion.about)
	);
	std::string verb { render_memory_tie_text(kind, opinion.strength) };

	// -- "I like" rather than "I likes"
	bool const teller = (
		report.actors[0].kind == MemoryReportActorKind::Teller
	);
	if (teller && kind == MemoryTieKind::Household) { verb = "live with"; }
	if (teller && verb.ends_with('s')) { verb.pop_back(); }
	return std::format("{} {} {}", from, verb, to);
}

auto csim::render_memory_question_text(
	CommunicationContent const & content
) -> std::string
{
	CommunicationQuestion const & question = content.question;
	CalendarDate const date = calendar_date(content.report.timestamp);
	std::string const when = (
		std::format("{:02}:{:02}", date.hour, date.minute)
	);
	MemoryReportActor const & actor = content.report.actors[0];
	bool const about = actor.kind != MemoryReportActorKind::Unknown;

	// -- asking
	if (content.kind == CommunicationKind::Question) {
		switch (question.topic) {
			case MemoryTopic::FavoritePlace:
				return "what's your favorite place?";
			case MemoryTopic::FavoriteTeam:
				return "what's your favorite team?";
			case MemoryTopic::Faith:
				return "what do you believe in?";
			case MemoryTopic::Rumor:
				return "heard any rumors lately?";
			case MemoryTopic::Prowler:
				return "did you see anyone near my house?";
			case MemoryTopic::Address:
				return std::format(
					"do you know where {} lives?",
					impl_memory_report_actor_text(actor, 0u)
				);
			case MemoryTopic::Schedule:
				return std::format(
					"when is {} usually out?",
					impl_memory_report_actor_text(actor, 0u)
				);
			case MemoryTopic::Contact:
				return "can I get your number?";
			case MemoryTopic::Whereabouts:
				if (!about) { return "where were you at " + when + "?"; }
				return std::format(
					"where was {} at {}?",
					impl_memory_report_actor_text(actor, 0u),
					when
				);
		}
	}

	// -- giving a way to message, or not
	if (question.topic == MemoryTopic::Contact) {
		bool const given = question.answer == CommunicationAnswer::Told;
		return given ? "sure, here you go" : "I'd rather not";
	}

	// -- not answering
	if (question.answer == CommunicationAnswer::Refused) {
		return "that's none of your business";
	}
	bool const rumor = question.topic == MemoryTopic::Rumor;
	if (rumor) { return "not really"; }
	if (question.topic == MemoryTopic::Prowler) {
		bool const told = question.answer == CommunicationAnswer::Told;
		if (!told) { return question.lie ? "no, nobody (lie)" : "no, nobody"; }
		return std::format(
			"I saw {} {}",
			impl_memory_report_actor_text(actor, 1u),
			content.report.confidence > 50u ? "in your house" : "nearby"
		);
	}
	bool const told = question.answer == CommunicationAnswer::Told;
	if (told && question.topic == MemoryTopic::Address) {
		std::string const place = (
			content.report.site
			? render_memory_subject_text({}, *content.report.site)
			: "somewhere"
		);
		return std::format("they live at {}", place);
	}
	if (told && question.topic == MemoryTopic::Schedule) {
		CalendarDate const from = calendar_date(content.plan.start);
		CalendarDate const to = calendar_date(content.plan.end);
		return std::format(
			"they're out from {:02}:{:02} to {:02}:{:02}",
			from.hour,
			from.minute,
			to.hour,
			to.minute
		);
	}
	if (question.answer == CommunicationAnswer::Ignorant) {
		return "I don't know";
	}

	// -- or answering
	std::string const lie = question.lie ? " (lie)" : "";
	if (question.topic != MemoryTopic::Whereabouts) {
		return render_memory_subject_text({}, question.subject) + lie;
	}
	bool const teller = actor.kind == MemoryReportActorKind::Teller;
	std::string place = "out and about";
	if (content.report.site) {
		place = "at " + render_memory_subject_text({}, *content.report.site);
	}
	return std::format(
		"{} {} at {}{}",
		teller ? "I was" : impl_memory_report_actor_text(actor, 0u) + " was",
		place,
		when,
		lie
	);
}

auto csim::render_memory_reason_text(
	MemoryTieReason const & reason,
	MemoryPersonaTable const & table
) -> std::string
{
	// -- what
	std::string text {};
	switch (reason.action) {
		case MemoryAction::Conversation: text = "talked"; break;
		case MemoryAction::Argument: text = "argued"; break;
		case MemoryAction::Opinion: text = "was told so"; break;
		case MemoryAction::Cohabitation: text = "live together"; break;
		case MemoryAction::Friction: text = "got on nerves"; break;
		case MemoryAction::Upbringing: text = "raised that way"; break;
		case MemoryAction::History: text = "way back"; break;
		case MemoryAction::ContactShared: text = "swapped numbers"; break;
		case MemoryAction::Invited: text = "made plans"; break;
		case MemoryAction::Flirt: text = "flirting"; break;
		case MemoryAction::Proposal: text = "a proposal"; break;
		case MemoryAction::BreakUp: text = "a break-up"; break;
		case MemoryAction::Cheating: text = "cheating"; break;
		case MemoryAction::Drunk: text = "was wasted"; break;
		case MemoryAction::PassedOut: text = "passed out"; break;
		case MemoryAction::Stare: text = "kept staring"; break;
		case MemoryAction::Stalk: text = "followed someone"; break;
		case MemoryAction::Prowl: text = "snooped around"; break;
		case MemoryAction::Cult: text = "cult"; break;
		case MemoryAction::Lie: text = "lied"; break;
		case MemoryAction::Presence: text = "was there"; break;
		case MemoryAction::Worship: text = "seen at church"; break;
		case MemoryAction::Rebuff: text = "didn't want to talk"; break;
		case MemoryAction::Interruption: text = "interrupted texting"; break;
		case MemoryAction::Banter:
			text = (
				reason.change > 0
				? "liked something they said"
				: "didn't like something they said"
			);
			break;
		case MemoryAction::Taste:
			text = reason.change > 0 ? "likes the same" : "likes a rival";
			break;
		case MemoryAction::Impression: text = "first impression"; break;
		case MemoryAction::StoodUp: text = "didn't show up"; break;
		case MemoryAction::Lateness: text = "late for work"; break;
		case MemoryAction::Victory: text = "they won"; break;
		case MemoryAction::Defeat: text = "they lost"; break;
		case MemoryAction::Reconciliation: text = "made up"; break;
		case MemoryAction::Punch:
		case MemoryAction::Stab:
		case MemoryAction::ShotWithGun:
		case MemoryAction::Theft:
		case MemoryAction::BreakIn:
			text = render_memory_action_text(reason.action);
			break;
	}

	// -- who from
	if (reason.source == skMemoryPersonaSelf) { return text; }
	return std::format(
		"{}, by {}",
		text,
		render_memory_persona_text(table, reason.source)
	);
}

auto csim::render_memory_event_text(
	entt::registry const & registry,
	MemoryEvent const event
) -> std::string
{
	MemoryEventCreateInfo const & info = memory_event_info(event);
	std::vector<std::string> people {};
	for (u32 actor = 0u; actor < info.actorCount; ++actor) {
		entt::entity const entity = info.actors[actor];
		auto const * const name = (
			registry.valid(entity)
			? registry.try_get<CharacterComponentName>(entity)
			: nullptr
		);
		people.emplace_back(
			name
			? character_name_text(name->value)
			: std::format("entity {}", entt::to_integral(entity))
		);
	}
	std::string text = impl_memory_sentence(info.action, people);

	// -- what it was about
	entt::entity const person = info.topicPerson;
	auto const * const topic = (
		registry.valid(person)
		? registry.try_get<CharacterComponentName>(person)
		: nullptr
	);
	if (topic) {
		text += std::format(" about {}", character_name_text(topic->value));
	} else if (info.topic.kind != MemorySubjectKind::Person) {
		text += " about " + render_memory_subject_text({}, info.topic);
	}
	return text;
}

// -----------------------------------------------------------------------------
// -- memory truth
// -----------------------------------------------------------------------------

auto csim::render_memory_claim_mistaken(
	entt::registry const & registry,
	MemoryClaim const & claim,
	MemoryPersonaTable const & table,
	entt::entity const believer,
	MemoryEventCreateInfo const & truth
) -> bool
{
	for (u32 actor = 0u; actor < claim.actorCount; ++actor) {
		MemoryPersona const persona = claim.actors[actor];
		bool const self = persona == skMemoryPersonaSelf;
		if (!self && !table.valid(persona)) { continue; }
		entt::entity const really = truth.actors[actor];
		entt::entity const believed = (
			self ? believer : table.data(persona).believed
		);
		if (believed != entt::null) {
			if (believed != really) { return true; }
			continue;
		}

		// -- someone only heard of, by name
		std::optional<CharacterName> const known = table.data(persona).name;
		auto const * const name = (
			registry.valid(really)
			? registry.try_get<CharacterComponentName>(really)
			: nullptr
		);
		if (known && name && !(*known == name->value)) { return true; }
	}
	return false;
}
