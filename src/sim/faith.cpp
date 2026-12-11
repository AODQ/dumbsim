#include <sim/faith.hpp>

#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplFaithChurch {
	csim::Faith faith;
	csim::WorldSite site;
};

static
auto impl_faith_churches() -> std::vector<ImplFaithChurch> &
{
	static std::vector<ImplFaithChurch> sChurches {};
	return sChurches;
}

// -----------------------------------------------------------------------------
// -- faith
// -----------------------------------------------------------------------------

auto csim::faith_church_add(Faith const faith, WorldSite const site) -> void
{
	impl_faith_churches().emplace_back(
		ImplFaithChurch { .faith = faith, .site = site }
	);
}

auto csim::faith_of_church(WorldSite const site) -> Faith
{
	for (ImplFaithChurch const & church : impl_faith_churches()) {
		if (church.site == site) { return church.faith; }
	}
	return Faith::None;
}

auto csim::faith_churches_clear() -> void
{
	impl_faith_churches().clear();
}
