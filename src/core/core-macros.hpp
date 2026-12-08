#pragma once

#include <type_traits>
#include <utility>

// -----------------------------------------------------------------------------
// -- inline expression
// -----------------------------------------------------------------------------
// REVIEW evaluates a block in place, so a value computed in steps can still be
// REVIEW const:
// REVIEW   Type const value = InlineExpr { ...; return result; };
// REVIEW   Type const value = InlineExpr -> Type { ...; return result; };

namespace csim
{
	struct ImplInlineExprTag {};

	template <typename Fn>
	inline
	auto operator+(ImplInlineExprTag const, Fn && fn) -> decltype(fn())
	{
		return fn();
	}
}

#define InlineExpr ::csim::ImplInlineExprTag {} + [&]()

// -----------------------------------------------------------------------------
// -- defer
// -----------------------------------------------------------------------------
// REVIEW runs a block when the enclosing scope exits, in reverse order of
// REVIEW declaration:
// REVIEW   Defer { resource_destroy(resource); };

namespace csim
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

// REVIEW defined within the namespace, as clang can't find the destructor's
// REVIEW name through csim::ImplDefer<Fn>::~
namespace csim
{
	template <typename Fn>
	inline
	ImplDefer<Fn>::~ImplDefer()
	{
		fn();
	}
}

#define ImplDeferConcatInner(a, b) a##b
#define ImplDeferConcat(a, b) ImplDeferConcatInner(a, b)

#define Defer \
	auto const ImplDeferConcat(implDefer, __COUNTER__) = \
		::csim::ImplDeferTag {} + [&]() \
/**/
