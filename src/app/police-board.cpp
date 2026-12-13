#include <app/police-board.hpp>

#include <sim/address.hpp>
#include <sim/character-name.hpp>
#include <sim/crime.hpp>
#include <sim/household.hpp>
#include <sim/police.hpp>
#include <sim/world-site.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

namespace logic = csim::logic;
namespace api = csim::api;

// node ids, by kind: people by their resolved index, statements by the first
//   of their group, places in the order the case came across them
static constexpr int skImplBoardPersonBase = 1000000;
static constexpr int skImplBoardStatementBase = 2000000;
static constexpr int skImplBoardPlaceBase = 3000000;

// the layout, in board units, which are pixels at a zoom of one
static constexpr srat::array<f32, 3> skImplBoardColumnX {{
	0.0f, 380.0f, 760.0f,
}};
static constexpr f32 skImplBoardGap = 40.0f;
static constexpr f32 skImplBoardPadding = 8.0f;
static constexpr f32 skImplBoardIcon = 14.0f;
static constexpr f32 skImplBoardMinWidth = 150.0f;

// how far it zooms either way, and by how much a notch of the wheel
static constexpr f32 skImplBoardZoomLeast = 0.3f;
static constexpr f32 skImplBoardZoomMost = 2.5f;
static constexpr f32 skImplBoardZoomStep = 1.12f;

// how close the mouse has to be to an edge to pick it, in pixels
static constexpr f32 skImplBoardEdgePick = 5.0f;

// the timeline: how long a slice is, and how wide an hour is drawn
static constexpr u64 skImplTimelineSliceTicks = (
	csim::calendar_minutes(10u).ticks
);
static constexpr f32 skImplTimelineHeight = 104.0f;

// how wide an hour can be drawn, zoomed all the way out and in, and how far
//   apart ticks, and labelled ticks, are at least, in pixels
static constexpr f32 skImplTimelineHourLeast = 4.0f;
static constexpr f32 skImplTimelineHourMost = 6000.0f;
static constexpr f32 skImplTimelineTickGap = 10.0f;
static constexpr f32 skImplTimelineLabelGap = 80.0f;

namespace
{
	struct ImplBoardNode {
		int id;
		logic::PoliceNodeKind kind;
		// the resolved person, for people
		u32 person { logic::skPoliceNone };
		// every statement folded into it, for statements
		std::vector<u32> statements {};
		api::Place place { 0u };
		// id checks, records and the like
		bool routine { false };
		bool visible { true };
		bool faded { false };
		std::string title {};
		std::vector<std::string> lines {};
		// in board units
		ImVec2 size { 0.0f, 0.0f };
		// the timeline slice it falls in, for statements
		std::optional<i64> slice {};
	};

	struct ImplBoardLink {
		int id;
		int from;
		int to;
		logic::PoliceLinkReason reason;
		i32 weight;
		bool visible { true };
		bool faded { false };
	};

	struct ImplBoard {
		std::vector<ImplBoardNode> nodes {};
		std::vector<ImplBoardLink> links {};

		[[nodiscard]]
		auto node(int const id) -> ImplBoardNode *
		{
			for (ImplBoardNode & each : nodes) {
				if (each.id == id) { return &each; }
			}
			return nullptr;
		}
	};
}

static
auto impl_board_column(logic::PoliceNodeKind const kind) -> u32
{
	switch (kind) {
		case logic::PoliceNodeKind::Person: return 0u;
		case logic::PoliceNodeKind::Statement: return 1u;
		case logic::PoliceNodeKind::Place: return 2u;
	}
	return 0u;
}

// returns true if the statement is routine, which is hidden unless asked for
static
auto impl_board_routine(logic::PoliceStatementKind const kind) -> bool
{
	return (
		kind == logic::PoliceStatementKind::IdChecked
		|| kind == logic::PoliceStatementKind::NothingSeen
		|| kind == logic::PoliceStatementKind::Records
	);
}

// returns true if the link only says where someone belongs, which doesn't keep
//   anyone on the board on its own
static
auto impl_board_belonging(logic::PoliceLinkReason const reason) -> bool
{
	return (
		reason == logic::PoliceLinkReason::LivesAt
		|| reason == logic::PoliceLinkReason::WorksAt
	);
}

static
auto impl_board_score(
	logic::PoliceCase const & policeCase,
	u32 const person
) -> std::optional<i32>
{
	auto const it = std::ranges::find(
		policeCase.suspects,
		person,
		&logic::PoliceSuspect::person
	);
	if (it == policeCase.suspects.end()) { return std::nullopt; }
	return it->score;
}

static
auto impl_board_time(csim::CalendarTimestamp const at) -> std::string
{
	csim::CalendarDate const date = csim::calendar_date(at);
	return std::format(
		"day {} {:02}:{:02}",
		csim::calendar_day_index(at),
		date.hour,
		date.minute
	);
}

static
auto impl_board_clock(csim::CalendarTimestamp const at) -> std::string
{
	csim::CalendarDate const date = csim::calendar_date(at);
	return std::format("{:02}:{:02}", date.hour, date.minute);
}

static
auto impl_board_real_name(
	entt::registry const & registry,
	entt::entity const character
) -> std::string
{
	if (character == entt::null || !registry.valid(character)) {
		return "nobody";
	}
	auto const * const name = (
		registry.try_get<csim::CharacterComponentName>(character)
	);
	return name ? csim::character_name_text(name->value) : "someone";
}

static
auto impl_board_thief(logic::PoliceCase const & policeCase) -> entt::entity
{
	u32 const crime = csim::police_case_crime(policeCase.id);
	if (crime >= csim::crimes().size()) { return entt::null; }
	return csim::crimes()[crime].thief;
}

static
auto impl_board_who(u32 const person) -> std::string
{
	if (person == logic::skPoliceNone) { return "someone anonymous"; }
	return logic::police_person_text(person);
}

static
auto impl_board_officer(
	entt::registry const & registry,
	std::optional<api::IdNumber> const officer
) -> std::string
{
	if (!officer) { return "the station"; }
	return impl_board_real_name(registry, csim::police_entity_of(*officer));
}

// -----------------------------------------------------------------------------
// -- what things are, in words
// -----------------------------------------------------------------------------

auto csim::app_police_place_label(
	entt::registry const & registry,
	api::Place const place
) -> std::string
{
	WorldSite const site = police_site_of(place);
	if (!world_site_valid(site)) { return "somewhere"; }
	std::optional<std::string_view> const address = address_of_site(site);
	if (address) { return std::string { *address }; }
	if (world_site_kind(site) == WorldSiteKind::Home) {
		for (Household const household : households()) {
			if (household_home(household) != site) { continue; }
			std::string const name = impl_board_real_name(
				registry,
				household_leader(household)
			);
			usize const space = name.rfind(' ');
			std::string const family = (
				space == std::string::npos ? name : name.substr(space + 1u)
			);
			return std::format("the {} house", family);
		}
	}
	return std::string { world_site_name(site) };
}

static
auto impl_board_action(logic::PoliceCase const & policeCase) -> char const *
{
	return (
		policeCase.action == csim::MemoryAction::BreakIn ? "break-in" : "theft"
	);
}

// returns a short name for a kind of statement, as a node's title
static
auto impl_board_statement_title(
	logic::PoliceStatementKind const kind
) -> char const *
{
	switch (kind) {
		case logic::PoliceStatementKind::ReportLive:
			return "call, as it happened";
		case logic::PoliceStatementKind::Report: return "call";
		case logic::PoliceStatementKind::Accusation: return "accusation";
		case logic::PoliceStatementKind::SeenInside: return "seen inside";
		case logic::PoliceStatementKind::SeenNear: return "seen nearby";
		case logic::PoliceStatementKind::NothingSeen: return "saw nobody";
		case logic::PoliceStatementKind::Refused: return "won't say where";
		case logic::PoliceStatementKind::Alibi: return "alibi";
		case logic::PoliceStatementKind::Whereabouts: return "seen elsewhere";
		case logic::PoliceStatementKind::IdChecked: return "id checked";
		case logic::PoliceStatementKind::IdRefused: return "refused id";
		case logic::PoliceStatementKind::Arrested: return "arrested";
		case logic::PoliceStatementKind::Records: return "records";
		case logic::PoliceStatementKind::Described: return "described";
		case logic::PoliceStatementKind::Relations: return "close to";
		case logic::PoliceStatementKind::Count: break;
	}
	return "?";
}

