#pragma once

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <algorithm>
#include <vector>

// -----------------------------------------------------------------------------
// -- post log
// -----------------------------------------------------------------------------
// a permanent log that any worker can post to, where posts become part of the
//   log in a deterministic order once committed

namespace csim
{
	// workers at or above this can't post
	static constexpr u32 skPostLogWorkerMax = 64u;

	template <typename T>
	struct PostLog {
		// queues a value, only the worker itself may post to its index
		auto post(u32 const worker, T const & value) -> void;

		// sorts every queued value by `before` and appends them to the log
		// returns the appended values
		template <typename Before>
		auto commit(Before && before) -> srat::slice<T const>;

		// committed values, in commit order
		[[nodiscard]]
		auto entries() const -> srat::slice<T const>;

		// removes every queued and committed value
		auto clear() -> void;

	private:
		srat::array<std::vector<T>, skPostLogWorkerMax> implQueues;
		std::vector<T> implEntries;
	};
}

// -----------------------------------------------------------------------------
// -- post log impl
// -----------------------------------------------------------------------------

template <typename T>
inline
auto csim::PostLog<T>::post(u32 const worker, T const & value) -> void
{
	SRAT_ASSERT(worker < skPostLogWorkerMax);
	implQueues[worker].emplace_back(value);
}

template <typename T>
template <typename Before>
inline
auto csim::PostLog<T>::commit(Before && before) -> srat::slice<T const>
{
	// -- gather every queue
	std::vector<T> pending;
	for (std::vector<T> & queue : implQueues) {
		pending.insert(pending.end(), queue.begin(), queue.end());
		queue.clear();
	}
	if (pending.empty()) { return {}; }

	// -- sort and append
	std::ranges::sort(pending, before);
	usize const start = implEntries.size();
	implEntries.insert(implEntries.end(), pending.begin(), pending.end());
	return { implEntries.data() + start, pending.size() };
}

template <typename T>
inline
auto csim::PostLog<T>::entries() const -> srat::slice<T const>
{
	if (implEntries.empty()) { return {}; }
	return { implEntries.data(), implEntries.size() };
}

template <typename T>
inline
auto csim::PostLog<T>::clear() -> void
{
	for (std::vector<T> & queue : implQueues) { queue.clear(); }
	implEntries.clear();
}
