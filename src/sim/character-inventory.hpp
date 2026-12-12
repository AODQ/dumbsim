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
		// to the site of the subject
		Key,
		// for the household or site of the subject
		Package,
		// worth stealing, of no use otherwise
		Valuable,
	};

	struct InventoryItem {
		ItemKind kind;
		// whatever the item is for, zero if nothing in particular
		u64 subject;
		u32 count;
	};

	struct CharacterComponentInventory {
		// of every subject
		[[nodiscard]]
		auto count(ItemKind const kind) const -> u32;

		[[nodiscard]]
		auto countOf(ItemKind const kind, u64 const subject) const -> u32;

		auto add(
			ItemKind const kind,
			u32 const count,
			u64 const subject = 0u
		) -> void;

		// takes up to `count`, returns how many were taken
		auto take(
			ItemKind const kind,
			u32 const count,
			u64 const subject = 0u
		) -> u32;

		// in the order first carried
		[[nodiscard]]
		auto items() const -> srat::slice<InventoryItem const>;

	private:
		std::vector<InventoryItem> implItems;
	};
}
