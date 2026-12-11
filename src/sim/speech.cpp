#include <sim/speech.hpp>

#include <core/core-post-log.hpp>

#include <srat/core-math.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ordered by timestamp
static
auto impl_speech_log() -> csim::PostLog<csim::SpeechAction> &
{
	static csim::PostLog<csim::SpeechAction> sLog {};
	return sLog;
}

// returns true if `a` is logged before `b`
static
auto impl_speech_action_before(
	csim::SpeechAction const & a,
	csim::SpeechAction const & b
) -> bool
{
	// -- compare by time, then by who spoke
	if (a.timestamp != b.timestamp) { return a.timestamp < b.timestamp; }
	u32 const speakerA = entt::to_integral(a.speaker);
	u32 const speakerB = entt::to_integral(b.speaker);
	if (speakerA != speakerB) { return speakerA < speakerB; }

	// -- tie break on contents
	if (a.content != b.content) { return a.content < b.content; }
	u32 const addresseeA = entt::to_integral(a.addressee);
	u32 const addresseeB = entt::to_integral(b.addressee);
	if (addresseeA != addresseeB) { return addresseeA < addresseeB; }
	if (a.position.position.x != b.position.position.x) {
		return a.position.position.x < b.position.position.x;
	}
	if (a.position.position.y != b.position.position.y) {
		return a.position.position.y < b.position.position.y;
	}
	if (a.range != b.range) { return a.range < b.range; }
	if (a.conversation.id != b.conversation.id) {
		return a.conversation.id < b.conversation.id;
	}
	return a.duration < b.duration;
}

// -----------------------------------------------------------------------------
// -- speech
// -----------------------------------------------------------------------------

auto csim::speech_post(SpeechPostInfo const & postInfo) -> void
{
	impl_speech_log().post(postInfo.worker, postInfo.action);
}

auto csim::speech_commit() -> void
{
	impl_speech_log().commit(impl_speech_action_before);
}

auto csim::speech_log() -> srat::slice<SpeechAction const>
{
	return impl_speech_log().entries();
}

auto csim::speech_log_at(
	CalendarTimestamp const timestamp
) -> srat::slice<SpeechAction const>
{
	srat::slice<SpeechAction const> const log = impl_speech_log().entries();
	auto const first = (
		std::ranges::lower_bound(
			log,
			timestamp,
			{},
			&SpeechAction::timestamp
		)
	);
	auto const last = (
		std::ranges::upper_bound(
			log,
			timestamp,
			{},
			&SpeechAction::timestamp
		)
	);
	if (first == last) { return {}; }
	return { first, static_cast<usize>(last - first) };
}

auto csim::speech_clear() -> void
{
	impl_speech_log().clear();
}

auto csim::speech_audible(
	SpeechAction const & action,
	ZonePosition const & listener
) -> bool
{
	// -- in range
	if (action.position.zone.id != listener.zone.id) { return false; }
	i32v2 const offset = action.position.position - listener.position;
	i32 const range = static_cast<i32>(action.range);
	if (offset.x * offset.x + offset.y * offset.y > range * range) {
		return false;
	}

	// -- and not blocked by walls
	return zone_line_of_sight(
		listener.zone,
		action.position.position,
		listener.position
	);
}

auto csim::speech_heard_indices(
	ZonePosition const & listener,
	CalendarTimestamp const timestamp,
	entt::entity const watched
) -> std::vector<u32>
{
	if (timestamp.tick == 0u) { return {}; }
	srat::slice<SpeechAction const> const log = impl_speech_log().entries();

	// -- actions from the previous tick
	CalendarTimestamp const previous = timestamp - CalendarDuration { 1u };
	auto const first = (
		std::ranges::lower_bound(log, previous, {}, &SpeechAction::timestamp)
	);
	auto const last = (
		std::ranges::upper_bound(log, previous, {}, &SpeechAction::timestamp)
	);
	std::vector<u32> heard;
	for (auto action = first; action != last; ++action) {
		bool const listensIn = (
			watched != entt::null && action->speaker == watched
		);
		SpeechAction further {};
		if (listensIn) {
			further = *action;
			further.range = action->range * 3u / 2u;
		}
		if (!speech_audible(listensIn ? further : *action, listener)) {
			continue;
		}
		heard.emplace_back(static_cast<u32>(action - log.begin()));
	}
	return heard;
}

auto csim::speech_heard(
	ZonePosition const & listener,
	CalendarTimestamp const timestamp
) -> std::vector<SpeechAction>
{
	std::vector<SpeechAction> heard;
	for (u32 const index : speech_heard_indices(listener, timestamp)) {
		heard.emplace_back(impl_speech_log().entries()[index]);
	}
	return heard;
}

auto csim::speech_schedule_add(Schedule const schedule) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 1> const sections {{
		schedule_section_write<SpeechAction>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "speech-commit",
			.sections = { sections.ptr(), sections.size() },
			.fn = [](ScheduleSystemContext const &) { speech_commit(); },
		}
	);
}
