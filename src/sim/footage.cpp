#include <sim/footage.hpp>

#include <sim/character-facing.hpp>
#include <sim/character-hearing.hpp>
#include <sim/character-memory.hpp>
#include <sim/character.hpp>
#include <sim/speech.hpp>
#include <sim/zone.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplCameraFootage {
	// by number, oldest first
	std::vector<csim::FootageTrack> tracks {};
	// who is being followed now, and on which track
	std::unordered_map<entt::entity, u32> active {};
	u32 next { 1u };
	// oldest first
	std::vector<csim::FootageLine> lines {};
};

struct ImplFootage {
	// by camera id, less one
	std::vector<ImplCameraFootage> cameras {};
	csim::CalendarDuration retention { csim::skFootageRetention };
	u64 tracksStarted { 0u };
	u64 linesClear { 0u };
	u64 linesGarbled { 0u };
	u64 linesTalking { 0u };
	std::vector<entt::entity> inView {};
};

static
auto impl_footage() -> ImplFootage &
{
	static ImplFootage sFootage {};
	return sFootage;
}

static
auto impl_camera_footage(csim::Camera const camera) -> ImplCameraFootage *
{
	ImplFootage & footage = impl_footage();
	if (camera.id == 0u || camera.id > footage.cameras.size()) {
		return nullptr;
	}
	return &footage.cameras[camera.id - 1u];
}

// returns the camera's track with the number, if still held
static
auto impl_track(
	ImplCameraFootage & held,
	u32 const number
) -> csim::FootageTrack *
{
	auto const found = std::ranges::lower_bound(
		held.tracks,
		number,
		std::less {},
		&csim::FootageTrack::number
	);
	if (found == held.tracks.end() || found->number != number) {
		return nullptr;
	}
	return &*found;
}

// people are looked up in squares of this many tiles
static constexpr i32 skImplFootageBucket = 16;

static
auto impl_bucket_key(u64 const zone, i32 const x, i32 const y) -> u64
{
	auto const part = [](i32 const value) {
		return static_cast<u64>(static_cast<u32>(value) & 0xfffffu);
	};
	return (zone << 40u) ^ (part(x) << 20u) ^ part(y);
}

static
auto impl_bucket_of(i32 const tile) -> i32
{
	return (
		tile >= 0
		? tile / skImplFootageBucket
		: (tile - skImplFootageBucket + 1) / skImplFootageBucket
	);
}

static
auto impl_sign(i32 const value) -> i8
{
	return static_cast<i8>(value > 0 ? 1 : value < 0 ? -1 : 0);
}

static
auto impl_same(
	csim::FootageSample const & a,
	csim::FootageSample const & b
) -> bool
{
	return (
		a.position == b.position
		&& a.facingX == b.facingX
		&& a.facingY == b.facingY
		&& a.activity == b.activity
		&& a.features == b.features
	);
}

// records over what is older than the retention, keeping the one sample of a
//   track still held that shows how it was at the cutoff
static
auto impl_prune(
	ImplCameraFootage & footage,
	csim::CalendarTimestamp const now,
	csim::CalendarDuration const retention
) -> void
{
	if (now.tick < retention.ticks) { return; }
	u64 const cutoff = now.tick - retention.ticks;
	std::erase_if(
		footage.lines,
		[&](csim::FootageLine const & line) { return line.at.tick < cutoff; }
	);
	std::erase_if(
		footage.tracks,
		[&](csim::FootageTrack const & track) {
			return track.last.tick < cutoff;
		}
	);
	for (csim::FootageTrack & track : footage.tracks) {
		auto const after = std::ranges::upper_bound(
			track.samples,
			cutoff,
			std::less {},
			[](csim::FootageSample const & sample) { return sample.at.tick; }
		);
		if (after == track.samples.begin()) { continue; }
		track.samples.erase(track.samples.begin(), after - 1);
		if (track.first.tick < cutoff) {
			track.first = { cutoff };
			track.samples.front().at = { cutoff };
		}
	}
}

// -----------------------------------------------------------------------------
// -- features
// -----------------------------------------------------------------------------

