#pragma once

#include <sim/calendar.hpp>
#include <sim/world-site.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/entity.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- house belief
// -----------------------------------------------------------------------------
// what someone believes about a house and when its people are home

namespace csim
{
	enum struct HousePresence : u8 {
		Unknown,
		Home,
		Asleep,
		Out,
	};

	// how it was learned
	enum struct HouseSource : u8 {
		// coming and going, or somewhere else entirely
		Seen,
		// looking in
		Peeked,
		Told,
		// nobody to be seen
		Guessed,
	};

	struct HouseSighting {
		entt::entity resident;
		HousePresence presence;
		HouseSource source;
		CalendarTimestamp from;
		// one tick after it can be relied on
		CalendarTimestamp to;
	};

	// where a resident is expected to be
	struct HouseExpectation {
		HousePresence presence { HousePresence::Unknown };
		HouseSource source { HouseSource::Guessed };
		// days it goes by
		u32 days { 0u };
	};

	// how many of the residents are expected to be where
	struct HouseOutlook {
		u32 unknown { 0u };
		u32 home { 0u };
		u32 asleep { 0u };
		u32 out { 0u };
	};

	struct HouseBelief {
		WorldSite site {};

		// returns true if it is news
		auto residentAdd(entt::entity const resident) -> bool;

		[[nodiscard]]
		auto residents() const -> std::vector<entt::entity> const &;

		[[nodiscard]]
		auto sightings() const -> std::vector<HouseSighting> const &;

		// -- what was seen

		auto recordLeft(
			entt::entity const resident,
			CalendarTimestamp const now
		) -> void;

		auto recordEntered(
			entt::entity const resident,
			CalendarTimestamp const now
		) -> void;

		// somewhere at that moment
		auto recordPresence(
			entt::entity const resident,
			HousePresence const presence,
			HouseSource const source,
			CalendarTimestamp const now
		) -> void;

		// said to be out
		auto recordTold(
			entt::entity const resident,
			CalendarTimestamp const from,
			CalendarTimestamp const to
		) -> void;

		// -- what to make of it

		[[nodiscard]]
		auto expectedAt(
			entt::entity const resident,
			CalendarTimestamp const at
		) const -> HouseExpectation;

		[[nodiscard]]
		auto outlookAt(CalendarTimestamp const at) const -> HouseOutlook;

	private:
		// the last time the resident was seen
		auto implLast(entt::entity const resident) -> HouseSighting *;

		auto implAdd(HouseSighting const & sighting) -> void;

		std::vector<entt::entity> implResidents;
		std::vector<HouseSighting> implSightings;
	};
}
