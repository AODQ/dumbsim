#include <sim/character-appointment.hpp>

#include <sim/character-mood.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-personality.hpp>
#include <sim/character-routine.hpp>
#include <sim/character.hpp>
#include <sim/comms.hpp>
#include <sim/household.hpp>
#include <sim/sampler.hpp>

#include <algorithm>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// what grace periods are rounded up to
static constexpr csim::CalendarDuration skImplAppointmentGraceStep = (
	csim::calendar_minutes(5u)
);

// how irritating it is when someone doesn't show up, or is late for work
static constexpr i32 skImplAppointmentIrritation = 20;
static constexpr i32 skImplLatenessIrritation = 8;

// hour dinner is planned at
static constexpr u32 skImplDinnerPlanHour = 5u;

// earliest and latest dinner, and how long it is
static constexpr u32 skImplDinnerEarliestHour = 17u;
static constexpr u32 skImplDinnerLatestHour = 21u;
static constexpr csim::CalendarDuration skImplDinnerStep = (
	csim::calendar_minutes(30u)
);
static constexpr csim::CalendarDuration skImplDinnerLength = (
	csim::calendar_hours(1u)
);

// chance of forgetting about dinner
static constexpr f32 skImplDinnerForgetChance = 0.05f;

static
auto impl_appointments() -> std::vector<csim::CharacterAppointment> &
{
	static std::vector<csim::CharacterAppointment> sAppointments {};
	return sAppointments;
}

// returns true if the character is there, or anywhere else in the same house
static
auto impl_appointment_attends(
	entt::registry const & registry,
	entt::entity const character,
	csim::ZoneRegion const region
) -> bool
{
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (csim::zone_region_contains(region, position)) { return true; }
	std::optional<csim::WorldSite> const site = (
		csim::world_site_of_region(region)
	);
	return site && csim::world_site_contains(*site, position);
}

// time around not being somewhere that is best kept quiet
static constexpr csim::CalendarDuration skImplAppointmentSecretTime = (
	csim::calendar_hours(1u)
);

