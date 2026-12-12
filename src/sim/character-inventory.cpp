#include <sim/character-inventory.hpp>

#include <algorithm>

auto csim::CharacterComponentInventory::count(
	ItemKind const kind
) const -> u32
{
	u32 total = 0u;
	for (InventoryItem const & item : implItems) {
		if (item.kind == kind) { total += item.count; }
	}
	return total;
}

auto csim::CharacterComponentInventory::countOf(
	ItemKind const kind,
	u64 const subject
) const -> u32
{
	auto const it = std::ranges::find_if(
		implItems,
		[&](InventoryItem const & item) {
			return item.kind == kind && item.subject == subject;
		}
	);
	return it == implItems.end() ? 0u : it->count;
}

auto csim::CharacterComponentInventory::add(
	ItemKind const kind,
	u32 const count,
	u64 const subject
) -> void
{
	if (count == 0u) { return; }
	auto const it = std::ranges::find_if(
		implItems,
		[&](InventoryItem const & item) {
			return item.kind == kind && item.subject == subject;
		}
	);
	if (it != implItems.end()) {
		it->count += count;
		return;
	}
	implItems.emplace_back(
		InventoryItem { .kind = kind, .subject = subject, .count = count }
	);
}

auto csim::CharacterComponentInventory::take(
	ItemKind const kind,
	u32 const count,
	u64 const subject
) -> u32
{
	// -- find the item
	auto const it = std::ranges::find_if(
		implItems,
		[&](InventoryItem const & item) {
			return item.kind == kind && item.subject == subject;
		}
	);
	if (it == implItems.end()) { return 0u; }

	// -- take what there is, dropping the item once empty
	u32 const taken = std::min(count, it->count);
	it->count -= taken;
	if (it->count == 0u) { implItems.erase(it); }
	return taken;
}

auto csim::CharacterComponentInventory::items(
) const -> srat::slice<InventoryItem const>
{
	if (implItems.empty()) { return {}; }
	return { implItems.data(), implItems.size() };
}
