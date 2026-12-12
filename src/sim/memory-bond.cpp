#include <sim/memory-bond.hpp>

#include <algorithm>
#include <tuple>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

using ImplMemoryBondKey = // (
	std::tuple<csim::MemoryPersona, csim::MemoryPersona, csim::BondKind>
; // )

static
auto impl_belief_key(csim::MemoryBondBelief const & belief) -> ImplMemoryBondKey
{
	return { belief.a, belief.b, belief.kind };
}

// returns the key the two have for the kind, the lower persona first unless
//   the order matters
static
auto impl_belief_key_of(
	csim::MemoryPersona const a,
	csim::MemoryPersona const b,
	csim::BondKind const kind
) -> ImplMemoryBondKey
{
	bool const swap = !csim::bond_kind_ordered(kind) && b < a;
	return { swap ? b : a, swap ? a : b, kind };
}

// returns the belief with its people in key order
static
auto impl_belief_ordered(
	csim::MemoryBondBelief const & belief
) -> csim::MemoryBondBelief
{
	ImplMemoryBondKey const key = (
		impl_belief_key_of(belief.a, belief.b, belief.kind)
	);
	csim::MemoryBondBelief ordered = belief;
	ordered.a = std::get<0>(key);
	ordered.b = std::get<1>(key);
	return ordered;
}

// -----------------------------------------------------------------------------
// -- memory bond
// -----------------------------------------------------------------------------

auto csim::MemoryBondTable::believe(MemoryBondBelief const & belief) -> void
{
	if (belief.a == belief.b) { return; }
	MemoryBondBelief const ordered = impl_belief_ordered(belief);
	ImplMemoryBondKey const key = impl_belief_key(ordered);
	auto const it = (
		std::ranges::lower_bound(implBeliefs, key, {}, impl_belief_key)
	);
	if (it != implBeliefs.end() && impl_belief_key(*it) == key) {
		*it = ordered;
		return;
	}
	implBeliefs.insert(it, ordered);
}

auto csim::MemoryBondTable::disbelieve(
	MemoryPersona const a,
	MemoryPersona const b,
	BondKind const kind
) -> void
{
	ImplMemoryBondKey const key = impl_belief_key_of(a, b, kind);
	auto const it = (
		std::ranges::lower_bound(implBeliefs, key, {}, impl_belief_key)
	);
	if (it == implBeliefs.end() || impl_belief_key(*it) != key) { return; }
	implBeliefs.erase(it);
}

auto csim::MemoryBondTable::find(
	MemoryPersona const a,
	MemoryPersona const b,
	BondKind const kind
) const -> std::optional<MemoryBondBelief>
{
	ImplMemoryBondKey const key = impl_belief_key_of(a, b, kind);
	auto const it = (
		std::ranges::lower_bound(implBeliefs, key, {}, impl_belief_key)
	);
	bool const found = (
		it != implBeliefs.end() && impl_belief_key(*it) == key
	);
	return found ? std::optional { *it } : std::nullopt;
}

auto csim::MemoryBondTable::beliefsOf(
	MemoryPersona const persona
) const -> std::vector<MemoryBondBelief>
{
	std::vector<MemoryBondBelief> of {};
	for (MemoryBondBelief const & belief : implBeliefs) {
		bool const part = belief.a == persona || belief.b == persona;
		if (part) { of.emplace_back(belief); }
	}
	return of;
}

auto csim::MemoryBondTable::beliefs() const
	-> srat::slice<MemoryBondBelief const>
{
	if (implBeliefs.empty()) { return {}; }
	return { implBeliefs.data(), implBeliefs.size() };
}

auto csim::MemoryBondTable::replace(
	MemoryPersona const from,
	MemoryPersona const into
) -> void
{
	// -- rename
	for (MemoryBondBelief & belief : implBeliefs) {
		if (belief.a == from) { belief.a = into; }
		if (belief.b == from) { belief.b = into; }
		if (belief.source == from) { belief.source = into; }
		belief = impl_belief_ordered(belief);
	}
	std::erase_if(
		implBeliefs,
		[](MemoryBondBelief const & belief) { return belief.a == belief.b; }
	);

	// -- keep the surer of two
	std::ranges::stable_sort(
		implBeliefs,
		[](MemoryBondBelief const & x, MemoryBondBelief const & y) {
			if (impl_belief_key(x) != impl_belief_key(y)) {
				return impl_belief_key(x) < impl_belief_key(y);
			}
			return x.confidence > y.confidence;
		}
	);
	auto const doubles = std::ranges::unique(implBeliefs, {}, impl_belief_key);
	implBeliefs.erase(doubles.begin(), doubles.end());
}

auto csim::MemoryBondTable::forget(MemoryPersona const persona) -> void
{
	std::erase_if(
		implBeliefs,
		[persona](MemoryBondBelief const & belief) {
			return belief.a == persona || belief.b == persona;
		}
	);
}

auto csim::MemoryBondTable::timestampsCap(CalendarTimestamp const cap) -> void
{
	for (MemoryBondBelief & belief : implBeliefs) {
		belief.timestamp = std::min(belief.timestamp, cap);
	}
}
