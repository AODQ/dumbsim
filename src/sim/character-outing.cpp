#include <sim/character-outing.hpp>

#include <sim/character-activity.hpp>
#include <sim/character-agenda.hpp>
#include <sim/character-appointment.hpp>
#include <sim/character-communication.hpp>
#include <sim/character-conversation.hpp>
#include <sim/character-errand.hpp>
#include <sim/character-household.hpp>
#include <sim/character-memory.hpp>
#include <sim/character-watch.hpp>
#include <sim/character.hpp>
#include <sim/public-hours.hpp>
#include <sim/sampler.hpp>
#include <sim/speech.hpp>
#include <sim/transit.hpp>
#include <sim/venue.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ticks between looking for something to do, and between making up one's mind
static constexpr u64 skImplOutingLookInterval = 4u;
static constexpr u64 skImplOutingMindInterval = (
	30u * csim::skCalendarTicksPerMinute
);

// time until looking again after finding nothing to do
static constexpr csim::CalendarDuration skImplOutingLookAgain = (
	csim::calendar_minutes(15u)
);

// chance of feeling like going out, by day and by night
static constexpr f32 skImplOutingDayChance = 0.9f;
static constexpr f32 skImplOutingNightChance = 0.15f;

// hours the night starts and ends at
static constexpr u32 skImplOutingNightStart = 22u;
static constexpr u32 skImplOutingNightEnd = 5u;

// chance of strolling rather than going somewhere
static constexpr f32 skImplOutingStrollChance = 0.25f;

// chance of eating out when hungry, and of going to the favorite tavern
static constexpr f32 skImplOutingEatChance = 0.5f;
static constexpr f32 skImplOutingFavoriteChance = 0.7f;

// minutes spent somewhere
static constexpr u32 skImplOutingMinutesMin = 45u;
static constexpr u32 skImplOutingMinutesMax = 150u;
static constexpr u32 skImplOutingEatMinutes = 75u;

// furthest people go for an outing
static constexpr csim::CalendarDuration skImplOutingTravelMax = (
	csim::calendar_minutes(75u)
);

// places a stroll passes
static constexpr u32 skImplOutingStrollLegsMin = 2u;
static constexpr u32 skImplOutingStrollLegsMax = 4u;

// places considered for each leg of a stroll
static constexpr u32 skImplOutingStrollSamples = 4u;

// furthest ahead free time is looked for
static constexpr csim::CalendarDuration skImplOutingAhead = (
	csim::calendar_hours(4u)
);

// chance a line of small talk invites everyone out, and that one accepts
static constexpr f32 skImplOutingInviteChance = 1.0f / 30.0f;
static constexpr f32 skImplOutingAcceptChance = 0.6f;

// when invitations are for, from now, and how long
static constexpr csim::CalendarDuration skImplOutingInviteSoonest = (
	csim::calendar_hours(1u)
);
static constexpr csim::CalendarDuration skImplOutingInviteLatest = (
	csim::calendar_hours(10u)
);
static constexpr csim::CalendarDuration skImplOutingInviteLength = (
	csim::calendar_hours(2u)
);

static
auto impl_outing_night(csim::CalendarTimestamp const timestamp) -> bool
{
	u32 const hour = csim::calendar_date(timestamp).hour;
	return hour >= skImplOutingNightStart || hour < skImplOutingNightEnd;
}

// free time from now until the next thing on the agenda
struct ImplOutingWindow {
	csim::ZonePosition position;
	u32 speed;
	csim::CalendarTimestamp start;
	csim::CalendarTimestamp end;
	// where to be by the end, if anywhere
	std::optional<csim::ZoneRegion> next;
	// what the person has read about opening hours, if anything
	csim::CharacterComponentComms const * comms;
};

// returns when the window ends for someone still at the position, who has to
//   get to wherever is next
static
auto impl_outing_window_end(
	ImplOutingWindow const & window,
	csim::ZonePosition const & position
) -> csim::CalendarTimestamp
{
	if (!window.next) { return window.end; }
	csim::CalendarDuration const travel = csim::character_agenda_travel_estimate(
		position,
		*window.next,
		window.speed
	);
	return { window.end.tick - std::min(window.end.tick, travel.ticks) };
}