// makes where the character is a secret, if it should be somewhere else and
//   has no good reason
static
auto impl_absence_hide(
	entt::registry & registry,
	entt::entity const character,
	csim::MemorySecretKind const kind,
	csim::CalendarTimestamp const now
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (!memory) { return; }

	// -- enjoying itself, or still in bed
	std::optional<csim::WorldSite> const site = csim::world_site_at(
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	if (!site) { return; }
	bool const idle = (
		csim::world_site_kind(*site) == csim::WorldSiteKind::Meeting
		|| (
			csim::world_site_kind(*site) == csim::WorldSiteKind::Home
			&& kind == csim::MemorySecretKind::Work
		)
	);
	if (!idle) { return; }
	u64 const around = std::min(now.tick, skImplAppointmentSecretTime.ticks);
	memory->whereaboutsMut().recordSecret(
		csim::MemorySecret {
			.kind = kind,
			.from = { now.tick - around },
			.to = now + skImplAppointmentSecretTime,
			.hiddenFrom = csim::skMemoryPersonaSentinel,
		}
	);
}

// makes the character remember what someone did, if it knows them
static
auto impl_absence_remember(
	entt::registry & registry,
	entt::entity const character,
	csim::MemoryEvent const event,
	i32 const irritation
) -> void
{
	auto * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	if (!memory) { return; }

	// -- who it takes them to be
	csim::MemoryEventCreateInfo const & info = csim::memory_event_info(event);
	std::array<csim::MemoryPersona, csim::skMemoryEventActorsMax> actors {};
	actors.fill(csim::skMemoryPersonaSentinel);
	u8 perceived = static_cast<u8>(csim::MemoryPerceived::Action);
	for (u32 actor = 0u; actor < info.actorCount; ++actor) {
		bool const self = info.actors[actor] == character;
		actors[actor] = (
			self
			? csim::skMemoryPersonaSelf
			: memory->personas().believedPersona(info.actors[actor])
				.value_or(csim::skMemoryPersonaSentinel)
		);
		if (actors[actor] == csim::skMemoryPersonaSentinel) { continue; }
		perceived |= static_cast<u8>(1u << actor);
	}
	if (actors[0] == csim::skMemoryPersonaSentinel) { return; }

	// -- remember it, and mind
	memory->witness(
		csim::MemoryEpisode {
			.event = event,
			.claim = {
				.action = info.action,
				.actorCount = info.actorCount,
				.actors = actors,
				.site = csim::world_site_at(info.place),
				.timestamp = info.timestamp,
			},
			.perceived = perceived,
			.salience = csim::memory_action_notability(info.action),
			.confidence = 100u,
			.createdAt = info.timestamp,
			.lastRecalled = info.timestamp,
		}
	);
	if (actors[0] == csim::skMemoryPersonaSelf) { return; }
	memory->irritate(actors[0], irritation, info.action, info.timestamp);

	csim::character_mood_shift(registry, character, -3);

	// -- and wonder where they were
	memory->whereaboutsMut().inquire(actors[0], info.timestamp);
}

// -----------------------------------------------------------------------------
// -- character appointment
// -----------------------------------------------------------------------------

auto csim::character_appointment_add(
	CharacterAppointment const & appointment
) -> void
{
	impl_appointments().emplace_back(appointment);
}

auto csim::character_appointment_grace(
	CalendarDuration const length
) -> CalendarDuration
{
	u64 const step = skImplAppointmentGraceStep.ticks;
	u64 const share = (length.ticks + 15u) / 16u;
	return { (share + step - 1u) / step * step };
}

auto csim::character_appointments_clear() -> void
{
	impl_appointments().clear();
}

// returns the start of dinner that most members have time for, the latest of
//   those, if any
static
auto impl_dinner_time(
	entt::registry const & registry,
	srat::slice<entt::entity const> const members,
	csim::CalendarTimestamp const dayStart
) -> std::optional<csim::CalendarTimestamp>
{
	std::optional<csim::CalendarTimestamp> best {};
	usize bestCount = 1u;
	csim::CalendarTimestamp const latest = (
		dayStart + csim::calendar_hours(skImplDinnerLatestHour)
	);
	for (
		csim::CalendarTimestamp start = (
			dayStart + csim::calendar_hours(skImplDinnerEarliestHour)
		);
		start <= latest;
		start = start + skImplDinnerStep
	) {
		usize const count = static_cast<usize>(
			std::ranges::count_if(
				members,
				[&](entt::entity const member) {
					auto const & agenda = (
						registry.get<csim::CharacterComponentAgenda>(member)
					);
					return !agenda.overlapsFirm(start, start + skImplDinnerLength);
				}
			)
		);
		if (count < std::max<usize>(bestCount, 2u)) { continue; }
		best = start;
		bestCount = count;
	}
	return best;
}

auto csim::characters_dinner_plan(
	CharactersAppointmentInfo const & appointmentInfo
) -> void
{
	// -- once a morning
	CalendarTimestamp const now = appointmentInfo.timestamp;
	CalendarTimestamp const dayStart = (
		calendar_day_start(calendar_day_index(now))
	);
	if (now != dayStart + calendar_hours(skImplDinnerPlanHour)) { return; }
	entt::registry & registry = appointmentInfo.registry;
	for (Household const household : households()) {
		// -- when most of them have time
		srat::slice<entt::entity const> const members = (
			household_members(household)
		);
		entt::entity const leader = household_leader(household);
		std::optional<CalendarTimestamp> const start = (
			impl_dinner_time(registry, members, dayStart)
		);
		if (!start || leader == entt::null) { continue; }
		CalendarTimestamp const end = *start + skImplDinnerLength;
		ZoneRegion const home = household_home_area(household);

		// -- on everyone's agenda, unless they forget
		CharacterAppointment dinner {
			.region = home,
			.start = *start,
			.length = skImplDinnerLength,
			.people = {},
		};
		for (entt::entity const member : members) {
			auto & agenda = registry.get<CharacterComponentAgenda>(member);
			if (agenda.overlapsFirm(*start, end)) { continue; }
			dinner.people.emplace_back(member);
			if (member == leader) {
				std::swap(dinner.people.front(), dinner.people.back());
			}
			SampleStream stream = SampleStream::create(
				SampleStreamCreateInfo {
					.worldSeed = appointmentInfo.worldSeed,
					.time = now.tick,
					.entity = entt::to_integral(member),
					.tag = hash_tag("dinner-forget"),
				}
			);
			if (stream.nextChance(skImplDinnerForgetChance)) { continue; }
			agenda.clearCasual(*start, end);
			bool const added = agenda.add(
				CharacterAgendaEntry {
					.purpose = CharacterAgendaPurpose::Dinner,
					.region = home,
					.start = *start,
					.end = end,
				}
			);
			SRAT_ASSERT(added);
		}
		character_appointment_add(dinner);

		// -- and in the household's chat
		comms_post(
			CommsPostInfo {
				.channel = household_channel(household),
				.message = CommsMessage {
					.content = {
						.kind = CommunicationKind::Announcement,
						.plan = { .region = home, .start = *start, .end = end },
					},
					.sender = leader,
					.timestamp = now,
					.replyTo = skCommsMessageSentinel,
				},
				.worker = appointmentInfo.worker,
			}
		);
	}
}

// lets everyone at the appointment mind those who aren't
static
auto impl_appointment_settle(
	entt::registry & registry,
	csim::CharacterAppointment const & appointment,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- who is there
	std::vector<entt::entity> there {};
	std::vector<entt::entity> missing {};
	for (entt::entity const character : appointment.people) {
		if (!registry.valid(character)) { continue; }
		bool const attends = (
			impl_appointment_attends(registry, character, appointment.region)
		);
		(attends ? there : missing).emplace_back(character);
	}
	if (there.empty()) { return; }

	// -- and who stood them up
	for (entt::entity const absent : missing) {
		impl_absence_hide(
			registry,
			absent,
			csim::MemorySecretKind::Dinner,
			timestamp
		);
		csim::MemoryEvent const event = csim::memory_event_create(
			csim::MemoryEventCreateInfo {
				.action = csim::MemoryAction::StoodUp,
				.actorCount = 2u,
				.actors = { absent, there.front(), entt::null },
				.place = (
					registry.get<csim::CharacterComponentPosition>(
						there.front()
					).value
				),
				.timestamp = timestamp,
			}
		);
		for (entt::entity const character : there) {
			impl_absence_remember(
				registry,
				character,
				event,
				skImplAppointmentIrritation
			);
		}
	}
}

// lets those working beside the character mind that it isn't there
static
auto impl_absence_notice(
	entt::registry & registry,
	entt::entity const character,
	srat::slice<entt::entity const> const working,
	csim::CalendarTimestamp const timestamp
) -> void
{
	csim::ZoneRegion const desks = (
		registry.get<csim::CharacterComponentJob>(character).desks
	);
	std::optional<csim::MemoryEvent> event {};
	for (entt::entity const coworker : working) {
		bool const beside = (
			registry.get<csim::CharacterComponentJob>(coworker).desks == desks
		);
		if (!beside) { continue; }
		if (!event) {
			event = csim::memory_event_create(
				csim::MemoryEventCreateInfo {
					.action = csim::MemoryAction::Lateness,
					.actorCount = 1u,
					.actors = { character, entt::null, entt::null },
					.place = {
						.zone = csim::zone_region_zone(desks),
						.position = csim::zone_region_bounds(desks).min,
					},
					.timestamp = timestamp,
				}
			);
		}
		impl_absence_remember(
			registry,
			coworker,
			*event,
			skImplLatenessIrritation
		);
	}
}

auto csim::character_work_absence_notice(
	entt::registry & registry,
	entt::entity const character,
	CalendarTimestamp const timestamp
) -> void
{
	if (!registry.all_of<CharacterComponentJob>(character)) { return; }
	std::vector<entt::entity> working {};
	for (entt::entity const other : registry.view<CharacterComponentJob>()) {
		auto const & job = registry.get<CharacterComponentJob>(other);
		bool const there = zone_region_contains(
			job.desks,
			registry.get<CharacterComponentPosition>(other).value
		);
		if (there && other != character) { working.emplace_back(other); }
	}
	impl_absence_notice(
		registry,
		character,
		{ working.data(), working.size() },
		timestamp
	);
}

// lets coworkers mind those who should have been at work for a while
static
auto impl_lateness_notice(
	entt::registry & registry,
	csim::CalendarTimestamp const timestamp
) -> void
{
	// -- everyone starting just then, by whether they are there
	u32 const weekday = csim::calendar_date(timestamp).weekday;
	u64 const timeOfDay = timestamp.tick % csim::skCalendarTicksPerDay;
	std::vector<entt::entity> late {};
	std::vector<entt::entity> working {};
	for (
		entt::entity const character
		: registry.view<csim::CharacterComponentJob>()
	) {
		auto const & job = registry.get<csim::CharacterComponentJob>(character);
		if (!csim::work_shift_on_weekday(job.shift, weekday)) { continue; }
		bool const there = csim::zone_region_contains(
			job.desks,
			registry.get<csim::CharacterComponentPosition>(character).value
		);
		u64 const due = (
			job.shift.start.ticks
			+ csim::character_appointment_grace(job.shift.length).ticks
		);
		if (there) { working.emplace_back(character); }
		if (!there && due == timeOfDay) { late.emplace_back(character); }
	}

	// -- and whoever works beside them
	for (entt::entity const character : late) {
		impl_absence_hide(
			registry,
			character,
			csim::MemorySecretKind::Work,
			timestamp
		);
		impl_absence_notice(
			registry,
			character,
			{ working.data(), working.size() },
			timestamp
		);
	}
}

auto csim::characters_absence_notice(
	CharactersAppointmentInfo const & appointmentInfo
) -> void
{
	entt::registry & registry = appointmentInfo.registry;
	CalendarTimestamp const now = appointmentInfo.timestamp;

	// -- appointments
	// copied, as they are dropped once settled
	std::vector<CharacterAppointment> & all = impl_appointments();
	auto const settles = [now](CharacterAppointment const & appointment) {
		return (
			now
			>= appointment.start + character_appointment_grace(appointment.length)
		);
	};
	std::vector<CharacterAppointment> due {};
	for (CharacterAppointment const & appointment : all) {
		if (settles(appointment)) { due.emplace_back(appointment); }
	}
	std::erase_if(all, settles);
	for (CharacterAppointment const & appointment : due) {
		impl_appointment_settle(registry, appointment, now);
	}

	// -- work, as nobody is due any time in between
	bool const shiftTime = now.tick % skImplAppointmentGraceStep.ticks == 0u;
	if (shiftTime) { impl_lateness_notice(registry, now); }
}

auto csim::characters_appointment_schedule_add(
	Schedule const schedule,
	u64 const worldSeed
) -> void
{
	// -- schedule sections
	srat::array<ScheduleSection, 10> const sections {{
		schedule_section_write<CharacterComponentMood>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentJob>(),
		schedule_section_read<Household>(),
		schedule_section_read<CommsChannel>(),
		schedule_section_append<CommsMessage>(),
		schedule_section_write<CharacterAppointment>(),
		schedule_section_write<CharacterComponentMemory>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<MemoryEvent>(),
	}};

	// -- add system to schedule
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-appointments",
			.sections = { sections.ptr(), sections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				CharactersAppointmentInfo const info {
					.registry = context.registry,
					.timestamp = context.timestamp,
					.worldSeed = worldSeed,
					.worker = executor_worker_index(context.executor),
				};
				characters_dinner_plan(info);
				characters_absence_notice(info);
			},
		}
	);
}
