#include <core/core-post-log.hpp>

#include <doctest/doctest.h>

#include <vector>

static
auto test_values(csim::PostLog<u32> const & log) -> std::vector<u32>
{
	srat::slice<u32 const> const entries = log.entries();
	return std::vector<u32>(entries.begin(), entries.end());
}

TEST_CASE("post log [posts appear only once committed]") {
	// arrange
	csim::PostLog<u32> log;
	log.post(0u, 7u);

	// check
	CHECK(log.entries().empty());
	srat::slice<u32 const> const appended = log.commit(std::less<u32> {});
	CHECK(appended.size() == 1u);
	CHECK(test_values(log) == std::vector<u32> { 7u });
}

TEST_CASE("post log [commit order doesn't depend on the worker]") {
	// arrange
	csim::PostLog<u32> spread;
	csim::PostLog<u32> single;
	std::vector<u32> const values { 5u, 1u, 4u, 2u, 3u };
	for (usize index = 0u; index < values.size(); ++index) {
		spread.post(static_cast<u32>(index % 3u), values[index]);
		single.post(0u, values[index]);
	}

	// act
	spread.commit(std::less<u32> {});
	single.commit(std::less<u32> {});

	// check
	CHECK(test_values(spread) == std::vector<u32> { 1u, 2u, 3u, 4u, 5u });
	CHECK(test_values(spread) == test_values(single));
}

TEST_CASE("post log [later commits append after earlier ones]") {
	// arrange
	csim::PostLog<u32> log;
	log.post(0u, 9u);
	log.commit(std::less<u32> {});
	log.post(1u, 1u);

	// act
	srat::slice<u32 const> const appended = log.commit(std::less<u32> {});

	// check
	REQUIRE(appended.size() == 1u);
	CHECK(appended[0] == 1u);
	CHECK(test_values(log) == std::vector<u32> { 9u, 1u });
}

TEST_CASE("post log [clear removes queued and committed values]") {
	// arrange
	csim::PostLog<u32> log;
	log.post(0u, 1u);
	log.commit(std::less<u32> {});
	log.post(0u, 2u);

	// act
	log.clear();
	log.commit(std::less<u32> {});

	// check
	CHECK(log.entries().empty());
}
