#include <sim/city-hall.hpp>

#include <admin/admin.hpp>

#include <sim/character-household.hpp>
#include <sim/character-name.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/household.hpp>
#include <sim/police.hpp>
#include <sim/world-site.hpp>

#include <algorithm>
#include <format>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace api = csim::api;

namespace
{
	struct ImplCityHallQuestion {
		u32 ticket;
		api::RecordsQuery query;
		u32 group;
		csim::CalendarTimestamp asked;
		bool answered { false };
	};

	struct ImplCityHallAnswer {
		api::RecordsAnswer answer;
		u32 group;
		bool taken { false };
	};

	struct ImplCityHallState {
		std::optional<csim::CityHallCreateInfo> hall {};
		std::vector<ImplCityHallQuestion> questions {};
		std::vector<ImplCityHallAnswer> answers {};
	};
}

static
auto impl_city_hall() -> ImplCityHallState &
{
	static ImplCityHallState sState {};
	return sState;
}

// most people a question about a name gives back
static constexpr usize skImplCityHallNamesMost = 3u;

static
auto impl_city_hall_name(
	entt::registry const & registry,
	entt::entity const character
) -> csim::CharacterName
{
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(character)
	);
	return name ? name->value : csim::CharacterName {};
}

// returns the id number of the character, the one on their id
static
auto impl_city_hall_id(entt::entity const character) -> api::IdNumber
{
	return csim::police_id_of(character);
}

// -----------------------------------------------------------------------------
// -- city hall
// -----------------------------------------------------------------------------

auto csim::city_hall_create(CityHallCreateInfo const & createInfo) -> void
{
	impl_city_hall().hall = createInfo;
}

auto csim::city_hall() -> CityHallCreateInfo const *
{
	ImplCityHallState const & state = impl_city_hall();
	return state.hall ? &*state.hall : nullptr;
}

auto csim::city_hall_clear() -> void
{
	impl_city_hall() = ImplCityHallState {};
	logic::admin_clear();
}

auto csim::city_hall_record(
	entt::registry const & registry,
	entt::entity const character
) -> api::Record
{
	api::Record record {
		.id = impl_city_hall_id(character),
		.name = impl_city_hall_name(registry, character),
	};
	auto const * const member = (
		registry.try_get<CharacterComponentHousehold>(character)
	);
	if (member && household_valid(member->household)) {
		record.home = api::Place { household_home(member->household).id };
	}
	auto const * const job = registry.try_get<CharacterComponentJob>(character);
	if (job && workplace_valid(job->workplace)) {
		record.workplace = api::Place { workplace_site(job->workplace).id };
		record.workArea = api::Area { job->desks.id };
	}
	return record;
}

// -----------------------------------------------------------------------------
// -- the records line
// -----------------------------------------------------------------------------

// posts a question or an answer on the records line
static
auto impl_city_hall_post(
	csim::CommunicationKind const kind,
	entt::entity const sender,
	u32 const ticket,
	csim::CalendarTimestamp const now,
	u32 const worker
) -> void
{
	csim::CityHallCreateInfo const * const hall = csim::city_hall();
	if (!hall || !csim::comms_channel_valid(hall->recordsLine)) { return; }
	csim::CommunicationContent content { .kind = kind, .plan = {} };
	content.police.note = ticket;
	csim::comms_post(
		csim::CommsPostInfo {
			.channel = hall->recordsLine,
			.message = {
				.content = content,
				.sender = sender,
				.timestamp = now,
				.replyTo = csim::skCommsMessageSentinel,
			},
			.worker = worker,
		}
	);
}

auto csim::city_hall_ask(CityHallAskInfo const & askInfo) -> u32
{
	ImplCityHallState & state = impl_city_hall();
	u32 const ticket = static_cast<u32>(state.questions.size());
	state.questions.emplace_back(
		ImplCityHallQuestion {
			.ticket = ticket,
			.query = askInfo.query,
			.group = askInfo.group,
			.asked = askInfo.timestamp,
		}
	);
	impl_city_hall_post(
		CommunicationKind::RecordsRequest,
		askInfo.asker,
		ticket,
		askInfo.timestamp,
		askInfo.worker
	);
	return ticket;
}

auto csim::city_hall_answers_take(
	u32 const group
) -> std::vector<api::RecordsAnswer>
{
	std::vector<api::RecordsAnswer> answers {};
	for (ImplCityHallAnswer & answer : impl_city_hall().answers) {
		if (answer.group != group || answer.taken) { continue; }
		answer.taken = true;
		answers.emplace_back(answer.answer);
	}
	return answers;
}

// -----------------------------------------------------------------------------
// -- an admin, as city hall's logic sees them
// -----------------------------------------------------------------------------

namespace
{
	class ImplCityAdmin final : public api::CityAdmin {
	public:
		ImplCityAdmin(
			csim::CityHallUpdateInfo const & info,
			entt::entity const admin
		)
			: implInfo(info)
			, implAdmin(admin)
		{
		}

		auto id() const -> api::IdNumber override
		{
			return impl_city_hall_id(implAdmin);
		}

