#pragma once

#include <type_traits>
#include <utility>

// -----------------------------------------------------------------------------
// -- inline expression
// -----------------------------------------------------------------------------
// evaluates a block in place, to allow 'SSA' style constant registers
//   for values computed in steps, without requiring helper functions

namespace detail
{
	struct ImplInlineExprTag {};

	template <typename Fn>
	inline
	auto operator+(ImplInlineExprTag const, Fn && fn) -> decltype(fn())
	{
		return fn();
	}
}

#define InlineExpr ::detail::ImplInlineExprTag {} + [&]()

// -----------------------------------------------------------------------------
// -- defer
// -----------------------------------------------------------------------------
// runs a block when the enclosing scope exits, in reverse order of declaration

namespace detail
{
	template <typename Fn>
	struct ImplDefer {
		Fn fn;

		~ImplDefer();
	};

	struct ImplDeferTag {};

	template <typename Fn>
	inline
	auto operator+(
		ImplDeferTag const,
		Fn && fn
	) -> ImplDefer<std::decay_t<Fn>>
	{
		return ImplDefer<std::decay_t<Fn>> { std::forward<Fn>(fn) };
	}
}

template <typename Fn>
inline
detail::ImplDefer<Fn>::ImplDefer::~ImplDefer()
{
	fn();
}

#define ImplDeferConcatInner(a, b) a##b
#define ImplDeferConcat(a, b) ImplDeferConcatInner(a, b)

#define Defer \
	auto const ImplDeferConcat(implDefer, __COUNTER__) = \
		::detail::ImplDeferTag {} + [&]() \
/**/
