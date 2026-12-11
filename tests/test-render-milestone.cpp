#include <render/milestone.hpp>

#include <sim/character.hpp>
#include <sim/zone-region.hpp>

#include <doctest/doctest.h>

using Activity = csim::CharacterActivityKind;

TEST_CASE("milestone [stops for company and crime]") {
	csim::RenderMilestoneState const before {};

	// -- nothing new
	CHECK(csim::render_milestone_text(before, before).empty());

	// -- a conversation, once
	csim::RenderMilestoneState talking {};
	talking.conversation = { 7u };
	CHECK_FALSE(csim::render_milestone_text(before, talking).empty());
	CHECK(csim::render_milestone_text(talking, talking).empty());
	CHECK(csim::render_milestone_text(talking, before).empty());

	// -- a robbery
	csim::RenderMilestoneState robbing {};
	robbing.burglar = csim::BurglarStage::Robbing;
	CHECK_FALSE(csim::render_milestone_text(before, robbing).empty());
}

TEST_CASE("milestone [skips work and sleep]") {
	csim::RenderMilestoneState const before {};
	for (Activity const kind : { Activity::Working, Activity::Sleeping }) {
		csim::RenderMilestoneState busy {};
		busy.activity = kind;
		CHECK(csim::render_milestone_text(before, busy).empty());
		CHECK(csim::render_milestone_text(busy, before).empty());
	}
}

TEST_CASE("milestone [stops on arriving, once]") {
	// arrange
	entt::registry registry;
	csim::Zone const zone = csim::zone_create(
		csim::ZoneCreateInfo {
			.debugName = "test",
			.worldOrigin = { 0, 0 },
			.level = 0,
			.dim = { 20u, 5u },
			.fill = {
				.kind = csim::TileKind::Floor,
				.material = csim::TileMaterial::Concrete,
				.height = csim::TileHeight::Flat,
			},
		}
	);
	csim::ZoneRegion const office = csim::zone_region_create(
		csim::ZoneRegionCreateInfo {
			.name = "office",
			.zone = zone,
			.bounds = { { 10, 0 }, { 15, 4 } },
		}
	);
	entt::entity const character = registry.create();
	auto & position = (
		registry.emplace<csim::CharacterComponentPosition>(character)
	);
	position.value = { .zone = zone, .position = { 0, 0 } };
	auto & agenda = (
		registry.emplace<csim::CharacterComponentAgenda>(character)
	);
	REQUIRE(
		agenda.add(
			csim::CharacterAgendaEntry {
				.purpose = csim::CharacterAgendaPurpose::Work,
				.region = office,
				.start = { 10u },
				.end = { 100u },
			}
		)
	);
	auto const state = [&](
		u64 const tick,
		csim::RenderMilestoneState const & before
	) {
		return csim::render_milestone_state(
			registry,
			character,
			{ tick },
			before
		);
	};

	// -- on the way
	csim::RenderMilestoneState const idle = state(9u, {});
	csim::RenderMilestoneState const leaving = state(10u, idle);
	CHECK(csim::render_milestone_text(idle, leaving).empty());

	// -- there
	position.value.position = { 10, 0 };
	csim::RenderMilestoneState const there = state(20u, leaving);
	CHECK(csim::render_milestone_text(leaving, there) == "arrived to Work");

	// -- steps out and back in
	position.value.position = { 9, 0 };
	csim::RenderMilestoneState const out = state(30u, there);
	position.value.position = { 10, 0 };
	csim::RenderMilestoneState const back = state(40u, out);
	CHECK(csim::render_milestone_text(there, out).empty());
	CHECK(csim::render_milestone_text(out, back).empty());

	// -- already there when it starts
	csim::RenderMilestoneState const early = state(9u, {});
	csim::RenderMilestoneState const starts = state(10u, early);
	CHECK(csim::render_milestone_text(early, starts).empty());

	csim::zone_region_destroy(office);
	csim::zone_destroy(zone);
}
