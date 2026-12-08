#pragma once

#include <srat/core-types.hpp>

#include <array>
#include <string_view>
#include <type_traits>
#include <utility>

namespace csim
{
	// returns the unqualified name of an enum value, or an empty string if the
	// value does not name an enumerator
	template <auto EnumValue>
	[[nodiscard]] inline consteval
	auto enum_name() -> std::string_view
	{
		static_assert(
			std::is_enum_v<decltype(EnumValue)>,
			"enum_name requires an enum value"
		);

		// -- find the value within the signature
		// GCC: "... [with auto EnumValue = ns::Kind::Wall; ...]"
		// clang: "... [EnumValue = ns::Kind::Wall]"
		std::string_view const signature = __PRETTY_FUNCTION__;
		std::string_view const marker = "EnumValue = ";
		usize const valueStart = signature.find(marker) + marker.size();
		usize const valueEnd = signature.find_first_of(";]", valueStart);
		std::string_view const value = (
			signature.substr(valueStart, valueEnd - valueStart)
		);

		// -- strip scopes, anonymous namespaces and casts such as "(ns::Kind)5"
		usize const nameStart = value.find_last_of(":)");
		std::string_view const name = (
			nameStart == std::string_view::npos
			? value
			: value.substr(nameStart + 1u)
		);

		// -- a cast leaves a number, which can't be an enumerator
		bool const isNumber = (
			name.empty()
			|| name.front() == '-'
			|| (name.front() >= '0' && name.front() <= '9')
		);
		return isNumber ? std::string_view {} : name;
	}

	// enums with values at or above this can't be used in enum_name(value)
	static constexpr u32 skEnumNameMaxValue = 64u;

	template <typename Enum, usize ... Values>
	[[nodiscard]] inline consteval
	auto impl_enum_name_table(
		std::index_sequence<Values ...>
	) -> std::array<std::string_view, sizeof...(Values)>
	{
		return { enum_name<static_cast<Enum>(Values)>() ... };
	}

	// returns the unqualified name of an enum value, or an empty string if the
	// value does not name an enumerator
	template <typename Enum>
	[[nodiscard]] inline constexpr
	auto enum_name(Enum const value) -> std::string_view
	{
		static_assert(std::is_enum_v<Enum>, "enum_name requires an enum value");
		using Table = std::array<std::string_view, skEnumNameMaxValue>;
		static constexpr Table skTable = (
			impl_enum_name_table<Enum>(
				std::make_index_sequence<skEnumNameMaxValue>{}
			)
		);
		auto const index = static_cast<std::underlying_type_t<Enum>>(value);
		if (index < 0 || static_cast<u64>(index) >= skEnumNameMaxValue) {
			return {};
		}
		return skTable[static_cast<usize>(index)];
	}
}