// returns what a witness made out, and who it took them for, in words
static
auto impl_board_seen(
	logic::PoliceStatement const & statement,
	std::string const & subject
) -> std::string
{
	std::string text = (
		statement.looks.count() == 0u
		? std::string { "Made out nothing of their looks" }
		: std::format(
			"Made out {} details of their looks, {}% sure",
			statement.looks.count(),
			statement.looksConfidence
		)
	);
	if (statement.subject != logic::skPoliceNone) {
		text += std::format(
			"; thinks it was {}, {}% sure, {}",
			subject,
			statement.suspectedConfidence,
			statement.faceSeen ? "having seen the face" : "without seeing the face"
		);
	}
	return text + ".";
}

// returns what a statement means, in a sentence
static
auto impl_board_statement_meaning(
	entt::registry const & registry,
	logic::PoliceCase const & policeCase,
	logic::PoliceStatement const & statement
) -> std::string
{
	std::string const source = impl_board_who(statement.source);
	std::string const subject = impl_board_who(statement.subject);
	std::string const place = (
		statement.place
		? csim::app_police_place_label(registry, *statement.place)
		: std::string { "somewhere" }
	);
	std::string const at = impl_board_clock(statement.at);
	std::string const officer = impl_board_officer(registry, statement.officer);
	switch (statement.kind) {
		case logic::PoliceStatementKind::ReportLive:
			return std::format(
				"{} called the tip line while it was happening: a {} at {}. {}",
				source,
				impl_board_action(policeCase),
				place,
				impl_board_seen(statement, subject)
			);
		case logic::PoliceStatementKind::Report:
			return std::format(
				"{} called the tip line about a {} at {}, around {}. {}",
				source,
				impl_board_action(policeCase),
				place,
				at,
				impl_board_seen(statement, subject)
			);
		case logic::PoliceStatementKind::Accusation:
			return std::format("{} believes {} did it.", source, subject);
		case logic::PoliceStatementKind::SeenInside:
			return std::format(
				"{} saw someone inside {} around {}. {}",
				source,
				place,
				at,
				impl_board_seen(statement, subject)
			);
		case logic::PoliceStatementKind::SeenNear:
			return std::format(
				"{} saw someone at or about {} around {}. {}",
				source,
				place,
				at,
				impl_board_seen(statement, subject)
			);
		case logic::PoliceStatementKind::NothingSeen:
			return std::format(
				"{} was asked who they saw about {} when it happened, and saw "
				"nobody.",
				source,
				place
			);
		case logic::PoliceStatementKind::Refused:
			return std::format(
				"{} was asked where they were when it happened, and wouldn't "
				"say.",
				subject
			);
		case logic::PoliceStatementKind::Alibi:
			if (!statement.place) {
				return std::format(
					"{} doesn't remember where they were when it happened.",
					subject
				);
			}
			return std::format(
				"{} says they were at {} when it happened.",
				subject,
				place
			);
		case logic::PoliceStatementKind::Whereabouts:
			return std::format(
				"{} says {} was at {} around {}.",
				source,
				subject,
				place,
				at
			);
		case logic::PoliceStatementKind::IdChecked:
			return std::format(
				"{} saw {}'s id{}.",
				officer,
				subject,
				(
					statement.place
					? std::format(", which says they live at {}", place)
					: std::string {}
				)
			);
		case logic::PoliceStatementKind::IdRefused:
			return std::format("{} wouldn't show {} their id.", subject, officer);
		case logic::PoliceStatementKind::Arrested:
			return std::format(
				"{} caught {} running from the scene, and held them.",
				officer,
				subject
			);
		case logic::PoliceStatementKind::Records:
			return std::format(
				"The town's records give {}'s home as {}.",
				subject,
				place
			);
		case logic::PoliceStatementKind::Described:
			return std::format(
				"Someone who knows {} described them, {} details, {}% sure.",
				subject,
				statement.looks.count(),
				statement.looksConfidence
			);
		case logic::PoliceStatementKind::Relations:
			return std::format(
				"Someone who knows {} said who they are close to.",
				subject
			);
		case logic::PoliceStatementKind::Count: break;
	}
	return "?";
}

static
auto impl_board_link_name(
	logic::PoliceLinkReason const reason
) -> char const *
{
	switch (reason) {
		case logic::PoliceLinkReason::Said: return "said";
		case logic::PoliceLinkReason::About: return "about";
		case logic::PoliceLinkReason::At: return "at";
		case logic::PoliceLinkReason::LivesAt:
		case logic::PoliceLinkReason::WorksAt:
			return "lives or works at";
		case logic::PoliceLinkReason::NameMatches:
		case logic::PoliceLinkReason::LooksMatch:
		case logic::PoliceLinkReason::LooksLike:
			return "looks like";
		case logic::PoliceLinkReason::Contradicts: return "contradicts";
		case logic::PoliceLinkReason::Corroborates: return "backs up";
		case logic::PoliceLinkReason::OtherCase: return "other case";
		case logic::PoliceLinkReason::Count: break;
	}
	return "?";
}

static
auto impl_board_link_color(logic::PoliceLinkReason const reason) -> ImU32
{
	switch (reason) {
		case logic::PoliceLinkReason::Said: return IM_COL32(160, 160, 160, 255);
		case logic::PoliceLinkReason::About: return IM_COL32(255, 150, 70, 255);
		case logic::PoliceLinkReason::At: return IM_COL32(120, 140, 230, 255);
		case logic::PoliceLinkReason::LivesAt:
		case logic::PoliceLinkReason::WorksAt:
			return IM_COL32(100, 200, 100, 255);
		case logic::PoliceLinkReason::NameMatches:
		case logic::PoliceLinkReason::LooksMatch:
		case logic::PoliceLinkReason::LooksLike:
			return IM_COL32(230, 230, 80, 255);
		case logic::PoliceLinkReason::Contradicts:
			return IM_COL32(255, 70, 70, 255);
		case logic::PoliceLinkReason::Corroborates:
			return IM_COL32(70, 255, 170, 255);
		case logic::PoliceLinkReason::OtherCase:
			return IM_COL32(230, 100, 230, 255);
		case logic::PoliceLinkReason::Count: break;
	}
	return IM_COL32(180, 180, 180, 255);
}

// returns the colour with its alpha scaled
static
auto impl_board_alpha(ImU32 const color, f32 const alpha) -> ImU32
{
	u32 const a = (color >> IM_COL32_A_SHIFT) & 0xFFu;
	u32 const scaled = static_cast<u32>(static_cast<f32>(a) * alpha);
	return (color & ~IM_COL32_A_MASK) | (scaled << IM_COL32_A_SHIFT);
}

// -----------------------------------------------------------------------------
// -- building the board
// -----------------------------------------------------------------------------

