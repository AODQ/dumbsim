#include <sim/sampler.hpp>

#include <doctest/doctest.h>

#include <array>

namespace
{
	constexpr csim::SampleStreamCreateInfo skInfo {
		.worldSeed = 7u,
		.time = 3u,
		.entity = 42u,
		.tag = csim::hash_tag("test"),
	};
}

TEST_CASE("sampler [hash_tag distinguishes tags]") {
	static_assert(csim::hash_tag("a") == csim::hash_tag("a"));
	static_assert(csim::hash_tag("a") != csim::hash_tag("b"));
	static_assert(csim::hash_tag("ab") != csim::hash_tag("ba"));
	CHECK(csim::hash_tag("evening-plan") != csim::hash_tag("target-tile"));
}

TEST_CASE("sampler [same key gives same sequence]") {
	// arrange
	csim::SampleStream a = csim::SampleStream::create(skInfo);
	csim::SampleStream b = csim::SampleStream::create(skInfo);

	// check
	for (u32 i = 0u; i < 64u; ++i) {
		CHECK(a.nextU64() == b.nextU64());
	}
}

TEST_CASE("sampler [every key field changes the sequence]") {
	// arrange
	auto const first = [](csim::SampleStreamCreateInfo const & info) {
		csim::SampleStream stream = csim::SampleStream::create(info);
		return stream.nextU64();
	};
	csim::SampleStreamCreateInfo seed = skInfo;
	seed.worldSeed += 1u;
	csim::SampleStreamCreateInfo time = skInfo;
	time.time += 1u;
	csim::SampleStreamCreateInfo entity = skInfo;
	entity.entity += 1u;
	csim::SampleStreamCreateInfo tag = skInfo;
	tag.tag = csim::hash_tag("other");

	// check
	u64 const base = first(skInfo);
	CHECK(first(seed) != base);
	CHECK(first(time) != base);
	CHECK(first(entity) != base);
	CHECK(first(tag) != base);
}

TEST_CASE("sampler [key fields are not interchangeable]") {
	// arrange
	csim::SampleStreamCreateInfo const timeOne {
		.worldSeed = 0u, .time = 1u, .entity = 0u, .tag = 0u,
	};
	csim::SampleStreamCreateInfo const entityOne {
		.worldSeed = 0u, .time = 0u, .entity = 1u, .tag = 0u,
	};
	csim::SampleStream a = csim::SampleStream::create(timeOne);
	csim::SampleStream b = csim::SampleStream::create(entityOne);

	// check
	CHECK(a.nextU64() != b.nextU64());
}

TEST_CASE("sampler [range stays in bounds and covers every value]") {
	// arrange
	csim::SampleStream stream = csim::SampleStream::create(skInfo);
	u32 constexpr min = 10u;
	u32 constexpr max = 20u;
	std::array<u32, max - min> counts {};

	// act
	u32 constexpr draws = 10'000u;
	for (u32 i = 0u; i < draws; ++i) {
		u32 const value = stream.nextU32Range(min, max);
		REQUIRE(value >= min);
		REQUIRE(value < max);
		counts[value - min] += 1u;
	}

	// check
	for (u32 const count : counts) {
		CHECK_MESSAGE(count > 800u, "bucket count: ", count);
		CHECK_MESSAGE(count < 1200u, "bucket count: ", count);
	}
}

TEST_CASE("sampler [range of one value always returns it]") {
	csim::SampleStream stream = csim::SampleStream::create(skInfo);
	for (u32 i = 0u; i < 32u; ++i) {
		CHECK(stream.nextU32Range(5u, 6u) == 5u);
	}
}

TEST_CASE("sampler [f32 stays in [0, 1)]") {
	csim::SampleStream stream = csim::SampleStream::create(skInfo);
	for (u32 i = 0u; i < 10'000u; ++i) {
		f32 const value = stream.nextF32();
		REQUIRE(value >= 0.0f);
		REQUIRE(value < 1.0f);
	}
}

TEST_CASE("sampler [chance of 0 and 1 are never and always]") {
	csim::SampleStream stream = csim::SampleStream::create(skInfo);
	for (u32 i = 0u; i < 1'000u; ++i) {
		CHECK_FALSE(stream.nextChance(0.0f));
		CHECK(stream.nextChance(1.0f));
	}
}

TEST_CASE("sampler [chance matches its probability]") {
	// arrange
	csim::SampleStream stream = csim::SampleStream::create(skInfo);
	u32 hits = 0u;

	// act
	for (u32 i = 0u; i < 10'000u; ++i) {
		hits += stream.nextChance(0.25f) ? 1u : 0u;
	}

	// check
	CHECK_MESSAGE(hits > 2'300u, "hits: ", hits);
	CHECK_MESSAGE(hits < 2'700u, "hits: ", hits);
}