// books a place at the venue for as long as fits, up to the length, and puts
//   it on the agenda
// returns false if it is closed, full, too far, or there is too little time
static
auto impl_outing_venue_go(
	csim::CharacterComponentAgenda & agenda,
	ImplOutingWindow const & window,
	csim::Venue const venue,
	csim::CharacterAgendaPurpose const purpose,
	csim::CalendarDuration const length
) -> bool
{
	// -- check if it opens any time soon, before looking up the way there
	csim::CalendarDuration const moment { 1u };
	bool const opens = (
		csim::venue_open(venue, window.start, window.start + moment)
		|| csim::venue_open(
			venue,
			window.start + skImplOutingTravelMax,
			window.start + skImplOutingTravelMax + moment
		)
	);
	if (!opens) { return false; }

	// -- time there
	csim::ZoneRegion const region = csim::venue_info(venue).region;
	csim::CalendarDuration const travel = (
		csim::character_agenda_travel_estimate(
			window.position,
			region,
			window.speed
		)
	);
	if (travel > skImplOutingTravelMax) { return false; }
	csim::CalendarTimestamp const arrival = window.start + travel;
	csim::CalendarTimestamp const end = (
		std::min(
			arrival + length,
			impl_outing_window_end(
				window,
				{
					.zone = csim::zone_region_zone(region),
					.position = csim::zone_region_bounds(region).min,
				}
			)
		)
	);
	csim::CalendarDuration const shortest = (
		csim::calendar_minutes(skImplOutingMinutesMin)
	);
	if (end < arrival + shortest) { return false; }

	// -- book
	if (!csim::venue_open(venue, arrival, end)) { return false; }
	if (window.comms) {
		std::optional<csim::WorldSite> const site = (
			csim::world_site_of_region(region)
		);
		for (csim::PublicHours const & hours : window.comms->hours) {
			if (
				site && hours.site == *site
				&& !csim::public_hours_open_for(hours, arrival, end)
			) {
				return false;
			}
		}
	}
	bool const booked = (
		csim::venue_book(
			venue,
			csim::VenueBooking { .start = window.start, .end = end, .seats = 1u }
		)
	);
	if (!booked) { return false; }

	// -- go
	bool const added = agenda.add(
		csim::CharacterAgendaEntry {
			.purpose = purpose,
			.region = region,
			.start = window.start,
			.end = end,
		}
	);
	SRAT_ASSERT(added);
	return true;
}

// liking at or below which a place is stayed away from
static constexpr i32 skImplOutingDisliked = -15;

// returns how much the venue is liked, from -100 to 100
static
auto impl_outing_venue_liking(
	csim::CharacterComponentMemory const * const memory,
	csim::Venue const venue
) -> i32
{
	std::optional<csim::WorldSite> const site = (
		csim::world_site_of_region(csim::venue_info(venue).region)
	);
	return memory && site ? memory->liking(*site) : 0;
}

// goes to eat at a tavern, the favorite one if there is room
static
auto impl_outing_eat(
	csim::CharacterComponentAgenda & agenda,
	ImplOutingWindow const & window,
	csim::CharacterComponentMemory const * const memory,
	csim::SampleStream & stream
) -> bool
{
	// -- taverns and cafes
	std::vector<csim::Venue> taverns {};
	for (csim::Venue const venue : csim::venues()) {
		csim::VenueKind const kind = csim::venue_info(venue).kind;
		bool const suits = (
			csim::venue_serves_food(kind) && !csim::venue_invite_only(kind)
		);
		if (!suits) { continue; }
		taverns.emplace_back(venue);
	}
	if (taverns.empty()) { return false; }

	// -- favorite first, or any other
	usize favorite = stream.nextU32Range(0u, static_cast<u32>(taverns.size()));
	for (usize index = 0u; index < taverns.size(); ++index) {
		i32 const liking = impl_outing_venue_liking(memory, taverns[index]);
		i32 const most = impl_outing_venue_liking(memory, taverns[favorite]);
		if (liking > most) { favorite = index; }
	}
	usize const other = (
		stream.nextU32Range(
			0u,
			static_cast<u32>(taverns.size())
		)
	);
	usize const first = (
		stream.nextChance(skImplOutingFavoriteChance) ? favorite : other
	);
	for (usize index = 0u; index < taverns.size(); ++index) {
		csim::Venue const tavern = taverns[(first + index) % taverns.size()];
		i32 const liking = impl_outing_venue_liking(memory, tavern);
		if (liking <= skImplOutingDisliked) { continue; }
		bool const went = (
			impl_outing_venue_go(
				agenda,
				window,
				tavern,
				csim::CharacterAgendaPurpose::Eat,
				csim::calendar_minutes(skImplOutingEatMinutes)
			)
		);
		if (went) { return true; }
	}
	return false;
}