// returns the node a case node stands for on the board, adding it if new
static
auto impl_board_node_of(
	ImplBoard & board,
	logic::PoliceCase const & policeCase,
	std::vector<u64> & places,
	logic::PoliceNode const node
) -> int
{
	switch (node.kind) {
		case logic::PoliceNodeKind::Person: {
			u32 const person = (
				logic::police_person_resolve(static_cast<u32>(node.index))
			);
			int const id = skImplBoardPersonBase + static_cast<int>(person);
			if (!board.node(id)) {
				board.nodes.emplace_back(
					ImplBoardNode {
						.id = id,
						.kind = node.kind,
						.person = person,
					}
				);
			}
			return id;
		}
		case logic::PoliceNodeKind::Statement: {
			// -- routine ones of a kind about the same person fold together
			u32 const index = static_cast<u32>(node.index);
			logic::PoliceStatement const & statement = (
				policeCase.statements[index]
			);
			auto const who = [](u32 const person) {
				return (
					person == logic::skPoliceNone
					? person
					: logic::police_person_resolve(person)
				);
			};
			auto const same = [&](logic::PoliceStatement const & other) {
				return (
					other.kind == statement.kind
					&& who(other.subject) == who(statement.subject)
					&& who(other.source) == who(statement.source)
				);
			};
			bool const routine = impl_board_routine(statement.kind);
			u32 first = index;
			if (routine) {
				for (u32 other = 0u; other < index; ++other) {
					if (same(policeCase.statements[other])) {
						first = other;
						break;
					}
				}
			}
			int const id = skImplBoardStatementBase + static_cast<int>(first);
			ImplBoardNode * const found = board.node(id);
			if (found) {
				if (!std::ranges::contains(found->statements, index)) {
					found->statements.emplace_back(index);
				}
				return id;
			}
			board.nodes.emplace_back(
				ImplBoardNode {
					.id = id,
					.kind = node.kind,
					.statements = { index },
					.routine = routine,
				}
			);
			return id;
		}
		case logic::PoliceNodeKind::Place: {
			auto const it = std::ranges::find(places, node.index);
			usize const at = static_cast<usize>(it - places.begin());
			if (it == places.end()) { places.emplace_back(node.index); }
			int const id = skImplBoardPlaceBase + static_cast<int>(at);
			if (!board.node(id)) {
				board.nodes.emplace_back(
					ImplBoardNode {
						.id = id,
						.kind = node.kind,
						.place = api::Place { node.index },
					}
				);
			}
			return id;
		}
	}
	return 0;
}

// returns the case as a board, people folded into who they turned out to be
static
auto impl_board_build(logic::PoliceCase const & policeCase) -> ImplBoard
{
	ImplBoard board {};
	std::vector<u64> places { policeCase.place.id };
	(void)impl_board_node_of(
		board,
		policeCase,
		places,
		{ logic::PoliceNodeKind::Place, policeCase.place.id }
	);
	for (u32 index = 0u; index < policeCase.statements.size(); ++index) {
		(void)impl_board_node_of(
			board,
			policeCase,
			places,
			{ logic::PoliceNodeKind::Statement, index }
		);
	}
	for (u32 index = 0u; index < policeCase.links.size(); ++index) {
		logic::PoliceLink const & link = policeCase.links[index];

		// -- that something happened at the scene goes without saying
		bool const scene = (
			link.reason == logic::PoliceLinkReason::At
			&& link.to.kind == logic::PoliceNodeKind::Place
			&& link.to.index == policeCase.place.id
		);
		if (scene) { continue; }
		int const from = (
			impl_board_node_of(board, policeCase, places, link.from)
		);
		int const to = impl_board_node_of(board, policeCase, places, link.to);
		if (from == to) { continue; }

		// -- the same link from folded statements counts once, all together
		auto const same = std::ranges::find_if(
			board.links,
			[&](ImplBoardLink const & other) {
				return (
					other.from == from
					&& other.to == to
					&& other.reason == link.reason
				);
			}
		);
		if (same != board.links.end()) {
			same->weight += link.weight;
			continue;
		}
		board.links.emplace_back(
			ImplBoardLink {
				.id = static_cast<int>(index),
				.from = from,
				.to = to,
				.reason = link.reason,
				.weight = link.weight,
			}
		);
	}
	return board;
}

// works out what shows: routine statements only when asked for, only what
//   touches the suspect, nothing closed, and nothing left dangling
static
auto impl_board_filter(
	ImplBoard & board,
	logic::PoliceCase const & policeCase,
	csim::AppPoliceBoardState const & state
) -> void
{
	auto const visible = [&](int const id) {
		ImplBoardNode const * const node = board.node(id);
		return node && node->visible;
	};
	auto const other = [](ImplBoardLink const & link, int const id) {
		return link.from == id ? link.to : link.to == id ? link.from : 0;
	};

	// -- routine, and closed
	for (ImplBoardNode & node : board.nodes) {
		node.visible = (
			(state.routine || !node.routine)
			&& !std::ranges::contains(state.closed, node.id)
		);
		node.faded = std::ranges::contains(state.faded, node.id);
	}

	// -- only the suspect, what touches them, and one step on, and the scene
	if (state.suspect) {
		int const self = (
			skImplBoardPersonBase + static_cast<int>(*state.suspect)
		);
		std::vector<int> keep { self };
		auto const near = [&](int const id) {
			for (ImplBoardLink const & link : board.links) {
				int const there = other(link, id);
				if (there != 0) { keep.emplace_back(there); }
			}
		};
		near(self);
		std::vector<int> const first = keep;
		for (int const id : first) {
			ImplBoardNode const * const node = board.node(id);
			if (node && node->kind == logic::PoliceNodeKind::Statement) {
				near(id);
			}
		}
		for (ImplBoardNode & node : board.nodes) {
			bool const scene = (
				node.kind == logic::PoliceNodeKind::Place
				&& node.place == policeCase.place
			);
			node.visible = (
				node.visible
				&& (scene || std::ranges::contains(keep, node.id))
			);
		}
	}

	// -- statements about nobody still shown go too, and so do people and
	//   places nothing shown leads to
	for (ImplBoardNode & node : board.nodes) {
		if (!node.visible || node.kind != logic::PoliceNodeKind::Statement) {
			continue;
		}
		bool people = false;
		bool shown = false;
		for (ImplBoardLink const & link : board.links) {
			int const there = other(link, node.id);
			if (there < skImplBoardPersonBase) { continue; }
			if (there >= skImplBoardStatementBase) { continue; }
			people = true;
			shown = shown || visible(there);
		}
		node.visible = !people || shown;
	}
	for (ImplBoardNode & node : board.nodes) {
		if (!node.visible || node.kind == logic::PoliceNodeKind::Statement) {
			continue;
		}
		bool const person = node.kind == logic::PoliceNodeKind::Person;
		bool const kept = (
			(
				person
				&& (
					state.suspect == node.person
					|| (
						!state.suspect
						&& impl_board_score(policeCase, node.person)
					)
				)
			)
			|| (
				node.kind == logic::PoliceNodeKind::Place
				&& node.place == policeCase.place
			)
		);
		if (kept) { continue; }
		bool linked = false;
		for (ImplBoardLink const & link : board.links) {
			int const there = other(link, node.id);
			if (there == 0 || !visible(there)) { continue; }
			if (impl_board_belonging(link.reason) && !state.routine) {
				continue;
			}
			linked = true;
		}
		node.visible = linked;
	}
	for (ImplBoardLink & link : board.links) {
		link.visible = visible(link.from) && visible(link.to);
		ImplBoardNode const * const from = board.node(link.from);
		ImplBoardNode const * const to = board.node(link.to);
		link.faded = (from && from->faded) || (to && to->faded);
	}
}

