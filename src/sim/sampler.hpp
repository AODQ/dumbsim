#pragma once

#include <srat/core-types.hpp>

#include <string_view>

namespace csim
{
	// returns a well distributed hash of the value
	[[nodiscard]] inline constexpr
	auto hash_u64(u64 const value) -> u64
	{
		// -- splitmix64 finalizer
		u64 const a = value + 0x9e3779b97f4a7c15u;
		u64 const b = (a ^ (a >> 30u)) * 0xbf58476d1ce4e5b9u;
		u64 const c = (b ^ (b >> 27u)) * 0x94d049bb133111ebu;
		return c ^ (c >> 31u);
	}

	// returns a hash of the pair, where the order of the pair matters
	[[nodiscard]] inline constexpr
	auto hash_u64_combine(u64 const seed, u64 const value) -> u64
	{
		return hash_u64(seed ^ hash_u64(value));
	}

	// returns a hash of the tag, used to keep random decisions independent
	[[nodiscard]] inline consteval
	auto hash_tag(std::string_view const tag) -> u64
	{
		// -- fnv-1a
		u64 hash = 0xcbf29ce484222325u;
		for (char const c : tag) {
			hash = (hash ^ static_cast<u8>(c)) * 0x100000001b3u;
		}
		return hash_u64(hash);
	}

	struct SampleStreamCreateInfo {
		u64 worldSeed;
		// tick, day or any other time the decision is bound to
		u64 time;
		u64 entity;
		// from hash_tag, identifies the decision being made
		u64 tag;
	};

	// deterministic stream of random samples
	struct SampleStream {
		u64 state;

		[[nodiscard]] static constexpr
		auto create(SampleStreamCreateInfo const & info) -> SampleStream
		{
			u64 const a = hash_u64_combine(info.worldSeed, info.time);
			u64 const b = hash_u64_combine(a, info.entity);
			return SampleStream { .state = hash_u64_combine(b, info.tag) };
		}

		[[nodiscard]] constexpr
		auto nextU64() -> u64
		{
			state += 1u;
			return hash_u64(state);
		}

		// uniform in [min, max), requires min < max
		[[nodiscard]] constexpr
		auto nextU32Range(u32 const min, u32 const max) -> u32
		{
			SRAT_ASSERT(min < max);
			// -- multiply-shift instead of modulo to avoid bias
			u64 const span = max - min;
			u64 const sample = nextU64() >> 32u;
			return min + static_cast<u32>((sample * span) >> 32u);
		}

		// uniform in [0, 1)
		[[nodiscard]] constexpr
		auto nextF32() -> f32
		{
			// -- top 24 bits fill the f32 mantissa exactly
			u64 const sample = nextU64() >> 40u;
			return static_cast<f32>(sample) * 0x1.0p-24f;
		}

		// returns true with the given probability in [0, 1]
		[[nodiscard]] constexpr
		auto nextChance(f32 const probability) -> bool
		{
			return nextF32() < probability;
		}
	};
}