auto csim::footage_features_seen(FootageSeeInfo const & seeInfo) -> u32
{
	f32 const quality = std::clamp(seeInfo.quality, 0.0f, 1.0f);
	u32 features = 0u;
	if (seeInfo.distance <= skFootageFarRange * quality) {
		features |= skFootageFarMask;
	}
	if (seeInfo.distance <= skFootageFrontRange * quality) {
		features |= skFootageFrontMask;
	}
	bool const close = seeInfo.distance <= skFootageCloseRange * quality;
	if (close && seeInfo.front) { features |= skFootageCloseMask; }
	return features;
}

auto csim::footage_heard(
	FootageHearInfo const & hearInfo
) -> std::optional<FootageHeard>
{
	f32 const quality = std::clamp(hearInfo.quality, 0.0f, 1.0f);
	if (hearInfo.audible) {
		if (hearInfo.distance <= skFootageClearRange * quality) {
			return FootageHeard::Clear;
		}
		if (hearInfo.distance <= skFootageGarbledRange * quality) {
			return FootageHeard::Garbled;
		}
	}
	if (hearInfo.onCamera) { return FootageHeard::Talking; }
	return std::nullopt;
}

// what a camera stands in for when speech is made out partly, so it is the
//   same every time for the same camera and line
static
auto impl_camera_listener(csim::Camera const camera) -> entt::entity
{
	return static_cast<entt::entity>(0x7f000000u + camera.id);
}

// -----------------------------------------------------------------------------
// -- recording
// -----------------------------------------------------------------------------