// spends some time at any venue there is room at
static
auto impl_outing_visit(
	csim::CharacterComponentAgenda & agenda,
	ImplOutingWindow const & window,
	csim::CharacterComponentMemory const * const memory,
	csim::SampleStream & stream
) -> bool
{
	srat::slice<csim::Venue const> const venues = csim::venues();
	if (venues.empty()) { return false; }
	usize const first = (
		stream.nextU32Range(
			0u,
			static_cast<u32>(venues.size())
		)
	);
	csim::CalendarDuration const length = (
		csim::calendar_minutes(
			stream.nextU32Range(skImplOutingMinutesMin, skImplOutingMinutesMax + 1u)
		)
	);
	for (usize index = 0u; index < venues.size(); ++index) {
		csim::Venue const venue = venues[(first + index) % venues.size()];
		csim::VenueKind const kind = csim::venue_info(venue).kind;
		bool const suits = (
			csim::venue_leisurely(kind) && !csim::venue_invite_only(kind)
		);
		if (!suits) { continue; }
		i32 const liking = impl_outing_venue_liking(memory, venue);
		if (liking <= skImplOutingDisliked) { continue; }
		bool const went = (
			impl_outing_venue_go(
				agenda,
				window,
				venue,
				csim::CharacterAgendaPurpose::Visit,
				length
			)
		);
		if (went) { return true; }
	}
	return false;
}

// strolls past a few places, as far as time allows
static
auto impl_outing_stroll(
	csim::CharacterComponentAgenda & agenda,
	ImplOutingWindow const & window,
	srat::slice<csim::ZoneRegion const> const spots,
	csim::SampleStream & stream
) -> void
{
	if (spots.empty()) { return; }
	u32 const legs = (
		stream.nextU32Range(
			skImplOutingStrollLegsMin,
			skImplOutingStrollLegsMax + 1u
		)
	);
	csim::ZonePosition from = window.position;
	csim::CalendarTimestamp start = window.start;
	for (u32 leg = 0u; leg < legs; ++leg) {
		// -- next place, the nearest of a few
		csim::ZoneRegion spot {};
		csim::CalendarDuration walk { UINT64_MAX };
		for (u32 sample = 0u; sample < skImplOutingStrollSamples; ++sample) {
			csim::ZoneRegion const candidate = spots[
				stream.nextU32Range(0u, static_cast<u32>(spots.size()))
			];
			csim::CalendarDuration const estimate = (
				csim::character_agenda_travel_estimate(
					from,
					candidate,
					window.speed
				)
			);
			if (estimate >= walk) { continue; }
			spot = candidate;
			walk = estimate;
		}
		csim::CalendarTimestamp const end = start + walk;
		csim::ZonePosition const there {
			.zone = csim::zone_region_zone(spot),
			.position = csim::zone_region_bounds(spot).min,
		};
		if (end > impl_outing_window_end(window, there)) { return; }
		bool const added = agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Stroll,
				.region = spot,
				.start = start,
				.end = end,
			}
		);
		SRAT_ASSERT(added);

		// -- on from there
		start = end;
		from = there;
	}
}

