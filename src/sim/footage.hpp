#pragma once

#include <sim/calendar.hpp>
#include <sim/character-activity.hpp>
#include <sim/communication-content.hpp>
#include <sim/computer.hpp>
#include <sim/schedule.hpp>

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <entt/entity/registry.hpp>

#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- footage
// -----------------------------------------------------------------------------
// what each cctv camera recorded: who was in view, where, doing what, and which
//   of their features could be made out
// a camera can't tell who anyone is, only follow a figure while it stays in
//   view: a track, numbered by the camera. Who really stood behind a track is
//   kept for debugging only

namespace csim
{
	// how long footage is kept before it is recorded over
	static constexpr CalendarDuration skFootageRetention {
		skCalendarTicksPerHour * 48u
	};

	// distances in tiles within which a camera at full quality makes out a
	//   figure's build, its hair and clothes, and its face
	static constexpr f32 skFootageFarRange = 14.0f;
	static constexpr f32 skFootageFrontRange = 6.0f;
	static constexpr f32 skFootageCloseRange = 2.5f;

	// bits of the CharacterTrait features a camera can ever make out, by eye
	//   only, and by how close they have to be
	static constexpr u32 skFootageFarMask = 0b00000000000011111u;
	static constexpr u32 skFootageFrontMask = 0b00000011111100000u;
	static constexpr u32 skFootageCloseMask = 0b11111100000000000u;
	static constexpr u32 skFootageVisualMask = (
		skFootageFarMask | skFootageFrontMask | skFootageCloseMask
	);

	// voices, which the microphone makes out from clear speech
	static constexpr u32 skFootageEarMask = 0b11u << 17u;

	// distances in tiles within which a camera at full quality hears speech
	//   clearly, and makes out some of it
	static constexpr f32 skFootageClearRange = 2.0f;
	static constexpr f32 skFootageGarbledRange = 5.0f;

	// how speech came across on a camera
	enum struct FootageHeard : u8 {
		// every word
		Clear,
		// some of it, the rest missing or wrong
		Garbled,
		// seen talking, too far to hear: garble garble
		Talking,
	};

	struct FootageHearInfo {
		// in tiles
		f32 distance;
		// carries to the camera, with nothing solid in between
		bool audible;
		// the speaker is in view
		bool onCamera;
		// the camera's, from 0 to 1
		f32 quality;
	};

	// returns how speech comes across on the camera, nothing if not at all
	[[nodiscard]]
	auto footage_heard(
		FootageHearInfo const & hearInfo
	) -> std::optional<FootageHeard>;

	// a line of speech a camera picked up
	struct FootageLine {
		CalendarTimestamp at;
		// the track of whoever said it, 0 when off camera
		u32 track;
		// where it was said from
		i32v2 from;
		FootageHeard heard;
		// as it came across, unused when only seen talking
		CommunicationContent content;
		// debug truth: who really said it
		entt::entity truth;
	};

	struct FootageSeeInfo {
		// in tiles
		f32 distance;
		// whether they show their face to the camera
		bool front;
		// the camera's, from 0 to 1
		f32 quality;
	};

	// returns the bits of the features the camera makes out, by CharacterTrait
	[[nodiscard]]
	auto footage_features_seen(FootageSeeInfo const & seeInfo) -> u32;

	// a figure as it was, from when until it next changed
	struct FootageSample {
		CalendarTimestamp at;
		i32v2 position;
		// towards where it faced, each axis -1, 0 or 1
		i8 facingX;
		i8 facingY;
		CharacterActivityKind activity;
		// bits by CharacterTrait of what could be made out then
		u32 features;
	};

	// a figure followed while it stayed in view
	struct FootageTrack {
		// counted up by the camera, from 1
		u32 number;
		// debug truth: who it really was
		entt::entity truth;
		CalendarTimestamp first;
		CalendarTimestamp last;
		// every feature made out while it was in view
		u32 features;
		// oldest first
		std::vector<FootageSample> samples;
	};

	// a figure in view at a moment
	struct FootageFrameFigure {
		u32 track;
		FootageSample sample;
	};

	// records what every camera sees this tick, and records over what is older
	//   than the retention
	auto footage_record(
		entt::registry const & registry,
		CalendarTimestamp const timestamp
	) -> void;

	// forgets all footage
	auto footage_clear() -> void;

	// sets how long footage is kept, for tests
	auto footage_retention_set(CalendarDuration const retention) -> void;

	// every track the camera still holds, oldest first
	[[nodiscard]]
	auto footage_tracks(Camera const camera) -> srat::slice<FootageTrack const>;

	// returns the track of the camera with the number, if still held
	[[nodiscard]]
	auto footage_track(
		Camera const camera,
		u32 const number
	) -> FootageTrack const *;

	// every line the camera still holds, oldest first
	[[nodiscard]]
	auto footage_lines(Camera const camera) -> srat::slice<FootageLine const>;

	// returns roughly how many bytes the camera's footage takes
	[[nodiscard]]
	auto footage_bytes(Camera const camera) -> u64;

	// returns everyone the camera had in view at the moment, as they were
	[[nodiscard]]
	auto footage_frame(
		Camera const camera,
		CalendarTimestamp const at
	) -> std::vector<FootageFrameFigure>;

	// returns from when to when the camera holds footage, if any
	[[nodiscard]]
	auto footage_span(
		Camera const camera
	) -> std::optional<std::pair<CalendarTimestamp, CalendarTimestamp>>;

	struct FootageTotals {
		// tracks started since the footage was cleared
		u64 tracksStarted;
		// lines picked up since, by how they came across
		u64 linesClear;
		u64 linesGarbled;
		u64 linesTalking;
		// held now, across every camera
		u64 lines;
		u64 cameras;
		u64 tracks;
		u64 samples;
		// roughly, in bytes
		u64 bytes;
		// who is in view of any camera this tick
		std::vector<entt::entity> inView;
	};

	[[nodiscard]]
	auto footage_totals() -> FootageTotals;

	// adds the recording system to the schedule
	auto footage_schedule_add(Schedule const schedule) -> void;
}
