#include <core/core-multi-vector.hpp>

#include <doctest/doctest.h>

#include <string>
#include <vector>

using TestRows = csim::MultiVector<u32, f32, std::string>;

// REVIEW returns the u32 column as a vector, for comparisons
static
auto test_ids(TestRows const & rows) -> std::vector<u32>
{
	srat::slice<u32 const> const ids = rows.column<u32>();
	return std::vector<u32>(ids.begin(), ids.end());
}

// REVIEW returns true if every column has the same length as the rows
static
auto test_columns_match(TestRows const & rows) -> bool
{
	return (
		rows.column<0>().size() == rows.size()
		&& rows.column<1>().size() == rows.size()
		&& rows.column<2>().size() == rows.size()
	);
}

static
auto test_rows_create() -> TestRows
{
	TestRows rows;
	rows.emplaceBack(1u, 1.5f, "one");
	rows.emplaceBack(2u, 2.5f, "two");
	rows.emplaceBack(3u, 3.5f, "three");
	return rows;
}

// -----------------------------------------------------------------------------
// -- size
// -----------------------------------------------------------------------------

TEST_CASE("multi vector [new is empty]") {
	TestRows const rows;
	CHECK(rows.empty());
	CHECK(rows.size() == 0u);
	CHECK(rows.column<u32>().empty());
	CHECK(test_columns_match(rows));
}

TEST_CASE("multi vector [clear empties every column]") {
	TestRows rows = test_rows_create();
	rows.clear();
	CHECK(rows.empty());
	CHECK(test_columns_match(rows));
}

// -----------------------------------------------------------------------------
// -- rows
// -----------------------------------------------------------------------------

TEST_CASE("multi vector [emplace back fills every column]") {
	// act
	TestRows const rows = test_rows_create();

	// check
	REQUIRE(rows.size() == 3u);
	CHECK(test_columns_match(rows));
	CHECK(rows.column<u32>()[1] == 2u);
	CHECK(rows.column<f32>()[1] == 2.5f);
	CHECK(rows.column<std::string>()[1] == "two");
}

TEST_CASE("multi vector [erase keeps the order of later rows]") {
	// arrange
	TestRows rows = test_rows_create();

	// act
	rows.erase(0u);

	// check
	CHECK(test_ids(rows) == std::vector<u32> { 2u, 3u });
	CHECK(rows.column<std::string>()[0] == "two");
	CHECK(rows.column<std::string>()[1] == "three");
	CHECK(test_columns_match(rows));
}

TEST_CASE("multi vector [swap exchanges whole rows]") {
	// arrange
	TestRows rows = test_rows_create();

	// act
	rows.swap(0u, 2u);

	// check
	CHECK(test_ids(rows) == std::vector<u32> { 3u, 2u, 1u });
	CHECK(rows.column<f32>()[0] == 3.5f);
	CHECK(rows.column<std::string>()[0] == "three");
	CHECK(rows.column<std::string>()[2] == "one");
}

TEST_CASE("multi vector [swap then pop back removes without order]") {
	// arrange
	TestRows rows = test_rows_create();

	// act
	rows.swap(0u, rows.size() - 1u);
	rows.popBack();

	// check
	CHECK(test_ids(rows) == std::vector<u32> { 3u, 2u });
	CHECK(rows.column<std::string>()[0] == "three");
	CHECK(test_columns_match(rows));
}

// -----------------------------------------------------------------------------
// -- columns
// -----------------------------------------------------------------------------

TEST_CASE("multi vector [columns by index and by type are the same]") {
	TestRows rows = test_rows_create();
	CHECK(rows.column<0>().ptr() == rows.column<u32>().ptr());
	CHECK(rows.column<2>().ptr() == rows.column<std::string>().ptr());
}

TEST_CASE("multi vector [columns are writable]") {
	// arrange
	TestRows rows = test_rows_create();

	// act
	rows.column<f32>()[2] = 9.0f;

	// check
	CHECK(rows.column<f32>()[2] == 9.0f);
	CHECK(rows.column<u32>()[2] == 3u);
}

TEST_CASE("multi vector [repeated types are selected by index]") {
	// arrange
	csim::MultiVector<u32, u32> pairs;

	// act
	pairs.emplaceBack(10u, 20u);

	// check
	CHECK(pairs.column<0>()[0] == 10u);
	CHECK(pairs.column<1>()[0] == 20u);
}
