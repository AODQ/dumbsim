#pragma once

#include <api/records.hpp>

#include <sim/calendar.hpp>
#include <sim/comms.hpp>
#include <sim/communication-content.hpp>
#include <sim/workplace.hpp>
#include <sim/zone-region.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- city hall
// -----------------------------------------------------------------------------
// where the town's records are kept, by city admins at its desks. Anyone who
//   needs them asks on its records line, and an admin at work answers there;
//   the records themselves are only looked at through the CityAdmin handed to
//   city hall's logic

namespace csim
{
	struct CityHallCreateInfo {
		Workplace workplace;
		// where admins sit, and look things up
		ZoneRegion desks;
		// open to anyone asking, answered by the admins
		CommsChannel recordsLine;
	};

	// there is at most one, for the whole town
	auto city_hall_create(CityHallCreateInfo const & createInfo) -> void;

	[[nodiscard]]
	auto city_hall() -> CityHallCreateInfo const *;

	// forgets city hall, and every question and answer
	auto city_hall_clear() -> void;

	// returns the character as the town's records have it, only for city
	//   hall and for the world, such as someone's own id
	[[nodiscard]]
	auto city_hall_record(
		entt::registry const & registry,
		entt::entity const character
	) -> api::Record;

	struct CityHallAskInfo {
		entt::registry & registry;
		// who asks, and the group the answer goes to, such as a pair of
		//   officers
		entt::entity asker;
		u32 group;
		api::RecordsQuery query;
		CalendarTimestamp timestamp;
		// index of the worker asking, from executor_worker_index
		u32 worker;
	};

	// writes the question on the records line, returns its ticket
	auto city_hall_ask(CityHallAskInfo const & askInfo) -> u32;

	// takes the answers to the group's questions not taken yet
	auto city_hall_answers_take(
		u32 const group
	) -> std::vector<api::RecordsAnswer>;

	struct CityHallUpdateInfo {
		entt::registry & registry;
		CalendarTimestamp timestamp;
		u32 worker;
	};

	// has every admin at work at city hall go through the records line
	auto city_hall_update(CityHallUpdateInfo const & updateInfo) -> void;

	// returns what a question or an answer on the records line says, as text
	[[nodiscard]]
	auto city_hall_message_text(
		CommunicationContent const & content
	) -> std::string;
}
