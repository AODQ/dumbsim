#include <sim/workplace.hpp>

#include <srat/core-handle.hpp>

#include <algorithm>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

struct ImplWorkplaceData {
	std::string name;
	csim::WorldSite site;
	// in hiring order
	std::vector<entt::entity> workers;
};

static constexpr u32 skImplWorkplaceMaxCount = 1u << 12u;

using ImplWorkplacePool = // (
	srat::HandlePool<csim::Workplace, ImplWorkplaceData>
; // )

static
auto impl_workplace_pool() -> ImplWorkplacePool &
{
	static ImplWorkplacePool sPool = (
		ImplWorkplacePool::create(skImplWorkplaceMaxCount, "workplace")
	);
	return sPool;
}

// every live workplace, in creation order
static
auto impl_workplaces() -> std::vector<csim::Workplace> &
{
	static std::vector<csim::Workplace> sWorkplaces {};
	return sWorkplaces;
}

static
auto impl_workplace_data(
	csim::Workplace const workplace
) -> ImplWorkplaceData &
{
	ImplWorkplaceData * const data = impl_workplace_pool().get(workplace);
	SRAT_ASSERT(data != nullptr);
	return *data;
}

// -----------------------------------------------------------------------------
// -- work shift
// -----------------------------------------------------------------------------

auto csim::work_shift_on_weekday(
	WorkShift const & shift,
	u32 const weekday
) -> bool
{
	SRAT_ASSERT(weekday < skCalendarDaysPerWeek);
	return (shift.weekdays >> weekday) & 1u;
}

// -----------------------------------------------------------------------------
// -- workplace
// -----------------------------------------------------------------------------

auto csim::workplace_create(
	WorkplaceCreateInfo const & createInfo,
	std::source_location const loc
) -> Workplace
{
	Workplace const workplace = impl_workplace_pool().allocate(
		ImplWorkplaceData {
			.name = createInfo.name,
			.site = createInfo.site,
			.workers = {},
		},
		loc
	);
	impl_workplaces().emplace_back(workplace);
	return workplace;
}

auto csim::workplace_destroy(Workplace const workplace) -> void
{
	std::erase_if(
		impl_workplaces(),
		[workplace](Workplace const live) { return live.id == workplace.id; }
	);
	impl_workplace_pool().free(workplace);
}

auto csim::workplace_valid(Workplace const workplace) -> bool
{
	return impl_workplace_pool().valid(workplace);
}

auto csim::workplaces() -> srat::slice<Workplace const>
{
	std::vector<Workplace> const & live = impl_workplaces();
	if (live.empty()) { return {}; }
	return { live.data(), live.size() };
}

auto csim::workplace_name(Workplace const workplace) -> std::string_view
{
	return impl_workplace_data(workplace).name;
}

auto csim::workplace_site(Workplace const workplace) -> WorldSite
{
	return impl_workplace_data(workplace).site;
}

auto csim::workplace_worker_add(
	Workplace const workplace,
	entt::entity const worker
) -> void
{
	ImplWorkplaceData & data = impl_workplace_data(workplace);
	SRAT_ASSERT(!std::ranges::contains(data.workers, worker));
	data.workers.emplace_back(worker);
}

auto csim::workplace_workers(
	Workplace const workplace
) -> srat::slice<entt::entity const>
{
	std::vector<entt::entity> const & workers = (
		impl_workplace_data(workplace).workers
	);
	if (workers.empty()) { return {}; }
	return { workers.data(), workers.size() };
}