auto csim::footage_record(
	entt::registry const & registry,
	CalendarTimestamp const timestamp
) -> void
{
	ImplFootage & footage = impl_footage();
	srat::slice<Camera const> const all = cameras();
	footage.cameras.resize(all.size());
	footage.inView.clear();
	if (all.empty()) { return; }

	// -- everyone, by where they stand
	std::unordered_map<u64, std::vector<entt::entity>> buckets {};
	auto const people = registry.view<CharacterComponentPosition const>();
	for (auto const [character, position] : people.each()) {
		ZonePosition const & at = position.value;
		u64 const key = impl_bucket_key(
			at.zone.id,
			impl_bucket_of(at.position.x),
			impl_bucket_of(at.position.y)
		);
		buckets[key].emplace_back(character);
	}

	// -- what was said this tick, and where in the log it is
	srat::slice<SpeechAction const> const said = speech_log_at(timestamp);
	SpeechAction const * const logStart = speech_log().ptr();

	// -- each camera, whoever it sees
	bool const prune = timestamp.tick % skCalendarTicksPerHour == 0u;
	for (Camera const camera : all) {
		CameraData const & data = camera_data(camera);
		ImplCameraFootage & held = footage.cameras[camera.id - 1u];
		Zone const zone = data.position.zone;
		i32v2 const mount = data.position.position;
		std::vector<entt::entity> seen {};
		i32 const fromX = impl_bucket_of(mount.x - data.range);
		i32 const toX = impl_bucket_of(mount.x + data.range);
		i32 const fromY = impl_bucket_of(mount.y - data.range);
		i32 const toY = impl_bucket_of(mount.y + data.range);
		for (i32 bucketY = fromY; bucketY <= toY; ++bucketY) {
			for (i32 bucketX = fromX; bucketX <= toX; ++bucketX) {
				auto const found = buckets.find(
					impl_bucket_key(zone.id, bucketX, bucketY)
				);
				if (found == buckets.end()) { continue; }
				for (entt::entity const character : found->second) {
					auto const & position = (
						registry.get<CharacterComponentPosition>(character)
					);
					ZonePosition const & at = position.value;
					if (!camera_covers(camera, at)) { continue; }
					bool const clear = (
						at.position == mount
						|| zone_line_of_sight(zone, mount, at.position)
					);
					if (!clear) { continue; }
					seen.emplace_back(character);
				}
			}
		}
		std::ranges::sort(seen);

		// -- what it makes out of each, on the track it follows them on
		for (entt::entity const character : seen) {
			auto const & stands = (
				registry.get<CharacterComponentPosition>(character)
			);
			i32v2 const position = stands.value.position;
			auto const * const facing = (
				registry.try_get<CharacterComponentFacing>(character)
			);
			i32v2 const turned = facing ? facing->direction : i32v2 { 0, 0 };
			i32v2 const offset = position - mount;
			f32 const distance = std::sqrt(
				static_cast<f32>(offset.x * offset.x + offset.y * offset.y)
			);
			auto const * const activity = (
				registry.try_get<CharacterComponentActivity>(character)
			);
			FootageSample const sample {
				.at = timestamp,
				.position = position,
				.facingX = impl_sign(turned.x),
				.facingY = impl_sign(turned.y),
				.activity = (
					activity ? activity->kind : CharacterActivityKind::Idle
				),
				.features = footage_features_seen(
					FootageSeeInfo {
						.distance = distance,
						.front = memory_front_shown(turned, mount - position),
						.quality = data.quality,
					}
				),
			};
			auto const active = held.active.find(character);
			if (active == held.active.end()) {
				u32 const number = held.next;
				held.next += 1u;
				footage.tracksStarted += 1u;
				held.active.emplace(character, number);
				held.tracks.emplace_back(
					FootageTrack {
						.number = number,
						.truth = character,
						.first = timestamp,
						.last = timestamp,
						.features = sample.features,
						.samples = { sample },
					}
				);
				continue;
			}
			FootageTrack * const track = impl_track(held, active->second);
			SRAT_ASSERT(track != nullptr);
			track->last = timestamp;
			track->features |= sample.features;
			if (!impl_same(track->samples.back(), sample)) {
				track->samples.emplace_back(sample);
			}
		}

		// -- what it picked up of what was said
		for (SpeechAction const & action : said) {
			if (action.position.zone.id != zone.id) { continue; }
			i32v2 const offset = action.position.position - mount;
			f32 const distance = std::sqrt(
				static_cast<f32>(offset.x * offset.x + offset.y * offset.y)
			);
			bool const onCamera = std::ranges::binary_search(
				seen,
				action.speaker
			);
			bool const near = distance <= skFootageGarbledRange;
			if (!near && !onCamera) { continue; }
			std::optional<FootageHeard> const heard = footage_heard(
				FootageHearInfo {
					.distance = distance,
					.audible = near && speech_audible(action, data.position),
					.onCamera = onCamera,
					.quality = data.quality,
				}
			);
			if (!heard) { continue; }
			u32 track = 0u;
			if (onCamera) {
				auto const found = held.active.find(action.speaker);
				if (found != held.active.end()) { track = found->second; }
			}
			CommunicationContent content {};
			switch (*heard) {
				case FootageHeard::Clear:
					content = action.content;
					footage.linesClear += 1u;
					if (FootageTrack * const voice = impl_track(held, track)) {
						voice->features |= skFootageEarMask;
					}
					break;
				case FootageHeard::Garbled:
					content = character_hearing_distort(
						action.content,
						impl_camera_listener(camera),
						static_cast<u32>(&action - logStart)
					);
					footage.linesGarbled += 1u;
					break;
				case FootageHeard::Talking:
					footage.linesTalking += 1u;
					break;
			}
			held.lines.emplace_back(
				FootageLine {
					.at = timestamp,
					.track = track,
					.from = action.position.position,
					.heard = *heard,
					.content = content,
					.truth = action.speaker,
				}
			);
		}

		// -- anyone gone out of view ends their track
		std::erase_if(
			held.active,
			[&](auto const & entry) {
				return !std::ranges::binary_search(seen, entry.first);
			}
		);
		footage.inView.insert(footage.inView.end(), seen.begin(), seen.end());
		if (prune) { impl_prune(held, timestamp, footage.retention); }
	}
	std::ranges::sort(footage.inView);
	auto const repeated = std::ranges::unique(footage.inView);
	footage.inView.erase(repeated.begin(), repeated.end());
}

auto csim::footage_clear() -> void
{
	impl_footage() = {};
}

auto csim::footage_retention_set(CalendarDuration const retention) -> void
{
	impl_footage().retention = retention;
}

// -----------------------------------------------------------------------------
// -- queries
// -----------------------------------------------------------------------------

auto csim::footage_tracks(
	Camera const camera
) -> srat::slice<FootageTrack const>
{
	ImplCameraFootage const * const held = impl_camera_footage(camera);
	if (!held) { return {}; }
	return { held->tracks.data(), held->tracks.size() };
}