// sends the character out if it has nothing better to do
static
auto impl_outing_plan_character(
	csim::CharactersOutingInfo const & outingInfo,
	entt::entity const character
) -> void
{
	// -- check if free
	entt::registry & registry = outingInfo.registry;
	csim::CalendarTimestamp const now = outingInfo.timestamp;
	auto const & activity = (
		registry.get<csim::CharacterComponentActivity>(character)
	);
	if (activity.kind != csim::CharacterActivityKind::Idle) { return; }
	auto & agenda = registry.get<csim::CharacterComponentAgenda>(character);
	if (agenda.agendaAtTimestamp(now)) { return; }
	if (csim::character_following(registry, character)) { return; }
	auto const * const conversation = (
		registry.try_get<csim::CharacterComponentConversation>(character)
	);
	if (conversation && conversation->conversation.id != 0u) { return; }

	// -- check if there was nothing to do just now
	auto * const errand = (
		registry.try_get<csim::CharacterComponentErrand>(character)
	);
	if (errand && now < errand->nextOuting) { return; }
	if (errand) { errand->nextOuting = now + skImplOutingLookAgain; }

	// -- free time
	std::optional<csim::CharacterAgendaEntry> const next = (
		agenda.entryAfterTimestamp(now)
	);
	csim::ZonePosition const position = (
		registry.get<csim::CharacterComponentPosition>(character).value
	);
	u32 const speed = (
		registry.get<csim::CharacterComponentMovement>(character).speed
	);
	csim::CalendarTimestamp const latest = now + skImplOutingAhead;
	csim::CalendarTimestamp end = latest;
	bool const soon = next && next->start < latest;
	if (soon) { end = next->start; }
	ImplOutingWindow const window {
		.position = position,
		.speed = speed,
		.start = now,
		.end = end,
		.next = soon ? std::optional { next->region } : std::nullopt,
		.comms = registry.try_get<csim::CharacterComponentComms>(character),
	};

	// -- hungry, eats out or is left to eat at home
	auto const * const memory = (
		registry.try_get<csim::CharacterComponentMemory>(character)
	);
	csim::CalendarTimestamp const hungryAt = (
		registry.get<csim::CharacterComponentHunger>(character).hungryAt
	);
	u64 const identity = entt::to_integral(character);
	if (hungryAt <= now) {
		csim::SampleStream stream = csim::SampleStream::create(
			csim::SampleStreamCreateInfo {
				.worldSeed = outingInfo.worldSeed,
				.time = hungryAt.tick,
				.entity = identity,
				.tag = csim::hash_tag("outing-eat"),
			}
		);
		bool const pantryEmpty = csim::household_food(
			registry.get<csim::CharacterComponentHousehold>(character).household
		) == 0u;
		bool const eatsOut = stream.nextChance(skImplOutingEatChance);
		if (!eatsOut && !pantryEmpty) { return; }
		bool const went = impl_outing_eat(agenda, window, memory, stream);
		if (went || !pantryEmpty) { return; }
	}

	// -- feels like it, which stays the same for a while
	csim::SampleStream stream = csim::SampleStream::create(
		csim::SampleStreamCreateInfo {
			.worldSeed = outingInfo.worldSeed,
			.time = (now.tick + identity) / skImplOutingMindInterval,
			.entity = identity,
			.tag = csim::hash_tag("outing-plan"),
		}
	);
	bool const night = impl_outing_night(now);
	f32 const chance = night ? skImplOutingNightChance : skImplOutingDayChance;
	if (!stream.nextChance(chance)) { return; }

	// -- somewhere, or a stroll
	bool const stroll = night || stream.nextChance(skImplOutingStrollChance);
	if (!stroll && impl_outing_visit(agenda, window, memory, stream)) { return; }
	impl_outing_stroll(agenda, window, outingInfo.strollSpots, stream);
}

// -----------------------------------------------------------------------------
// -- character outing
// -----------------------------------------------------------------------------