// fills in what each node says, and how big it is at a zoom of one
static
auto impl_board_describe(
	ImplBoard & board,
	logic::PoliceCase const & policeCase,
	csim::AppPolicePanelInfo const & info
) -> void
{
	for (ImplBoardNode & node : board.nodes) {
		switch (node.kind) {
			case logic::PoliceNodeKind::Person: {
				node.title = logic::police_person_text(node.person);
				logic::PoliceCandidate const * const candidate = (
					logic::police_case_candidate(policeCase, node.person)
				);
				if (candidate) {
					node.lines.emplace_back(
						candidate->ruledOut
						? std::string { "ruled out" }
						: std::format("{}% match", candidate->match)
					);
					if (candidate->coverage > 0u) {
						node.lines.emplace_back(
							std::format(
								"fits {}% of the persona",
								candidate->fit
							)
						);
					}
				}
				if (node.person == policeCase.personaPerson) {
					node.lines.emplace_back(
						std::format(
							"from {} sightings",
							policeCase.persona.sightings
						)
					);
				}
				logic::PolicePerson const & person = (
					logic::police_people()[node.person]
				);
				if (person.officer) { node.lines.emplace_back("officer"); }
				if (person.home && *person.home == policeCase.place) {
					node.lines.emplace_back("lives there");
				}
				entt::entity const entity = (
					person.id ? csim::police_entity_of(*person.id) : entt::null
				);
				bool const held = entity != entt::null && std::ranges::any_of(
					csim::police_custody(),
					[&](csim::PoliceCustody const & custody) {
						return custody.entity == entity;
					}
				);
				if (held) { node.lines.emplace_back("held"); }
				bool const thief = (
					info.state.revealTruth
					&& entity != entt::null
					&& entity == impl_board_thief(policeCase)
				);
				if (thief) { node.lines.emplace_back("really did it"); }
				break;
			}
			case logic::PoliceNodeKind::Statement: {
				logic::PoliceStatement const & statement = (
					policeCase.statements[node.statements[0]]
				);
				node.title = impl_board_statement_title(statement.kind);
				if (node.statements.size() > 1u) {
					node.title += std::format(" x{}", node.statements.size());
				}
				node.lines.emplace_back(impl_board_clock(statement.taken));
				node.slice = static_cast<i64>(
					statement.taken.tick / skImplTimelineSliceTicks
				);
				break;
			}
			case logic::PoliceNodeKind::Place:
				node.title = (
					csim::app_police_place_label(info.registry, node.place)
				);
				if (node.place == policeCase.place) {
					node.lines.emplace_back("the scene");
				}
				break;
		}

		// -- as wide as its words, and its buttons
		f32 const icons = (
			node.kind == logic::PoliceNodeKind::Statement ? 3.0f : 2.0f
		);
		f32 width = (
			ImGui::CalcTextSize(node.title.c_str()).x
			+ icons * (skImplBoardIcon + 4.0f) + 8.0f
		);
		for (std::string const & line : node.lines) {
			width = std::max(width, ImGui::CalcTextSize(line.c_str()).x);
		}
		f32 const line = ImGui::GetTextLineHeight();
		node.size = {
			std::max(width + skImplBoardPadding * 2.0f, skImplBoardMinWidth),
			(
				line * static_cast<f32>(1u + node.lines.size())
				+ skImplBoardPadding * 2.0f + 4.0f
			),
		};
	}
}

// gives any node without a place one at the bottom of its column, every node
//   when the board is to be laid out again
static
auto impl_board_layout(
	csim::AppPoliceBoardState & state,
	ImplBoard & board,
	logic::PoliceCase const & policeCase
) -> void
{
	if (state.relayout) {
		state.positions.clear();
		state.relayout = false;
	}

	// -- where each column goes on from
	srat::array<f32, 3> ends {{ 0.0f, 0.0f, 0.0f }};
	for (ImplBoardNode const & node : board.nodes) {
		auto const it = state.positions.find(node.id);
		if (!node.visible || it == state.positions.end()) { continue; }
		u32 const column = impl_board_column(node.kind);
		ends[column] = std::max(
			ends[column],
			it->second.y + node.size.y + skImplBoardGap
		);
	}

	// -- people by how much is held against them, the rest as they came
	std::vector<ImplBoardNode *> fresh {};
	for (ImplBoardNode & node : board.nodes) {
		if (node.visible && !state.positions.contains(node.id)) {
			fresh.emplace_back(&node);
		}
	}
	std::ranges::stable_sort(
		fresh,
		[&](ImplBoardNode const * const a, ImplBoardNode const * const b) {
			if (a->kind != b->kind) { return a->kind < b->kind; }
			if (a->kind != logic::PoliceNodeKind::Person) {
				return a->id < b->id;
			}
			return (
				impl_board_score(policeCase, a->person).value_or(0)
				> impl_board_score(policeCase, b->person).value_or(0)
			);
		}
	);
	for (ImplBoardNode * const node : fresh) {
		u32 const column = impl_board_column(node->kind);
		state.positions[node->id] = (
			ImVec2(skImplBoardColumnX[column], ends[column])
		);
		ends[column] += node->size.y + skImplBoardGap;
	}
}

