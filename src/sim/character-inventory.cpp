#include <sim/character-inventory.hpp>

#include <algorithm>

auto csim::CharacterComponentInventory::count(
	ItemKind const kind
) const -> u32
{
	auto const it = std::ranges::find(implItems, kind, &InventoryItem::kind);
	return it == implItems.end() ? 0u : it->count;
}

auto csim::CharacterComponentInventory::add(
	ItemKind const kind,
	u32 const count
) -> void
{
	if (count == 0u) { return; }
	auto const it = std::ranges::find(implItems, kind, &InventoryItem::kind);
	if (it != implItems.end()) {
		it->count += count;
		return;
	}
	implItems.emplace_back(InventoryItem { .kind = kind, .count = count });
}

auto csim::CharacterComponentInventory::take(
	ItemKind const kind,
	u32 const count
) -> u32
{
	// -- find the item
	auto const it = std::ranges::find(implItems, kind, &InventoryItem::kind);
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
