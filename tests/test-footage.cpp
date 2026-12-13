#include <scenario/scenario.hpp>
#include <sim/character.hpp>
#include <sim/computer.hpp>
#include <sim/executor.hpp>
#include <sim/footage.hpp>
#include <sim/zone.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <bit>
#include <vector>

TEST_CASE("footage [features made out by distance, facing and quality]") {
	auto const seen = [](
		f32 const distance,
		bool const front,
		f32 const quality
	) {
		return csim::footage_features_seen(
			csim::FootageSeeInfo {
				.distance = distance,
				.front = front,
				.quality = quality,
			}
		);
	};

	// -- close and facing it, everything a camera ever makes out
	CHECK(seen(1.0f, true, 1.0f) == csim::skFootageVisualMask);
	// -- close but turned away, no face
	CHECK(seen(1.0f, false, 1.0f) == (
		csim::skFootageFarMask | csim::skFootageFrontMask
	));
	// -- across the room, hair and clothes, then only the build
	CHECK(seen(5.0f, true, 1.0f) == (
		csim::skFootageFarMask | csim::skFootageFrontMask
	));
	CHECK(seen(10.0f, true, 1.0f) == csim::skFootageFarMask);
	CHECK(seen(20.0f, true, 1.0f) == 0u);
	// -- a broken camera makes out next to nothing
	CHECK(seen(5.0f, true, 0.1f) == 0u);
	CHECK(seen(1.0f, true, 0.1f) == csim::skFootageFarMask);
	CHECK(seen(1.0f, true, 0.0f) == 0u);
	// -- never anything heard
	CHECK((csim::skFootageVisualMask & (0b11u << 17u)) == 0u);
}

TEST_CASE("footage [speech heard clearly up close, garbled further, or not]") {
	auto const heard = [](
		f32 const distance,
		bool const audible,
		bool const onCamera,
		f32 const quality
	) {
		return csim::footage_heard(
			csim::FootageHearInfo {
				.distance = distance,
				.audible = audible,
				.onCamera = onCamera,
				.quality = quality,
			}
		);
	};
	using Heard = csim::FootageHeard;
	CHECK(heard(1.0f, true, true, 1.0f) == Heard::Clear);
	CHECK(heard(4.0f, true, true, 1.0f) == Heard::Garbled);
	CHECK(heard(4.0f, true, false, 1.0f) == Heard::Garbled);
	// -- too far, or behind a wall: only seen talking, if seen at all
	CHECK(heard(8.0f, true, true, 1.0f) == Heard::Talking);
	CHECK(heard(1.0f, false, true, 1.0f) == Heard::Talking);
	CHECK(!heard(8.0f, true, false, 1.0f));
	CHECK(!heard(1.0f, false, false, 1.0f));
	// -- a broken camera hears next to nothing
	CHECK(heard(1.0f, true, true, 0.1f) == Heard::Talking);
}

TEST_CASE("footage [cameras keep everyone in view, where they really were]") {
	// arrange
	entt::registry registry;
	csim::Schedule const schedule = csim::schedule_create();
	csim::Scenario const scenario = csim::scenario_create(
		csim::ScenarioCreateInfo {
			.kind = csim::ScenarioKind::SmallTown,
			.registry = registry,
			.schedule = schedule,
			.worldSeed = 1u,
		}
	);
	csim::Executor const executor = csim::executor_create(
		csim::ExecutorCreateInfo { .workerCount = 2u, .minChunkSize = 16u }
	);
	csim::footage_retention_set({ 20u });
	REQUIRE(!csim::cameras().empty());

	// act
	// -- the half hour up to one in the afternoon, and a tick past it
	csim::CalendarTimestamp const hour = (
		csim::calendar_timestamp_at(0u, 13u, 0u)
	);
	u64 figures = 0u;
	u64 lines = 0u;
	for (u64 tick = hour.tick - 60u; tick <= hour.tick + 1u; ++tick) {
		csim::CalendarTimestamp const now { tick };
		csim::schedule_run(
			csim::ScheduleRunInfo {
				.schedule = schedule,
				.executor = executor,
				.registry = registry,
				.timestamp = now,
			}
		);

		// check
		// -- each figure in the frame now is someone really there, as they are
		for (csim::Camera const camera : csim::cameras()) {
			csim::CameraData const & data = csim::camera_data(camera);
			for (
				csim::FootageFrameFigure const & figure
				: csim::footage_frame(camera, now)
			) {
				csim::FootageTrack const * const track = (
					csim::footage_track(camera, figure.track)
				);
				REQUIRE(track != nullptr);
				if (track->last.tick != tick) { continue; }
				figures += 1u;
				csim::ZonePosition const & at = (
					registry.get<csim::CharacterComponentPosition>(track->truth)
						.value
				);
				CHECK(at.zone.id == data.position.zone.id);
				CHECK(figure.sample.position == at.position);
				CHECK(csim::camera_covers(camera, at));
				CHECK(
					(figure.sample.features & ~csim::skFootageVisualMask) == 0u
				);
				CHECK((track->features & figure.sample.features)
					== figure.sample.features);
			}

			// -- each line picked up this tick from as close as it says
			for (csim::FootageLine const & line : csim::footage_lines(camera)) {
				if (line.at.tick != tick) { continue; }
				lines += 1u;
				i32v2 const offset = line.from - data.position.position;
				f32 const distance = std::sqrt(
					static_cast<f32>(offset.x * offset.x + offset.y * offset.y)
				);
				switch (line.heard) {
					case csim::FootageHeard::Clear:
						CHECK(distance <= csim::skFootageClearRange);
						break;
					case csim::FootageHeard::Garbled:
						CHECK(distance <= csim::skFootageGarbledRange);
						break;
					case csim::FootageHeard::Talking:
						CHECK(line.track != 0u);
						break;
				}
				if (line.track != 0u) {
					csim::FootageTrack const * const speaker = (
						csim::footage_track(camera, line.track)
					);
					REQUIRE(speaker != nullptr);
					CHECK(speaker->truth == line.truth);
				}
			}
		}
	}

	// -- tracks numbered in order, nothing kept past the retention but the
	//   state at the cutoff
	csim::FootageTotals const totals = csim::footage_totals();
	MESSAGE(
		"figures ", figures,
		" lines ", lines,
		" tracks started ", totals.tracksStarted,
		" held ", totals.tracks,
		" samples ", totals.samples,
		" bytes ", totals.bytes
	);
	CHECK(figures > 0u);
	CHECK(lines > 0u);
	CHECK(totals.tracksStarted > 0u);
	u64 const cutoff = hour.tick - 20u;
	for (csim::Camera const camera : csim::cameras()) {
		u32 number = 0u;
		for (csim::FootageTrack const & track : csim::footage_tracks(camera)) {
			CHECK(track.number > number);
			number = track.number;
			CHECK(track.last.tick >= cutoff);
			CHECK(track.first.tick >= cutoff);
			REQUIRE(!track.samples.empty());
			CHECK(track.samples.front().at.tick == track.first.tick);
		}
	}

	// -- and gone with the town
	csim::footage_retention_set(csim::skFootageRetention);
	csim::executor_destroy(executor);
	csim::scenario_destroy(scenario);
	csim::schedule_destroy(schedule);
	CHECK(csim::footage_totals().tracks == 0u);
}