// returns the case's board, filtered, described and laid out
static
auto impl_board_prepare(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> ImplBoard
{
	csim::AppPoliceBoardState & state = info.state.boards[policeCase.id];
	ImplBoard board = impl_board_build(policeCase);
	impl_board_filter(board, policeCase, state);
	impl_board_describe(board, policeCase, info);
	return board;
}

// -----------------------------------------------------------------------------
// -- drawing the board
// -----------------------------------------------------------------------------

namespace
{
	enum struct ImplIcon : u8 {
		Close,
		Eye,
		Clock,
	};

	// a node's box on screen
	struct ImplBox {
		ImplBoardNode * node;
		ImVec2 min;
		ImVec2 max;
	};

	// an edge on screen, from where it leaves one box to where it meets the
	//   other
	struct ImplEdge {
		ImplBoardLink const * link;
		ImVec2 a;
		ImVec2 b;
	};
}

static
auto impl_board_node_color(
	ImplBoardNode const & node,
	logic::PoliceCase const & policeCase,
	std::optional<u32> const suspect
) -> ImU32
{
	switch (node.kind) {
		case logic::PoliceNodeKind::Person: {
			if (suspect == node.person) { return IM_COL32(150, 50, 50, 255); }
			std::optional<i32> const score = (
				impl_board_score(policeCase, node.person)
			);
			f32 const heat = (
				score ? std::min(static_cast<f32>(*score) / 100.0f, 1.0f) : 0.0f
			);
			return IM_COL32(
				static_cast<int>(60.0f + heat * 70.0f),
				static_cast<int>(70.0f - heat * 20.0f),
				static_cast<int>(90.0f - heat * 40.0f),
				255
			);
		}
		case logic::PoliceNodeKind::Statement:
			return node.routine
				? IM_COL32(65, 65, 65, 255)
				: IM_COL32(100, 82, 45, 255);
		case logic::PoliceNodeKind::Place:
			return IM_COL32(45, 65, 120, 255);
	}
	return IM_COL32(80, 80, 80, 255);
}

static
auto impl_board_icon_draw(
	ImDrawList * const draw,
	ImVec2 const min,
	f32 const size,
	ImplIcon const icon,
	ImU32 const color
) -> void
{
	ImVec2 const center { min.x + size * 0.5f, min.y + size * 0.5f };
	f32 const r = size * 0.4f;
	f32 const line = std::max(1.0f, size * 0.1f);
	switch (icon) {
		case ImplIcon::Clock:
			draw->AddCircle(center, r, color, 0, line);
			draw->AddLine(center, { center.x, center.y - r * 0.7f }, color, line);
			draw->AddLine(center, { center.x + r * 0.5f, center.y }, color, line);
			break;
		case ImplIcon::Eye:
			draw->AddEllipse(center, { r, r * 0.55f }, color, 0.0f, 0, line);
			draw->AddCircleFilled(center, r * 0.3f, color);
			break;
		case ImplIcon::Close: {
			f32 const d = r * 0.7f;
			draw->AddLine(
				{ center.x - d, center.y - d },
				{ center.x + d, center.y + d },
				color,
				line
			);
			draw->AddLine(
				{ center.x + d, center.y - d },
				{ center.x - d, center.y + d },
				color,
				line
			);
			break;
		}
	}
}

// returns where the line from the box's middle towards the point leaves it
static
auto impl_board_edge_point(
	ImVec2 const min,
	ImVec2 const max,
	ImVec2 const toward
) -> ImVec2
{
	ImVec2 const middle { (min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f };
	ImVec2 const half { (max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f };
	ImVec2 const d { toward.x - middle.x, toward.y - middle.y };
	if (std::abs(d.x) < 0.001f && std::abs(d.y) < 0.001f) { return middle; }
	f32 const tx = std::abs(d.x) > 0.001f ? half.x / std::abs(d.x) : 1e9f;
	f32 const ty = std::abs(d.y) > 0.001f ? half.y / std::abs(d.y) : 1e9f;
	f32 const t = std::min(tx, ty);
	return { middle.x + d.x * t, middle.y + d.y * t };
}

// returns how far the point is from the segment
static
auto impl_board_segment_distance(
	ImVec2 const p,
	ImVec2 const a,
	ImVec2 const b
) -> f32
{
	ImVec2 const ab { b.x - a.x, b.y - a.y };
	f32 const length = ab.x * ab.x + ab.y * ab.y;
	f32 t = 0.0f;
	if (length > 0.0f) {
		t = ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / length;
		t = std::clamp(t, 0.0f, 1.0f);
	}
	ImVec2 const closest { a.x + ab.x * t, a.y + ab.y * t };
	return std::hypot(p.x - closest.x, p.y - closest.y);
}

// returns what a node is, in words, for its tooltip
static
auto impl_board_node_meaning(
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	ImplBoardNode const & node
) -> std::string
{
	switch (node.kind) {
		case logic::PoliceNodeKind::Person: {
			std::string text = logic::police_person_text(node.person);
			std::optional<i32> const score = (
				impl_board_score(policeCase, node.person)
			);
			if (score) { text += std::format("\nsuspected: {}", *score); }
			logic::PolicePerson const & person = (
				logic::police_people()[node.person]
			);
			if (!person.id) {
				text += std::format(
					"\nnot identified, {} things known of their looks",
					person.looks.count()
				);
			}
			if (person.home) {
				text += std::format(
					"\nlives at {}",
					csim::app_police_place_label(info.registry, *person.home)
				);
			}
			return text;
		}
		case logic::PoliceNodeKind::Statement: {
			logic::PoliceStatement const & statement = (
				policeCase.statements[node.statements[0]]
			);
			std::string text = impl_board_statement_meaning(
				info.registry,
				policeCase,
				statement
			);
			if (node.statements.size() > 1u) {
				text += std::format("\n{} times", node.statements.size());
			}
			text += std::format(
				"\ntaken {} by {}, believed {}%",
				impl_board_time(statement.taken),
				impl_board_officer(info.registry, statement.officer),
				statement.credibility
			);
			return text;
		}
		case logic::PoliceNodeKind::Place: {
			std::string text = (
				csim::app_police_place_label(info.registry, node.place)
			);
			if (node.place == policeCase.place) { text += "\nthe scene"; }
			return text;
		}
	}
	return {};
}

// returns why an edge is there, in a sentence
static
auto impl_board_link_meaning(
	ImplBoard & board,
	ImplBoardLink const & link,
	csim::AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> std::string
{
	auto const name = [&](int const id) -> std::string {
		ImplBoardNode const * const node = board.node(id);
		if (!node) { return "?"; }
		switch (node->kind) {
			case logic::PoliceNodeKind::Person:
				return logic::police_person_text(node->person);
			case logic::PoliceNodeKind::Place:
				return csim::app_police_place_label(info.registry, node->place);
			case logic::PoliceNodeKind::Statement:
				return impl_board_statement_meaning(
					info.registry,
					policeCase,
					policeCase.statements[node->statements[0]]
				);
		}
		return "?";
	};
	std::string const from = name(link.from);
	std::string const to = name(link.to);
	std::string const counts = (
		link.weight == 0
		? std::string {}
		: std::format("\ncounts {:+} against {}", link.weight, to)
	);
	switch (link.reason) {
		case logic::PoliceLinkReason::Said:
			return std::format("said by {}:\n{}", from, to);
		case logic::PoliceLinkReason::About:
			return std::format("about {}:\n{}{}", to, from, counts);
		case logic::PoliceLinkReason::At:
			return std::format("at {}:\n{}", to, from);
		case logic::PoliceLinkReason::LivesAt:
			return std::format("{} lives at {}", from, to);
		case logic::PoliceLinkReason::WorksAt:
			return std::format("{} works at {}", from, to);
		case logic::PoliceLinkReason::NameMatches:
			return std::format("{} has the same name as {}", from, to);
		case logic::PoliceLinkReason::LooksMatch:
			return std::format(
				"{} matches the description of {}, and nobody else known does",
				to,
				from
			);
		case logic::PoliceLinkReason::LooksLike:
			return std::format(
				"{} is one of a few who fit the description of {}{}",
				to,
				from,
				counts
			);
		case logic::PoliceLinkReason::Contradicts:
			return std::format(
				"goes against where {} says they were:\n{}{}",
				to,
				from,
				counts
			);
		case logic::PoliceLinkReason::Corroborates:
			return std::format(
				"backs up where {} says they were:\n{}{}",
				to,
				from,
				counts
			);
		case logic::PoliceLinkReason::OtherCase:
			return std::format(
				"{} is also a suspect in a case at {}{}",
				to,
				from,
				counts
			);
		case logic::PoliceLinkReason::Count: break;
	}
	return "?";
}

// draws the legend of edge colours, in the board's bottom left corner
static
auto impl_board_legend(
	ImDrawList * const draw,
	ImVec2 const min,
	ImVec2 const max
) -> void
{
	srat::array<logic::PoliceLinkReason, 8> const reasons {{
		logic::PoliceLinkReason::Said,
		logic::PoliceLinkReason::About,
		logic::PoliceLinkReason::At,
		logic::PoliceLinkReason::LivesAt,
		logic::PoliceLinkReason::LooksLike,
		logic::PoliceLinkReason::Contradicts,
		logic::PoliceLinkReason::Corroborates,
		logic::PoliceLinkReason::OtherCase,
	}};
	f32 const line = ImGui::GetTextLineHeight();
	f32 const height = line * static_cast<f32>(reasons.size());
	ImVec2 at { min.x + 8.0f, max.y - 8.0f - height };
	draw->AddRectFilled(
		{ at.x - 4.0f, at.y - 4.0f },
		{ at.x + 150.0f, max.y - 4.0f },
		IM_COL32(20, 20, 20, 210),
		4.0f
	);
	for (logic::PoliceLinkReason const reason : reasons) {
		ImU32 const color = impl_board_link_color(reason);
		f32 const middle = at.y + line * 0.5f;
		draw->AddLine({ at.x, middle }, { at.x + 18.0f, middle }, color, 2.0f);
		char const * const name = impl_board_link_name(reason);
		draw->AddText({ at.x + 24.0f, at.y }, color, name);
		at.y += line;
	}
}

// returns the icons a node carries, right to left
static
auto impl_board_icons(ImplBoardNode const & node) -> u32
{
	return node.kind == logic::PoliceNodeKind::Statement ? 3u : 2u;
}

auto csim::app_police_board(
	AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	ImVec2 const size
) -> void
{
	AppPoliceBoardState & state = info.state.boards[policeCase.id];
	ImplBoard board = impl_board_prepare(info, policeCase);
	impl_board_layout(state, board, policeCase);

	// -- the canvas, catching the mouse
	ImGui::BeginChild(
		"board",
		size,
		ImGuiChildFlags_Borders,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
	);
	ImVec2 const origin = ImGui::GetCursorScreenPos();
	ImVec2 const area {
		std::max(ImGui::GetContentRegionAvail().x, 1.0f),
		std::max(ImGui::GetContentRegionAvail().y, 1.0f),
	};
	state.canvasSize = area;
	ImGui::InvisibleButton(
		"canvas",
		area,
		ImGuiButtonFlags_MouseButtonLeft
		| ImGuiButtonFlags_MouseButtonRight
		| ImGuiButtonFlags_MouseButtonMiddle
	);
	bool const hovered = ImGui::IsItemHovered();
	bool const active = ImGui::IsItemActive();
	ImGuiIO const & io = ImGui::GetIO();
	ImVec2 const mouse = io.MousePos;
	// the wheel zooms the board, rather than scrolling the panel
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

	// -- a node asked to be in the middle
	if (state.centreOn != 0) {
		ImplBoardNode const * const node = board.node(state.centreOn);
		auto const it = state.positions.find(state.centreOn);
		if (node && it != state.positions.end()) {
			ImVec2 const middle {
				it->second.x + node->size.x * 0.5f,
				it->second.y + node->size.y * 0.5f,
			};
			state.pan = {
				area.x * 0.5f - middle.x * state.zoom,
				area.y * 0.5f - middle.y * state.zoom,
			};
		}
		state.centreOn = 0;
	}

	// -- zooming about the mouse
	if (hovered && io.MouseWheel != 0.0f) {
		f32 const zoom = std::clamp(
			state.zoom * std::pow(skImplBoardZoomStep, io.MouseWheel),
			skImplBoardZoomLeast,
			skImplBoardZoomMost
		);
		ImVec2 const under {
			(mouse.x - origin.x - state.pan.x) / state.zoom,
			(mouse.y - origin.y - state.pan.y) / state.zoom,
		};
		state.pan = {
			mouse.x - origin.x - under.x * zoom,
			mouse.y - origin.y - under.y * zoom,
		};
		state.zoom = zoom;
	}
	f32 const zoom = state.zoom;
	f32 const font = ImGui::GetFontSize() * zoom;
	f32 const line = ImGui::GetTextLineHeight() * zoom;
	f32 const pad = skImplBoardPadding * zoom;
	f32 const icon = skImplBoardIcon * zoom;

	// -- each visible node's box on screen, back to front
	std::vector<ImplBox> boxes {};
	for (ImplBoardNode & node : board.nodes) {
		if (!node.visible) { continue; }
		ImVec2 const at = state.positions[node.id];
		ImVec2 const min {
			origin.x + state.pan.x + at.x * zoom,
			origin.y + state.pan.y + at.y * zoom,
		};
		boxes.emplace_back(
			ImplBox {
				.node = &node,
				.min = min,
				.max = { min.x + node.size.x * zoom, min.y + node.size.y * zoom },
			}
		);
	}
	auto const iconAt = [&](ImplBox const & box, u32 const slot) {
		return ImVec2 {
			box.max.x - pad - (icon + 4.0f * zoom) * static_cast<f32>(slot + 1u),
			box.min.y + pad,
		};
	};
	auto const within = [](ImVec2 const p, ImVec2 const min, ImVec2 const max) {
		return p.x >= min.x && p.x < max.x && p.y >= min.y && p.y < max.y;
	};

	// -- what the mouse is over: a button, a node, or an edge
	ImplBox const * overBox = nullptr;
	std::optional<ImplIcon> overIcon {};
	if (hovered) {
		for (usize index = boxes.size(); index-- > 0u;) {
			ImplBox const & box = boxes[index];
			if (!within(mouse, box.min, box.max)) { continue; }
			overBox = &box;
			for (u32 slot = 0u; slot < impl_board_icons(*box.node); ++slot) {
				ImVec2 const min = iconAt(box, slot);
				if (within(mouse, min, { min.x + icon, min.y + icon })) {
					overIcon = static_cast<ImplIcon>(slot);
				}
			}
			break;
		}
	}
	auto const boxOf = [&](int const id) -> ImplBox const * {
		for (ImplBox const & box : boxes) {
			if (box.node->id == id) { return &box; }
		}
		return nullptr;
	};
	std::vector<ImplEdge> edges {};
	for (ImplBoardLink const & link : board.links) {
		if (!link.visible) { continue; }
		ImplBox const * const from = boxOf(link.from);
		ImplBox const * const to = boxOf(link.to);
		if (!from || !to) { continue; }
		ImVec2 const fromMiddle {
			(from->min.x + from->max.x) * 0.5f,
			(from->min.y + from->max.y) * 0.5f,
		};
		ImVec2 const toMiddle {
			(to->min.x + to->max.x) * 0.5f,
			(to->min.y + to->max.y) * 0.5f,
		};
		edges.emplace_back(
			ImplEdge {
				.link = &link,
				.a = impl_board_edge_point(from->min, from->max, toMiddle),
				.b = impl_board_edge_point(to->min, to->max, fromMiddle),
			}
		);
	}
	ImplEdge const * overEdge = nullptr;
	if (hovered && !overBox) {
		f32 nearest = skImplBoardEdgePick;
		for (ImplEdge const & edge : edges) {
			f32 const away = impl_board_segment_distance(mouse, edge.a, edge.b);
			if (away < nearest) {
				nearest = away;
				overEdge = &edge;
			}
		}
	}

	// -- clicks: buttons, picking a node up, showing why an edge is there
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
		if (overBox && overIcon) {
			int const id = overBox->node->id;
			switch (*overIcon) {
				case ImplIcon::Close:
					state.closed.emplace_back(id);
					std::erase(state.faded, id);
					break;
				case ImplIcon::Eye:
					if (std::ranges::contains(state.faded, id)) {
						std::erase(state.faded, id);
					} else {
						state.faded.emplace_back(id);
					}
					break;
				case ImplIcon::Clock:
					state.scrollToSlice = overBox->node->slice;
					break;
			}
		} else if (overBox) {
			state.dragging = overBox->node->id;
			state.selectedNode = overBox->node->id;
			state.showOnRadio = true;
		} else if (overEdge) {
			state.shownLink = overEdge->link->id;
			ImGui::OpenPopup("edge");
		}
	}
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { state.dragging = 0; }

	// -- dragging a node, or the board
	bool const dragging = (
		active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)
	);
	if (dragging && state.dragging != 0) {
		ImVec2 & at = state.positions[state.dragging];
		at.x += io.MouseDelta.x / zoom;
		at.y += io.MouseDelta.y / zoom;
	}
	bool const panning = (
		active
		&& (
			(dragging && state.dragging == 0)
			|| ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)
			|| ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)
		)
	);
	if (panning) {
		state.pan.x += io.MouseDelta.x;
		state.pan.y += io.MouseDelta.y;
	}

	// -- the edges, under the nodes, the hovered node's lit up
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	ImVec2 const corner { origin.x + area.x, origin.y + area.y };
	draw->PushClipRect(origin, corner, true);
	draw->AddRectFilled(origin, corner, IM_COL32(24, 26, 30, 255));
	int const hoveredNode = overBox ? overBox->node->id : 0;
	for (ImplEdge const & edge : edges) {
		ImplBoardLink const & link = *edge.link;
		bool const lit = (
			&edge == overEdge
			|| link.id == state.shownLink
			|| link.from == hoveredNode
			|| link.to == hoveredNode
		);
		f32 const alpha = link.faded ? 0.12f : lit ? 1.0f : 0.7f;
		ImU32 const color = (
			impl_board_alpha(impl_board_link_color(link.reason), alpha)
		);
		f32 const weight = std::min(
			std::abs(static_cast<f32>(link.weight)) / 15.0f,
			3.0f
		);
		f32 const thickness = (1.5f + weight) * zoom * (lit ? 1.6f : 1.0f);
		draw->AddLine(edge.a, edge.b, color, thickness);
		f32 const dot = 3.5f * zoom;
		draw->AddCircle(edge.a, dot, color, 0, 1.5f * zoom);
		draw->AddCircleFilled(edge.b, dot, color);
	}

	// -- the nodes
	ImU32 const text = IM_COL32(235, 235, 235, 255);
	ImU32 const dim = IM_COL32(185, 185, 185, 255);
	for (ImplBox const & box : boxes) {
		ImplBoardNode const & node = *box.node;
		f32 const alpha = node.faded ? 0.2f : 1.0f;
		bool const inSlice = (
			state.hoveredSlice && node.slice && *node.slice == *state.hoveredSlice
		);
		ImU32 const fill = (
			impl_board_node_color(node, policeCase, state.suspect)
		);
		draw->AddRectFilled(
			box.min,
			box.max,
			impl_board_alpha(fill, alpha),
			6.0f * zoom
		);
		bool const picked = node.id == state.selectedNode;
		ImU32 const outline = (
			inSlice ? IM_COL32(255, 220, 80, 255)
			: picked ? IM_COL32(120, 200, 255, 255)
			: node.id == hoveredNode ? IM_COL32(255, 255, 255, 200)
			: impl_board_alpha(IM_COL32(0, 0, 0, 120), alpha)
		);
		draw->AddRect(
			box.min,
			box.max,
			outline,
			6.0f * zoom,
			0,
			(inSlice || picked ? 3.0f : 1.0f) * zoom
		);
		ImVec2 at { box.min.x + pad, box.min.y + pad };
		draw->AddText(
			ImGui::GetFont(),
			font,
			at,
			impl_board_alpha(text, alpha),
			node.title.c_str()
		);
		at.y += line + 4.0f * zoom;
		for (std::string const & detail : node.lines) {
			draw->AddText(
				ImGui::GetFont(),
				font,
				at,
				impl_board_alpha(dim, alpha),
				detail.c_str()
			);
			at.y += line;
		}

		// -- its buttons, at the title's right
		for (u32 slot = 0u; slot < impl_board_icons(node); ++slot) {
			ImplIcon const kind = static_cast<ImplIcon>(slot);
			bool const over = &box == overBox && overIcon == kind;
			bool const on = kind == ImplIcon::Eye && node.faded;
			ImU32 const color = (
				over ? IM_COL32(255, 255, 255, 255)
				: on ? IM_COL32(255, 210, 60, 255)
				: impl_board_alpha(
					IM_COL32(200, 200, 200, 255),
					std::max(alpha, 0.6f)
				)
			);
			impl_board_icon_draw(draw, iconAt(box, slot), icon, kind, color);
		}
	}
	impl_board_legend(draw, origin, corner);
	draw->PopClipRect();

	// -- what the mouse is over, in words
	state.hoveredNode = hoveredNode;
	if (overBox && overIcon) {
		char const * const tip = (
			*overIcon == ImplIcon::Close ? "close"
			: *overIcon == ImplIcon::Eye ? "hide"
			: "on the timeline"
		);
		ImGui::SetTooltip("%s", tip);
	} else if (overBox && state.dragging == 0) {
		std::string const tip = (
			impl_board_node_meaning(info, policeCase, *overBox->node)
		);
		ImGui::SetTooltip("%s", tip.c_str());
	}

	// -- and why an edge is there, once clicked
	if (ImGui::BeginPopup("edge")) {
		auto const it = std::ranges::find(
			board.links,
			state.shownLink,
			&ImplBoardLink::id
		);
		if (it != board.links.end()) {
			std::string const meaning = (
				impl_board_link_meaning(board, *it, info, policeCase)
			);
			ImGui::TextColored(
				ImGui::ColorConvertU32ToFloat4(impl_board_link_color(it->reason)),
				"%s",
				impl_board_link_name(it->reason)
			);
			ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
			ImGui::TextUnformatted(meaning.c_str());
			ImGui::PopTextWrapPos();
		}
		ImGui::EndPopup();
	} else {
		state.shownLink = -1;
	}
	ImGui::EndChild();
}