auto csim::characters_outing_plan(
	CharactersOutingInfo const & outingInfo
) -> void
{
	CalendarTimestamp const now = outingInfo.timestamp;
	venues_bookings_prune(now);

	// -- one after another, as they share the venues' seats
	auto const view = outingInfo.registry.view<
		CharacterComponentAgenda,
		CharacterComponentActivity,
		CharacterComponentHunger,
		CharacterComponentHousehold
	>();
	for (entt::entity const character : view) {
		u64 const stagger = entt::to_integral(character);
		if ((now.tick + stagger) % skImplOutingLookInterval != 0u) { continue; }
		impl_outing_plan_character(outingInfo, character);
	}
}

auto csim::characters_outing_accept(
	CharactersOutingInfo const & outingInfo
) -> void
{
	CalendarTimestamp const now = outingInfo.timestamp;
	if (now.tick == 0u) { return; }
	entt::registry & registry = outingInfo.registry;

	// -- last tick's spoken invitations, in log order
	CalendarTimestamp const previous = now - CalendarDuration { 1u };
	for (SpeechAction const & action : speech_log_at(previous)) {
		if (action.content.kind != CommunicationKind::Invitation) { continue; }
		if (!conversation_valid(action.conversation)) { continue; }
		CommunicationPlan const plan = action.content.plan;
		if (!registry.valid(action.speaker)) { continue; }

		// -- who comes along
		std::vector<entt::entity> party {};
		for (
			entt::entity const character
			: conversation_participants(action.conversation)
		) {
			auto const & agenda = (
				registry.get<CharacterComponentAgenda>(character)
			);
			if (agenda.overlapsFirm(plan.start, plan.end)) { continue; }
			SampleStream stream = SampleStream::create(
				SampleStreamCreateInfo {
					.worldSeed = outingInfo.worldSeed,
					.time = now.tick,
					.entity = entt::to_integral(character),
					.tag = hash_tag("outing-accept"),
				}
			);
			bool const accepts = (
				character == action.speaker
				|| stream.nextChance(skImplOutingAcceptChance)
			);
			if (accepts) { party.emplace_back(character); }
		}
		bool const together = (
			party.size() >= 2u
			&& std::ranges::contains(party, action.speaker)
		);
		if (!together) { continue; }

		// -- seats for all of them
		srat::slice<Venue const> const live = venues();
		auto const venue = (
			std::ranges::find_if(
				live,
				[&](Venue const candidate) {
					return venue_info(candidate).region == plan.region;
				}
			)
		);
		if (venue == live.end()) { continue; }
		bool const booked = (
			venue_book(
				*venue,
				VenueBooking {
					.start = plan.start,
					.end = plan.end,
					.seats = static_cast<u32>(party.size()),
				}
			)
		);
		if (!booked) { continue; }

		// -- everyone expects the others there
		character_appointment_add(
			CharacterAppointment {
				.region = plan.region,
				.start = plan.start,
				.length = plan.end - plan.start,
				.people = party,
			}
		);

		// -- ahead of anything casual
		for (entt::entity const character : party) {
			auto & agenda = registry.get<CharacterComponentAgenda>(character);
			agenda.clearCasual(plan.start, plan.end);
			bool const added = agenda.add(
				CharacterAgendaEntry {
					.purpose = CharacterAgendaPurpose::Meet,
					.region = plan.region,
					.start = plan.start,
					.end = plan.end,
				}
			);
			SRAT_ASSERT(added);
		}
	}
}

