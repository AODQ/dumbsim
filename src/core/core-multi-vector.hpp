#pragma once

#include <srat/core-array.hpp>
#include <srat/core-types.hpp>

#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// -----------------------------------------------------------------------------
// -- multi vector
// -----------------------------------------------------------------------------
// REVIEW a struct of arrays, one contiguous column per type where row i is the
// REVIEW i-th element of every column, kept the same length

namespace csim
{
	template <typename ... Ts>
	struct MultiVector {
		static_assert(sizeof...(Ts) > 0u, "multi vector needs a column");
		static_assert(
			(!std::is_same_v<Ts, bool> && ...),
			"bool columns aren't contiguous, use u8"
		);

		template <usize Column>
		using ColumnType = std::tuple_element_t<Column, std::tuple<Ts ...>>;

		template <usize Column>
		using ColumnSlice = srat::slice<ColumnType<Column>>;

		template <usize Column>
		using ColumnSliceConst = srat::slice<ColumnType<Column> const>;

		// -- REVIEW size

		[[nodiscard]]
		auto size() const -> usize;

		[[nodiscard]]
		auto empty() const -> bool;

		auto reserve(usize const count) -> void;

		auto clear() -> void;

		// -- REVIEW rows

		// REVIEW appends a row, one value per column
		auto emplaceBack(Ts ... values) -> void;

		// REVIEW removes a row, keeping the order of the rows after it
		auto erase(usize const index) -> void;

		// REVIEW exchanges two rows
		auto swap(usize const a, usize const b) -> void;

		// REVIEW removes the last row
		auto popBack() -> void;

		// -- REVIEW columns

		template <usize Column>
		[[nodiscard]]
		auto column() -> ColumnSlice<Column>;

		template <usize Column>
		[[nodiscard]]
		auto column() const -> ColumnSliceConst<Column>;

		// REVIEW the column holding T, which must appear once among Ts
		template <typename T>
		[[nodiscard]]
		auto column() -> srat::slice<T>;

		template <typename T>
		[[nodiscard]]
		auto column() const -> srat::slice<T const>;

	private:
		std::tuple<std::vector<Ts> ...> columns;

		template <usize ... Is, typename Values>
		auto implEmplaceBack(
			std::index_sequence<Is ...>,
			Values && values
		) -> void;

		template <typename T>
		[[nodiscard]] static consteval
		auto implColumnIndex() -> usize;
	};
}

// -----------------------------------------------------------------------------
// -- multi vector impl
// -----------------------------------------------------------------------------

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::size() const -> usize
{
	return std::get<0>(columns).size();
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::empty() const -> bool
{
	return size() == 0u;
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::reserve(usize const count) -> void
{
	std::apply(
		[count](auto & ... column) { (column.reserve(count), ...); },
		columns
	);
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::clear() -> void
{
	std::apply(
		[](auto & ... column) { (column.clear(), ...); },
		columns
	);
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::emplaceBack(Ts ... values) -> void
{
	implEmplaceBack(
		std::index_sequence_for<Ts ...> {},
		std::forward_as_tuple(std::move(values) ...)
	);
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::erase(usize const index) -> void
{
	SRAT_ASSERT(index < size());
	auto const offset = static_cast<std::ptrdiff_t>(index);
	std::apply(
		[offset](auto & ... column) {
			(column.erase(column.begin() + offset), ...);
		},
		columns
	);
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::swap(usize const a, usize const b) -> void
{
	SRAT_ASSERT(a < size() && b < size());
	std::apply(
		[a, b](auto & ... column) {
			(std::swap(column[a], column[b]), ...);
		},
		columns
	);
}

template <typename ... Ts>
inline
auto csim::MultiVector<Ts ...>::popBack() -> void
{
	SRAT_ASSERT(!empty());
	std::apply(
		[](auto & ... column) { (column.pop_back(), ...); },
		columns
	);
}

template <typename ... Ts>
template <usize Column>
inline
auto csim::MultiVector<Ts ...>::column() -> ColumnSlice<Column>
{
	auto & values = std::get<Column>(columns);
	if (values.empty()) { return {}; }
	return { values.data(), values.size() };
}

template <typename ... Ts>
template <usize Column>
inline
auto csim::MultiVector<Ts ...>::column() const -> ColumnSliceConst<Column>
{
	auto const & values = std::get<Column>(columns);
	if (values.empty()) { return {}; }
	return { values.data(), values.size() };
}

template <typename ... Ts>
template <typename T>
inline
auto csim::MultiVector<Ts ...>::column() -> srat::slice<T>
{
	return column<implColumnIndex<T>()>();
}

template <typename ... Ts>
template <typename T>
inline
auto csim::MultiVector<Ts ...>::column() const -> srat::slice<T const>
{
	return column<implColumnIndex<T>()>();
}

template <typename ... Ts>
template <usize ... Is, typename Values>
inline
auto csim::MultiVector<Ts ...>::implEmplaceBack(
	std::index_sequence<Is ...>,
	Values && values
) -> void
{
	(
		std::get<Is>(columns).emplace_back(std::get<Is>(std::move(values))),
		...
	);
}

template <typename ... Ts>
template <typename T>
inline consteval
auto csim::MultiVector<Ts ...>::implColumnIndex() -> usize
{
	static_assert(
		(std::is_same_v<T, Ts> + ...) == 1,
		"type must appear exactly once to select its column"
	);
	usize index = 0u;
	usize found = 0u;
	((std::is_same_v<T, Ts> ? found = index : 0u, ++index), ...);
	return found;
}
