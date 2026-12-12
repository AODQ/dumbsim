#pragma once

#include <sim/calendar.hpp>

#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <functional>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- stats
// -----------------------------------------------------------------------------
// numbers about the whole world, sampled every so often and kept for a week,
//   each flagged when it is far from what it usually is at that hour, or
//   outside what it should be

namespace csim
{
	// ticks between samples
	static constexpr u64 skStatsInterval = 20u;

	// samples kept of every number, a week of them
	static constexpr usize skStatsHistory = 7u * 144u;

	enum struct StatKind : u8 {
		// a value now
		Gauge,
		// a running total, kept as how much it rose per hour
		Counter,
		// a value for each of many, kept as their middle value
		Spread,
	};

	struct StatsSampleInfo {
		entt::registry const & registry;
		CalendarTimestamp timestamp;
	};

	// takes a sample of every number, read only
	auto stats_sample(StatsSampleInfo const & sampleInfo) -> void;

	// forgets every number and its history
	auto stats_clear() -> void;

	// a number that looks wrong, and why
	struct StatsFlag {
		std::string category;
		std::string name;
		f32 value;
		std::string why;
		f32 score;
	};

	// returns how many numbers are kept
	[[nodiscard]]
	auto stats_count() -> usize;

	// returns every number that looks wrong as of the last sample, the most
	//   wrong first
	[[nodiscard]]
	auto stats_flags() -> std::vector<StatsFlag>;

	struct StatsPanelInfo {
		entt::registry const & registry;
		CalendarTimestamp timestamp;
		// draws a button for someone, selecting them when pressed
		std::function<void(entt::entity)> entityButton;
	};

	// draws the stats window
	auto stats_panel(StatsPanelInfo const & panelInfo) -> void;
}