auto csim::character_outing_invite_pick(
	CharacterOutingInvitePickInfo const & pickInfo
) -> std::optional<CommunicationPlan>
{
	// -- feels like it, with nothing arranged yet
	if (venues().empty()) { return std::nullopt; }
	SampleStream stream = SampleStream::create(
		SampleStreamCreateInfo {
			.worldSeed = pickInfo.worldSeed,
			.time = pickInfo.timestamp.tick,
			.entity = entt::to_integral(pickInfo.speaker),
			.tag = hash_tag("outing-invite"),
		}
	);
	bool const feels = (
		pickInfo.eager || stream.nextChance(skImplOutingInviteChance)
	);
	if (!feels) { return std::nullopt; }
	auto const * const agenda = (
		pickInfo.registry.try_get<CharacterComponentAgenda>(pickInfo.speaker)
	);
	if (!agenda) { return std::nullopt; }
	for (CharacterAgendaEntry const & entry : agenda->entries()) {
		bool const arranged = entry.purpose == CharacterAgendaPurpose::Meet;
		if (arranged) { return std::nullopt; }
	}

	// -- first time that suits, on the hour or half past
	Venue const venue = venues()[
		stream.nextU32Range(0u, static_cast<u32>(venues().size()))
	];
	if (!venue_leisurely(venue_info(venue).kind)) { return std::nullopt; }
	CalendarDuration const travel = (
		character_agenda_travel_estimate(
			pickInfo.registry.get<CharacterComponentPosition>(
				pickInfo.speaker
			).value,
			venue_info(venue).region,
			pickInfo.registry.get<CharacterComponentMovement>(
				pickInfo.speaker
			).speed
		)
	);
	if (travel > skImplOutingTravelMax) { return std::nullopt; }
	CalendarTimestamp const soonest = (
		pickInfo.timestamp + skImplOutingInviteSoonest
	);
	u64 const step = skImplOutingMindInterval;
	CalendarTimestamp const first { (soonest.tick + step - 1u) / step * step };
	CalendarTimestamp const latest = (
		pickInfo.timestamp + skImplOutingInviteLatest
	);
	for (
		CalendarTimestamp start = first;
		start <= latest;
		start = start + CalendarDuration { step }
	) {
		CalendarTimestamp const end = start + skImplOutingInviteLength;
		if (impl_outing_night(start)) { continue; }
		if (agenda->overlapsFirm(start, end)) { continue; }
		if (!venue_open(venue, start, end)) { continue; }
		u32 const free = venue_seats_free(venue, start, end);
		if (free < pickInfo.participantCount) { continue; }
		return CommunicationPlan {
			.region = venue_info(venue).region,
			.start = start,
			.end = end,
		};
	}
	return std::nullopt;
}

auto csim::characters_outing_schedule_add(
	Schedule const schedule,
	u64 const worldSeed,
	srat::slice<ZoneRegion const> const strollSpots
) -> void
{
	std::vector<ZoneRegion> const spots(strollSpots.begin(), strollSpots.end());

	// -- accept
	srat::array<ScheduleSection, 5> const acceptSections {{
		schedule_section_write<CharacterAppointment>(),
		schedule_section_read<SpeechAction>(),
		schedule_section_read<Conversation>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<Venue>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-outing-accept",
			.sections = { acceptSections.ptr(), acceptSections.size() },
			.fn = [worldSeed](ScheduleSystemContext const & context) {
				characters_outing_accept(
					CharactersOutingInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
						.strollSpots = {},
					}
				);
			},
		}
	);

	// -- plan
	srat::array<ScheduleSection, 14> const planSections {{
		schedule_section_write<CharacterComponentErrand>(),
		schedule_section_read<CharacterComponentComms>(),
		schedule_section_read<CharacterComponentFollow>(),
		schedule_section_read<CharacterComponentMemory>(),
		schedule_section_read<TransitVehicle>(),
		schedule_section_read<CharacterComponentPosition>(),
		schedule_section_read<CharacterComponentMovement>(),
		schedule_section_read<CharacterComponentActivity>(),
		schedule_section_read<CharacterComponentHunger>(),
		schedule_section_read<CharacterComponentHousehold>(),
		schedule_section_read<CharacterComponentConversation>(),
		schedule_section_read<Household>(),
		schedule_section_write<CharacterComponentAgenda>(),
		schedule_section_write<Venue>(),
	}};
	schedule_system_add(
		schedule,
		ScheduleSystemCreateInfo {
			.name = "character-outing-plan",
			.sections = { planSections.ptr(), planSections.size() },
			.fn = [worldSeed, spots](ScheduleSystemContext const & context) {
				characters_outing_plan(
					CharactersOutingInfo {
						.registry = context.registry,
						.timestamp = context.timestamp,
						.worldSeed = worldSeed,
						.strollSpots = { spots.data(), spots.size() },
					}
				);
			},
		}
	);
}
