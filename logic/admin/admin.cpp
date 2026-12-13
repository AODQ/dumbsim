#include <admin/admin.hpp>

#include <algorithm>
#include <optional>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// how long looking a question up takes
static constexpr csim::CalendarDuration skImplAdminLookUp = (
	csim::calendar_minutes(5u)
);

namespace
{
	// what one admin is in the middle of
	struct ImplAdminWork {
		csim::api::IdNumber admin;
		u32 ticket;
		csim::CalendarTimestamp doneAt;
	};

	struct ImplAdminState {
		std::vector<ImplAdminWork> work {};
		u32 answered { 0u };
	};
}

static
auto impl_admin() -> ImplAdminState &
{
	static ImplAdminState sState {};
	return sState;
}

// -----------------------------------------------------------------------------
// -- city admin
// -----------------------------------------------------------------------------

auto csim::logic::admin_update(
	srat::slice<api::CityAdmin * const> const admins
) -> void
{
	ImplAdminState & state = impl_admin();
	for (api::CityAdmin * const admin : admins) {
		std::vector<api::RecordsRequest> const waiting = admin->requests();
		auto const own = std::ranges::find(
			state.work,
			admin->id(),
			&ImplAdminWork::admin
		);

		// -- done looking it up, so answers it
		if (own != state.work.end()) {
			auto const request = std::ranges::find(
				waiting,
				own->ticket,
				&api::RecordsRequest::ticket
			);
			if (request == waiting.end()) {
				state.work.erase(own);
				continue;
			}
			if (admin->now() < own->doneAt) { continue; }
			admin->answer(
				api::RecordsAnswer {
					.ticket = request->ticket,
					.query = request->query,
					.records = admin->lookUp(request->query),
				}
			);
			state.answered += 1u;
			state.work.erase(own);
			continue;
		}

		// -- or takes the oldest question nobody else is on
		for (api::RecordsRequest const & request : waiting) {
			bool const taken = std::ranges::contains(
				state.work,
				request.ticket,
				&ImplAdminWork::ticket
			);
			if (taken) { continue; }
			state.work.emplace_back(
				ImplAdminWork {
					.admin = admin->id(),
					.ticket = request.ticket,
					.doneAt = admin->now() + skImplAdminLookUp,
				}
			);
			break;
		}
	}
}

auto csim::logic::admin_answered() -> u32
{
	return impl_admin().answered;
}

auto csim::logic::admin_clear() -> void
{
	impl_admin() = ImplAdminState {};
}
