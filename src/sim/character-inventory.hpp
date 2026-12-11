#pragma once

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- character inventory
// -----------------------------------------------------------------------------
// what a character carries

namespace csim
{
	enum struct ItemKind : u8 {
		Food,
	};

	struct InventoryItem {
		ItemKind kind;
		u32 count;
	};

	struct CharacterComponentInventory {
		[[nodiscard]]
		auto count(ItemKind const kind) const -> u32;

		auto add(ItemKind const kind, u32 const count) -> void;

		// takes up to `count`, returns how many were taken
		auto take(ItemKind const kind, u32 const count) -> u32;

		// in the order first carried
		[[nodiscard]]
		auto items() const -> srat::slice<InventoryItem const>;

	private:
		std::vector<InventoryItem> implItems;
	};
}
