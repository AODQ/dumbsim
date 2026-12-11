#include <sim/conversation-space.hpp>

#include <algorithm>
#include <array>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// furthest a footprint is moved from its center along either axis, in tiles
static constexpr i32 skImplSpaceSearchRadius = 3;
static constexpr usize skImplSpaceSearchCount = (
	(2 * skImplSpaceSearchRadius + 1) * (2 * skImplSpaceSearchRadius + 1)
);

using ImplSpaceOffsets = std::array<i32v2, skImplSpaceSearchCount>;

// tiles kept between a footprint and any door
static constexpr i32 skImplSpaceDoorClearance = 1;

// returns every offset within the search radius, nearest first
static
auto impl_space_offsets() -> ImplSpaceOffsets const &
{
	static ImplSpaceOffsets const sOffsets = [] {
		ImplSpaceOffsets offsets {};
		usize count = 0u;
		i32 const radius = skImplSpaceSearchRadius;
		for (i32 y = -radius; y <= radius; ++y) {
			for (i32 x = -radius; x <= radius; ++x) {
				offsets[count] = i32v2 { x, y };
				count += 1u;
			}
		}
		std::ranges::stable_sort(
			offsets,
			{},
			[](i32v2 const offset) {
				return offset.x * offset.x + offset.y * offset.y;
			}
		);
		return offsets;
	}();
	return sOffsets;
}

// returns the value divided by two, rounded down
static
auto impl_space_half_floor(i32 const value) -> i32
{
	return value >= 0 ? value / 2 : -((-value + 1) / 2);
}

static
auto impl_space_overlaps(i32bbox2 const & a, i32bbox2 const & b) -> bool
{
	return (
		a.min.x <= b.max.x && b.min.x <= a.max.x
		&& a.min.y <= b.max.y && b.min.y <= a.max.y
	);
}

static
auto impl_space_contains(i32bbox2 const & bounds, i32v2 const position) -> bool
{
	return (
		position.x >= bounds.min.x && position.x <= bounds.max.x
		&& position.y >= bounds.min.y && position.y <= bounds.max.y
	);
}

// tiles everyone else keeps between themselves and an argument
static constexpr i32 skImplSpaceArgumentClearance = 1;

// returns the space others keep out of, which is wider around arguments
static
auto impl_space_claimed(
	csim::Conversation const conversation
) -> csim::ConversationFootprint
{
	csim::ConversationFootprint const footprint = (
		csim::conversation_footprint(conversation)
	);
	bool const argument = (
		csim::conversation_kind(conversation)
		== csim::ConversationKind::Argument
	);
	i32 const margin = argument ? skImplSpaceArgumentClearance : 0;
	return csim::ConversationFootprint {
		.zone = footprint.zone,
		.bounds = {
			.min = footprint.bounds.min - i32v2 { margin, margin },
			.max = footprint.bounds.max + i32v2 { margin, margin },
		},
	};
}

// returns true if every tile can be stood on and no other footprint overlaps
static
auto impl_space_fits(
	csim::ConversationFootprint const & footprint,
	csim::Conversation const ignore
) -> bool
{
	// -- tiles to stand on within the zone
	i32bbox2 const & bounds = footprint.bounds;
	for (i32 y = bounds.min.y; y <= bounds.max.y; ++y) {
		for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) {
			i32v2 const tile { x, y };
			if (!csim::zone_contains(footprint.zone, tile)) { return false; }
			if (!csim::tile_standable(csim::zone_tile(footprint.zone, tile))) {
				return false;
			}
		}
	}

	// -- doorways kept clear
	i32 const clearance = skImplSpaceDoorClearance;
	for (i32 y = bounds.min.y - clearance; y <= bounds.max.y + clearance; ++y) {
		for (
			i32 x = bounds.min.x - clearance;
			x <= bounds.max.x + clearance;
			++x
		) {
			i32v2 const tile { x, y };
			if (!csim::zone_contains(footprint.zone, tile)) { continue; }
			csim::Tile const data = csim::zone_tile(footprint.zone, tile);
			if (data.kind == csim::TileKind::Door) { return false; }
		}
	}

	// -- stairs and other ways between zones kept clear
	for (csim::ZoneLink const & link : csim::zone_links(footprint.zone)) {
		bool const near = (
			link.position.x >= bounds.min.x - clearance
			&& link.position.x <= bounds.max.x + clearance
			&& link.position.y >= bounds.min.y - clearance
			&& link.position.y <= bounds.max.y + clearance
		);
		if (near) { return false; }
	}

	// -- no other reservation
	for (csim::Conversation const other : csim::conversations_active()) {
		if (other.id == ignore.id) { continue; }
		csim::ConversationFootprint const taken = impl_space_claimed(other);
		if (taken.zone.id != footprint.zone.id) { continue; }
		if (impl_space_overlaps(taken.bounds, bounds)) { return false; }
	}
	return true;
}

// -----------------------------------------------------------------------------
// -- conversation space
// -----------------------------------------------------------------------------

auto csim::conversation_space_side(
	u32 const participantCount,
	bool const comfortable
) -> i32
{
	if (participantCount <= 4u) { return comfortable ? 3 : 2; }
	if (participantCount <= 8u) { return comfortable ? 4 : 3; }
	return comfortable ? 5 : 4;
}