// -----------------------------------------------------------------------------
// -- timeline
// -----------------------------------------------------------------------------

auto csim::app_police_timeline(
	AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase
) -> void
{
	AppPoliceBoardState & state = info.state.boards[policeCase.id];
	ImplBoard board = impl_board_prepare(info, policeCase);

	// -- every slice something on the board falls in
	struct Slice { i64 key; std::vector<ImplBoardNode const *> nodes; };
	std::vector<Slice> slices {};
	for (ImplBoardNode const & node : board.nodes) {
		if (!node.visible || !node.slice) { continue; }
		auto it = std::ranges::find(slices, *node.slice, &Slice::key);
		if (it == slices.end()) {
			slices.emplace_back(Slice { .key = *node.slice, .nodes = {} });
			it = slices.end() - 1;
		}
		it->nodes.emplace_back(&node);
	}
	std::ranges::sort(slices, std::less {}, &Slice::key);

	// -- from when it happened to the last thing learned
	u64 const begin = (
		std::min(policeCase.happened.tick, policeCase.reported.tick)
	);
	u64 end = std::max(policeCase.happened.tick, policeCase.reported.tick);
	for (Slice const & slice : slices) {
		u64 const after = (
			static_cast<u64>(slice.key + 1) * skImplTimelineSliceTicks
		);
		end = std::max(end, after);
	}
	end = std::max(end, begin + skImplTimelineSliceTicks);

	// -- only as tall as the strip, which is all the window shows
	ImGuiStyle const & style = ImGui::GetStyle();
	f32 const height = skImplTimelineHeight + style.WindowPadding.y * 2.0f;
	ImGui::BeginChild(
		"timeline",
		ImVec2(0.0f, height),
		ImGuiChildFlags_None,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
	);
	ImVec2 const origin = ImGui::GetCursorScreenPos();
	f32 const width = ImGui::GetContentRegionAvail().x;
	ImGui::InvisibleButton(
		"strip",
		ImVec2(std::max(width, 1.0f), skImplTimelineHeight),
		ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight
	);
	bool const inWindow = ImGui::IsItemHovered();
	ImGuiIO const & io = ImGui::GetIO();
	ImVec2 const mouse = io.MousePos;

	// -- fitted to the case the first time, or when double clicked
	f32 const margin = 70.0f;
	f32 const ticksPerHour = static_cast<f32>(csim::skCalendarTicksPerHour);
	bool const refit = (
		inWindow && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
	);
	if (!state.timelineHour || refit) {
		f32 const span = static_cast<f32>(end - begin) / ticksPerHour;
		state.timelineHour = std::clamp(
			(width - margin * 2.0f) / std::max(span, 0.01f),
			skImplTimelineHourLeast,
			skImplTimelineHourMost
		);
		state.timelinePan = margin;
	}

	// -- zoomed about the mouse with the wheel, dragged with the right button
	if (inWindow && io.MouseWheel != 0.0f) {
		f32 const before = *state.timelineHour;
		f32 const after = std::clamp(
			before * std::pow(skImplBoardZoomStep, io.MouseWheel * 2.0f),
			skImplTimelineHourLeast,
			skImplTimelineHourMost
		);
		f32 const under = mouse.x - origin.x;
		state.timelinePan = under - (under - state.timelinePan) * after / before;
		state.timelineHour = after;
	}
	if (inWindow && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
		state.timelinePan += io.MouseDelta.x;
	}
	f32 const perTick = *state.timelineHour / ticksPerHour;
	auto const x = [&](u64 const tick) {
		f32 const since = (
			static_cast<f32>(tick) - static_cast<f32>(begin)
		);
		return state.timelinePan + since * perTick;
	};
	auto const tickAt = [&](f32 const at) -> i64 {
		return static_cast<i64>(begin) + static_cast<i64>(
			std::floor((at - state.timelinePan) / perTick)
		);
	};

	// -- a strip of its own colour to stand out from the panel
	ImDrawList * const draw = ImGui::GetWindowDrawList();
	draw->PushClipRect(
		origin,
		{ origin.x + width, origin.y + skImplTimelineHeight },
		true
	);
	draw->AddRectFilled(
		origin,
		{ origin.x + width, origin.y + skImplTimelineHeight },
		IM_COL32(30, 36, 50, 255),
		4.0f
	);
	f32 const text = ImGui::GetTextLineHeight();
	// two rows of labels on top, the counts under them, then the line, then
	//   the times under it
	f32 const axis = origin.y + text * 3.0f + 22.0f;
	ImU32 const grey = IM_COL32(150, 155, 170, 255);
	ImU32 const faint = IM_COL32(95, 100, 115, 255);
	draw->AddLine({ origin.x, axis }, { origin.x + width, axis }, grey);

	// -- ticks, as fine as the zoom leaves room for, the coarser ones labelled
	static constexpr srat::array<u64, 12> skSteps {{
		1u, 2u, 5u, 10u, 15u, 30u, 60u, 120u, 180u, 360u, 720u, 1440u,
	}};
	u64 const minute = csim::calendar_minutes(1u).ticks;
	f32 const perMinute = perTick * static_cast<f32>(minute);
	auto const step = [&](f32 const least) {
		for (u64 const each : skSteps) {
			if (static_cast<f32>(each) * perMinute >= least) {
				return each * minute;
			}
		}
		return skSteps[skSteps.size() - 1u] * minute;
	};
	u64 const fine = step(skImplTimelineTickGap);
	u64 const labelled = step(skImplTimelineLabelGap);
	i64 const from = std::max<i64>(tickAt(0.0f), 0);
	i64 const to = std::max<i64>(tickAt(width), 0);
	for (
		u64 tick = static_cast<u64>(from) - static_cast<u64>(from) % fine;
		tick <= static_cast<u64>(to) + fine;
		tick += fine
	) {
		f32 const at = origin.x + x(tick);
		bool const major = tick % labelled == 0u;
		f32 const reach = major ? 6.0f : 3.0f;
		draw->AddLine(
			{ at, axis - reach },
			{ at, axis + reach },
			major ? grey : faint
		);
		if (!major) { continue; }
		std::string const label = (
			tick % csim::calendar_days(1u).ticks == 0u
			? impl_board_time({ tick })
			: impl_board_clock({ tick })
		);
		f32 const half = ImGui::CalcTextSize(label.c_str()).x * 0.5f;
		draw->AddText({ at - half, axis + 8.0f }, grey, label.c_str());
	}

	// -- when it happened, and when it was called in, with the time, labelled
	//   over the line, the second a row lower when the first would be in its
	//   way
	f32 taken = -1.0e9f;
	auto const marker = [&](
		u64 const tick,
		ImU32 const color,
		char const * const name
	) {
		f32 const at = origin.x + x(tick);
		bool const lower = at < taken;
		f32 const top = origin.y + 3.0f + (lower ? text : 0.0f);
		std::string const label = std::format(
			"{} {}",
			name,
			impl_board_clock({ tick })
		);
		draw->AddLine({ at, top + text }, { at, axis + 6.0f }, color, 2.0f);
		draw->AddText({ at + 3.0f, top }, color, label.c_str());
		if (!lower) {
			taken = at + 3.0f + ImGui::CalcTextSize(label.c_str()).x + 6.0f;
		}
	};
	u64 const first = (
		std::min(policeCase.happened.tick, policeCase.reported.tick)
	);
	bool const happenedFirst = first == policeCase.happened.tick;
	ImU32 const happenedColor = IM_COL32(255, 90, 90, 255);
	ImU32 const reportedColor = IM_COL32(255, 170, 60, 255);
	if (happenedFirst) {
		marker(policeCase.happened.tick, happenedColor, "happened");
		marker(policeCase.reported.tick, reportedColor, "reported");
	} else {
		marker(policeCase.reported.tick, reportedColor, "reported");
		marker(policeCase.happened.tick, happenedColor, "happened");
	}

	// -- the slices, lit up when hovered here or by their node on the board
	std::optional<i64> lit {};
	if (state.hoveredNode != 0) {
		ImplBoardNode const * const node = board.node(state.hoveredNode);
		if (node) { lit = node->slice; }
	}
	std::optional<i64> hoveredSlice {};
	for (Slice const & slice : slices) {
		u64 const tick = static_cast<u64>(slice.key) * skImplTimelineSliceTicks;
		f32 const left = origin.x + x(tick);
		f32 const right = std::max(
			origin.x + x(tick + skImplTimelineSliceTicks),
			left + 12.0f
		);
		ImVec2 const min { left, axis - 16.0f };
		ImVec2 const max { right, axis - 2.0f };
		bool const over = (
			inWindow
			&& mouse.x >= min.x && mouse.x < max.x
			&& mouse.y >= min.y - 14.0f && mouse.y < max.y + 4.0f
		);
		if (over) { hoveredSlice = slice.key; }
		bool const bright = (
			over || lit == slice.key || state.focusSlice == slice.key
		);
		draw->AddRectFilled(
			min,
			max,
			bright ? IM_COL32(255, 220, 80, 255) : IM_COL32(150, 120, 60, 255),
			2.0f
		);
		std::string const count = std::format("{}", slice.nodes.size());
		draw->AddText(
			{ left + 2.0f, axis - 30.0f },
			IM_COL32(220, 220, 220, 255),
			count.c_str()
		);
		if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			state.openSlice = slice.key;
			ImGui::OpenPopup("slice");
		}
	}
	state.hoveredSlice = hoveredSlice ? hoveredSlice : state.focusSlice;

	// -- what is in the clicked slice, to go to on the board
	if (ImGui::BeginPopup("slice")) {
		auto const it = std::ranges::find(
			slices,
			state.openSlice.value_or(-1),
			&Slice::key
		);
		if (it != slices.end()) {
			std::string const when = impl_board_time(
				{ static_cast<u64>(it->key) * skImplTimelineSliceTicks }
			);
			ImGui::TextDisabled("%s", when.c_str());
			for (ImplBoardNode const * const node : it->nodes) {
				ImGui::PushID(node->id);
				std::string const label = std::format(
					"{}, {}",
					node->title,
					node->lines.empty() ? std::string {} : node->lines[0]
				);
				if (ImGui::Selectable(label.c_str())) {
					state.centreOn = node->id;
					state.focusSlice = it->key;
				}
				if (ImGui::IsItemHovered()) {
					std::string const tip = (
						impl_board_node_meaning(info, policeCase, *node)
					);
					ImGui::SetTooltip("%s", tip.c_str());
				}
				ImGui::PopID();
			}
		}
		ImGui::EndPopup();
	}

	// -- scrolled to a slice a node asked for
	if (state.scrollToSlice) {
		u64 const tick = (
			static_cast<u64>(*state.scrollToSlice) * skImplTimelineSliceTicks
		);
		state.timelinePan += width * 0.5f - x(tick);
		state.focusSlice = state.scrollToSlice;
		state.scrollToSlice.reset();
	}
	draw->PopClipRect();
	ImGui::EndChild();
}

// -----------------------------------------------------------------------------
// -- police board
// -----------------------------------------------------------------------------

auto csim::app_police_primary(
	logic::PoliceCase const & policeCase
) -> std::optional<u32>
{
	if (policeCase.accused != logic::skPoliceNone) {
		return logic::police_person_resolve(policeCase.accused);
	}
	if (policeCase.suspects.empty()) { return std::nullopt; }
	return policeCase.suspects[0].person;
}

auto csim::app_police_board_statements(
	AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	int const node
) -> std::vector<u32>
{
	ImplBoard board = impl_board_prepare(info, policeCase);
	ImplBoardNode const * const found = board.node(node);
	if (!found) { return {}; }
	return found->statements;
}

auto csim::app_police_board_label(
	AppPolicePanelInfo const & info,
	logic::PoliceCase const & policeCase,
	int const node
) -> std::string
{
	ImplBoard board = impl_board_prepare(info, policeCase);
	ImplBoardNode const * const found = board.node(node);
	if (!found) { return "?"; }
	if (found->lines.empty()) { return found->title; }
	return std::format("{}, {}", found->title, found->lines[0]);
}

auto csim::app_police_boards_destroy(AppPoliceState & state) -> void
{
	state.boards.clear();
}