auto csim::footage_lines(Camera const camera) -> srat::slice<FootageLine const>
{
	ImplCameraFootage const * const held = impl_camera_footage(camera);
	if (!held) { return {}; }
	return { held->lines.data(), held->lines.size() };
}

// returns roughly how many bytes the footage takes
static
auto impl_bytes(ImplCameraFootage const & held) -> u64
{
	u64 bytes = (
		sizeof(ImplCameraFootage)
		+ held.lines.capacity() * sizeof(csim::FootageLine)
		+ held.active.size() * (sizeof(entt::entity) + sizeof(u32) * 2u)
	);
	for (csim::FootageTrack const & track : held.tracks) {
		bytes += (
			sizeof(csim::FootageTrack)
			+ track.samples.capacity() * sizeof(csim::FootageSample)
		);
	}
	return bytes;
}

auto csim::footage_bytes(Camera const camera) -> u64
{
	ImplCameraFootage const * const held = impl_camera_footage(camera);
	return held ? impl_bytes(*held) : 0u;
}

auto csim::footage_track(
	Camera const camera,
	u32 const number
) -> FootageTrack const *
{
	ImplCameraFootage const * const held = impl_camera_footage(camera);
	if (!held) { return nullptr; }
	auto const found = std::ranges::lower_bound(
		held->tracks,
		number,
		std::less {},
		&FootageTrack::number
	);
	if (found == held->tracks.end() || found->number != number) {
		return nullptr;
	}
	return &*found;
}

auto csim::footage_frame(
	Camera const camera,
	CalendarTimestamp const at
) -> std::vector<FootageFrameFigure>
{
	std::vector<FootageFrameFigure> figures {};
	for (FootageTrack const & track : footage_tracks(camera)) {
		if (at.tick < track.first.tick || at.tick > track.last.tick) {
			continue;
		}
		auto const after = std::ranges::upper_bound(
			track.samples,
			at.tick,
			std::less {},
			[](FootageSample const & sample) { return sample.at.tick; }
		);
		if (after == track.samples.begin()) { continue; }
		figures.emplace_back(
			FootageFrameFigure { .track = track.number, .sample = *(after - 1) }
		);
	}
	return figures;
}

auto csim::footage_span(
	Camera const camera
) -> std::optional<std::pair<CalendarTimestamp, CalendarTimestamp>>
{
	srat::slice<FootageTrack const> const tracks = footage_tracks(camera);
	if (tracks.empty()) { return std::nullopt; }
	u64 first = tracks[0].first.tick;
	u64 last = tracks[0].last.tick;
	for (FootageTrack const & track : tracks) {
		first = std::min(first, track.first.tick);
		last = std::max(last, track.last.tick);
	}
	return std::pair {
		CalendarTimestamp { first },
		CalendarTimestamp { last },
	};
}

auto csim::footage_totals() -> FootageTotals
{
	ImplFootage const & footage = impl_footage();
	FootageTotals totals {
		.tracksStarted = footage.tracksStarted,
		.linesClear = footage.linesClear,
		.linesGarbled = footage.linesGarbled,
		.linesTalking = footage.linesTalking,
		.lines = 0u,
		.cameras = footage.cameras.size(),
		.tracks = 0u,
		.samples = 0u,
		.bytes = 0u,
		.inView = footage.inView,
	};
	for (ImplCameraFootage const & held : footage.cameras) {
		totals.tracks += held.tracks.size();
		totals.lines += held.lines.size();
		totals.bytes += impl_bytes(held);
		for (FootageTrack const & track : held.tracks) {
			totals.samples += track.samples.size();
		}
	}
	return totals;
}

// -----------------------------------------------------------------------------
// -- schedule
// -----------------------------------------------------------------------------

auto csim::footage_schedule_add(Schedule const schedule) -> void
{
	srat::array<ScheduleSection, 6> const sections {{
		schedule_section_write<FootageTrack>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<Tile>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentFacing>(),
		schedule_section_read<CharacterComponentActivity>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "footage-record",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const & context) {
				footage_record(context.registry, context.timestamp);
			},
		}
	);
}