		auto now() const -> csim::CalendarTimestamp override
		{
			return implInfo.timestamp;
		}

		auto requests() const -> std::vector<api::RecordsRequest> override
		{
			std::vector<api::RecordsRequest> waiting {};
			auto const & questions = impl_city_hall().questions;
			for (ImplCityHallQuestion const & question : questions) {
				if (question.answered) { continue; }
				waiting.emplace_back(
					api::RecordsRequest {
						.ticket = question.ticket,
						.query = question.query,
						.asked = question.asked,
					}
				);
			}
			return waiting;
		}

		auto lookUp(
			api::RecordsQuery const & query
		) const -> std::vector<api::Record> override;

		auto answer(api::RecordsAnswer const & answer) -> void override
		{
			ImplCityHallState & state = impl_city_hall();
			if (answer.ticket >= state.questions.size()) { return; }
			ImplCityHallQuestion & question = state.questions[answer.ticket];
			if (question.answered) { return; }
			question.answered = true;
			state.answers.emplace_back(
				ImplCityHallAnswer { .answer = answer, .group = question.group }
			);
			impl_city_hall_post(
				csim::CommunicationKind::RecordsAnswer,
				implAdmin,
				answer.ticket,
				implInfo.timestamp,
				implInfo.worker
			);
		}

	private:
		csim::CityHallUpdateInfo const & implInfo;
		entt::entity implAdmin;
	};
}

auto ImplCityAdmin::lookUp(
	api::RecordsQuery const & query
) const -> std::vector<api::Record>
{
	entt::registry const & registry = implInfo.registry;
	std::vector<api::Record> records {};
	switch (query.kind) {
		case api::RecordsQueryKind::Person: {
			if (!query.name) { break; }
			auto const view = registry.view<csim::CharacterComponentName const>();
			for (auto const [character, name] : view.each()) {
				if (!(name.value == *query.name)) { continue; }
				records.emplace_back(csim::city_hall_record(registry, character));
				if (records.size() >= skImplCityHallNamesMost) { break; }
			}
			break;
		}
		case api::RecordsQueryKind::Residents: {
			if (!query.place) { break; }
			for (csim::Household const household : csim::households()) {
				if (csim::household_home(household).id != query.place->id) {
					continue;
				}
				for (
					entt::entity const member
					: csim::household_members(household)
				) {
					records.emplace_back(csim::city_hall_record(registry, member));
				}
			}
			break;
		}
		case api::RecordsQueryKind::Staff: {
			if (!query.place) { break; }
			std::optional<csim::Workplace> const workplace = (
				csim::workplace_of_site(csim::WorldSite { query.place->id })
			);
			if (!workplace) { break; }
			for (entt::entity const worker : csim::workplace_workers(*workplace)) {
				records.emplace_back(csim::city_hall_record(registry, worker));
			}
			break;
		}
	}
	return records;
}

auto csim::city_hall_update(CityHallUpdateInfo const & updateInfo) -> void
{
	CityHallCreateInfo const * const hall = city_hall();
	if (!hall || !workplace_valid(hall->workplace)) { return; }
	entt::registry & registry = updateInfo.registry;

	// -- every admin on shift at their desk
	std::vector<ImplCityAdmin> admins {};
	for (entt::entity const worker : workplace_workers(hall->workplace)) {
		auto const * const job = registry.try_get<CharacterComponentJob>(worker);
		if (!job || job->role != JobRole::CityAdmin) { continue; }
		bool const atWork = (
			character_on_shift(registry, worker, updateInfo.timestamp)
			&& zone_region_contains(
				hall->desks,
				registry.get<CharacterComponentPosition>(worker).value
			)
		);
		if (atWork) { admins.emplace_back(updateInfo, worker); }
	}
	std::vector<api::CityAdmin *> handles {};
	for (ImplCityAdmin & admin : admins) { handles.emplace_back(&admin); }
	logic::admin_update({ handles.data(), handles.size() });
}

auto csim::city_hall_message_text(
	CommunicationContent const & content
) -> std::string
{
	std::vector<ImplCityHallQuestion> const & questions = (
		impl_city_hall().questions
	);
	u32 const ticket = content.police.note;
	if (ticket >= questions.size()) { return "records"; }
	api::RecordsQuery const & query = questions[ticket].query;
	std::string about {};
	switch (query.kind) {
		case api::RecordsQueryKind::Person:
			about = query.name
				? std::format("who {} is", character_name_text(*query.name))
				: std::string { "someone" };
			break;
		case api::RecordsQueryKind::Residents:
			about = "who lives at a home";
			break;
		case api::RecordsQueryKind::Staff:
			about = "who works at a workplace";
			break;
	}
	if (content.kind == CommunicationKind::RecordsRequest) {
		return std::format("records request #{}: {}", ticket, about);
	}
	for (ImplCityHallAnswer const & answer : impl_city_hall().answers) {
		if (answer.answer.ticket != ticket) { continue; }
		return std::format(
			"records answer #{}: {}, {} on file",
			ticket,
			about,
			answer.answer.records.size()
		);
	}
	return std::format("records answer #{}", ticket);
}