// returns true if every corner of the footprint can be seen from the origin,
//   which keeps it from reaching through a wall into another room
static
auto impl_space_in_sight(
	csim::ConversationFootprint const & footprint,
	i32v2 const origin
) -> bool
{
	i32bbox2 const & bounds = footprint.bounds;
	srat::array<i32v2, 4> const corners {{
		bounds.min,
		{ bounds.max.x, bounds.min.y },
		{ bounds.min.x, bounds.max.y },
		bounds.max,
	}};
	for (i32v2 const corner : corners) {
		if (!csim::zone_line_of_sight(footprint.zone, origin, corner)) {
			return false;
		}
	}
	return true;
}

auto csim::conversation_space_find(
	ConversationSpaceFindInfo const & findInfo
) -> std::optional<ConversationFootprint>
{
	i32v2 const origin {
		impl_space_half_floor(findInfo.centerDoubled.x),
		impl_space_half_floor(findInfo.centerDoubled.y),
	};
	for (i32v2 const offset : impl_space_offsets()) {
		for (bool const comfortable : { true, false }) {
			// -- footprint of this size around the center, then moved
			i32 const side = (
				conversation_space_side(findInfo.participantCount, comfortable)
			);
			i32v2 const min = i32v2 {
				impl_space_half_floor(findInfo.centerDoubled.x - (side - 1)),
				impl_space_half_floor(findInfo.centerDoubled.y - (side - 1)),
			} + offset;
			ConversationFootprint const footprint {
				.zone = findInfo.zone,
				.bounds = {
					.min = min,
					.max = min + i32v2 { side - 1, side - 1 },
				},
			};
			if (!impl_space_fits(footprint, findInfo.ignore)) { continue; }
			if (!impl_space_in_sight(footprint, origin)) { continue; }
			return footprint;
		}
	}
	return std::nullopt;
}

auto csim::conversation_space_pair_find(
	ConversationSpacePairFindInfo const & findInfo
) -> std::optional<ConversationFootprint>
{
	i32v2 const origin {
		impl_space_half_floor(findInfo.centerDoubled.x),
		impl_space_half_floor(findInfo.centerDoubled.y),
	};
	for (i32v2 const offset : impl_space_offsets()) {
		// -- side by side, or one above the other
		for (i32v2 const across : { i32v2 { 1, 0 }, i32v2 { 0, 1 } }) {
			ConversationFootprint const footprint {
				.zone = findInfo.zone,
				.bounds = {
					.min = origin + offset,
					.max = origin + offset + across,
				},
			};
			if (!impl_space_fits(footprint, findInfo.ignore)) { continue; }
			if (!impl_space_in_sight(footprint, origin)) { continue; }
			return footprint;
		}
	}
	return std::nullopt;
}

auto csim::conversation_space_reserved(
	ZonePosition const & position
) -> Conversation
{
	for (Conversation const conversation : conversations_active()) {
		ConversationFootprint const footprint = (
			impl_space_claimed(conversation)
		);
		if (footprint.zone.id != position.zone.id) { continue; }
		if (impl_space_contains(footprint.bounds, position.position)) {
			return conversation;
		}
	}
	return Conversation { 0u };
}

auto csim::conversation_space_nearest_unreserved(
	ZonePosition const & position
) -> std::optional<ZonePosition>
{
	for (i32v2 const offset : impl_space_offsets()) {
		// -- passable and empty
		ZonePosition const tile {
			.zone = position.zone,
			.position = position.position + offset,
		};
		if (!zone_contains(tile.zone, tile.position)) { continue; }
		if (!tile_standable(zone_tile(tile.zone, tile.position))) { continue; }
		if (zone_stairs_at(tile.zone, tile.position)) { continue; }
		Occupant const occupant = zone_occupant(tile.zone, tile.position);
		bool const self = offset == i32v2 { 0, 0 };
		if (!self && occupant != skOccupantSentinel) { continue; }

		// -- outside every footprint
		if (conversation_space_reserved(tile).id != 0u) { continue; }
		return tile;
	}
	return std::nullopt;
}

auto csim::conversation_space_spots(
	ConversationFootprint const & footprint
) -> std::vector<ZonePosition>
{
	i32bbox2 const & bounds = footprint.bounds;
	std::vector<ZonePosition> spots {};
	auto const add = [&](i32 const x, i32 const y) {
		spots.emplace_back(
			ZonePosition { .zone = footprint.zone, .position = { x, y } }
		);
	};

	// -- top, right, bottom, then left edge
	for (i32 x = bounds.min.x; x <= bounds.max.x; ++x) { add(x, bounds.min.y); }
	for (i32 y = bounds.min.y + 1; y <= bounds.max.y; ++y) {
		add(bounds.max.x, y);
	}
	bool const isRow = bounds.min.y == bounds.max.y;
	bool const isColumn = bounds.min.x == bounds.max.x;
	if (isRow || isColumn) { return spots; }
	for (i32 x = bounds.max.x - 1; x >= bounds.min.x; --x) {
		add(x, bounds.max.y);
	}
	for (i32 y = bounds.max.y - 1; y > bounds.min.y; --y) {
		add(bounds.min.x, y);
	}
	return spots;
}
