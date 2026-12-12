#include <sim/bond.hpp>

#include <algorithm>
#include <tuple>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// ordered by people and kind
static
auto impl_bonds() -> std::vector<csim::Bond> &
{
	static std::vector<csim::Bond> sBonds {};
	return sBonds;
}

using ImplBondKey = // (
	std::tuple<csim::PersonId, csim::PersonId, csim::BondKind>
; // )

// the keys of every bond each person is part of, by person id
static
auto impl_bond_index() -> std::vector<std::vector<ImplBondKey>> &
{
	static std::vector<std::vector<ImplBondKey>> sIndex {};
	return sIndex;
}

static
auto impl_bond_index_of(
	csim::PersonId const person
) -> std::vector<ImplBondKey> &
{
	std::vector<std::vector<ImplBondKey>> & index = impl_bond_index();
	if (index.size() <= person.value) { index.resize(person.value + 1u); }
	return index[person.value];
}

static
auto impl_bond_key(csim::Bond const & bond) -> ImplBondKey
{
	return { bond.a, bond.b, bond.kind };
}

// returns the key the two have for the kind, the lower id first unless the
//   order matters
static
auto impl_bond_key_of(
	csim::PersonId const a,
	csim::PersonId const b,
	csim::BondKind const kind
) -> std::tuple<csim::PersonId, csim::PersonId, csim::BondKind>
{
	bool const swap = !csim::bond_kind_ordered(kind) && b < a;
	return { swap ? b : a, swap ? a : b, kind };
}

static
auto impl_bond_lower_bound(
	std::tuple<csim::PersonId, csim::PersonId, csim::BondKind> const & key
) -> std::vector<csim::Bond>::iterator
{
	return std::ranges::lower_bound(impl_bonds(), key, {}, impl_bond_key);
}

// -----------------------------------------------------------------------------
// -- bond kind
// -----------------------------------------------------------------------------

auto csim::bond_kind_ordered(BondKind const kind) -> bool
{
	switch (kind) {
		case BondKind::Parent: return true;
		case BondKind::Sibling:
		case BondKind::Friend:
		case BondKind::Rival:
		case BondKind::Romance:
			return false;
	}
	return false;
}

auto csim::romance_stage_committed(RomanceStage const stage) -> bool
{
	switch (stage) {
		case RomanceStage::Steady:
		case RomanceStage::Married:
			return true;
		case RomanceStage::Flirting:
		case RomanceStage::Dating:
		case RomanceStage::Hookup:
		case RomanceStage::Ex:
			return false;
	}
	return false;
}

auto csim::romance_stage_current(RomanceStage const stage) -> bool
{
	return stage != RomanceStage::Ex;
}

auto csim::romance_stage_rank(RomanceStage const stage) -> i32
{
	switch (stage) {
		case RomanceStage::Flirting: return 0;
		case RomanceStage::Dating:
		case RomanceStage::Hookup:
			return 1;
		case RomanceStage::Steady: return 2;
		case RomanceStage::Married: return 3;
		case RomanceStage::Ex: return -1;
	}
	return -1;
}

// -----------------------------------------------------------------------------
// -- bond
// -----------------------------------------------------------------------------

auto csim::bond_set(BondSetInfo const & setInfo) -> void
{
	SRAT_ASSERT(setInfo.a != setInfo.b);
	std::tuple const key = impl_bond_key_of(setInfo.a, setInfo.b, setInfo.kind);
	bool const romance = setInfo.kind == BondKind::Romance;
	RomanceStage const stage = (
		romance ? setInfo.stage : RomanceStage::Flirting
	);

	// -- new
	std::vector<Bond> & live = impl_bonds();
	auto const it = impl_bond_lower_bound(key);
	if (it == live.end() || impl_bond_key(*it) != key) {
		live.insert(
			it,
			Bond {
				.a = std::get<0>(key),
				.b = std::get<1>(key),
				.kind = setInfo.kind,
				.stage = stage,
				.peak = stage,
				.since = setInfo.timestamp,
				.stageSince = setInfo.timestamp,
			}
		);
		impl_bond_index_of(setInfo.a).emplace_back(key);
		impl_bond_index_of(setInfo.b).emplace_back(key);
		return;
	}

	// -- or further along
	if (!romance || it->stage == stage) { return; }
	it->stage = stage;
	it->stageSince = setInfo.timestamp;
	bool const further = (
		romance_stage_current(stage)
		&& (!romance_stage_current(it->peak) || it->peak < stage)
	);
	if (further) { it->peak = stage; }
}

auto csim::bond_end(
	PersonId const a,
	PersonId const b,
	BondKind const kind
) -> void
{
	std::tuple const key = impl_bond_key_of(a, b, kind);
	auto const it = impl_bond_lower_bound(key);
	if (it == impl_bonds().end() || impl_bond_key(*it) != key) { return; }
	impl_bonds().erase(it);
	std::erase(impl_bond_index_of(a), key);
	std::erase(impl_bond_index_of(b), key);
}

auto csim::bond_find(
	PersonId const a,
	PersonId const b,
	BondKind const kind
) -> std::optional<Bond>
{
	std::tuple const key = impl_bond_key_of(a, b, kind);
	auto const it = impl_bond_lower_bound(key);
	bool const found = it != impl_bonds().end() && impl_bond_key(*it) == key;
	return found ? std::optional { *it } : std::nullopt;
}

auto csim::bonds_of(PersonId const person) -> std::vector<Bond>
{
	std::vector<Bond> of {};
	if (person.value >= impl_bond_index().size()) { return of; }
	for (ImplBondKey const & key : impl_bond_index()[person.value]) {
		auto const it = impl_bond_lower_bound(key);
		SRAT_ASSERT(it != impl_bonds().end() && impl_bond_key(*it) == key);
		of.emplace_back(*it);
	}
	return of;
}

auto csim::bonds() -> srat::slice<Bond const>
{
	std::vector<Bond> const & live = impl_bonds();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::bonds_clear() -> void
{
	impl_bonds().clear();
	impl_bond_index().clear();
}

auto csim::bonds_timestamps_cap(CalendarTimestamp const cap) -> void
{
	for (Bond & bond : impl_bonds()) {
		bond.since = std::min(bond.since, cap);
		bond.stageSince = std::min(bond.stageSince, cap);
	}
}

// -----------------------------------------------------------------------------
// -- romance
// -----------------------------------------------------------------------------

auto csim::bond_romances_of(PersonId const person) -> std::vector<Bond>
{
	std::vector<Bond> romances = bonds_of(person);
	std::erase_if(
		romances,
		[](Bond const & bond) {
			return (
				bond.kind != BondKind::Romance
				|| !romance_stage_current(bond.stage)
			);
		}
	);
	std::ranges::stable_sort(
		romances,
		[](Bond const & x, Bond const & y) { return x.stage > y.stage; }
	);
	return romances;
}

auto csim::bond_partner(PersonId const person) -> std::optional<PersonId>
{
	std::vector<Bond> const romances = bond_romances_of(person);
	if (romances.empty()) { return std::nullopt; }
	if (!romance_stage_committed(romances.front().stage)) {
		return std::nullopt;
	}
	return romances.front().other(person);
}

auto csim::bond_unfaithful(PersonId const person) -> bool
{
	std::vector<Bond> const romances = bond_romances_of(person);
	bool const committed = (
		!romances.empty() && romance_stage_committed(romances.front().stage)
	);
	return committed && romances.size() > 1u;
}
