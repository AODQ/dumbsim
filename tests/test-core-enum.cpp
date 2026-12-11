#include <core/core-enum.hpp>

#include <doctest/doctest.h>

namespace
{
	enum struct TestScoped : u8 {
		Alpha,
		Beta,
		Gamma = 5,
	};

	enum TestUnscoped : i32 {
		TestUnscopedLeft = 0,
		TestUnscopedRight = 3,
	};
}

TEST_CASE("enum_name [compile-time scoped enum]") {
	static_assert(csim::enum_name<TestScoped::Alpha>() == "Alpha");
	static_assert(csim::enum_name<TestScoped::Gamma>() == "Gamma");
	CHECK(csim::enum_name<TestScoped::Beta>() == "Beta");
}

TEST_CASE("enum_name [compile-time value without enumerator is empty]") {
	static_assert(csim::enum_name<static_cast<TestScoped>(2)>().empty());
	CHECK(csim::enum_name<static_cast<TestScoped>(4)>().empty());
}

TEST_CASE("enum_name [compile-time unscoped enum]") {
	CHECK(csim::enum_name<TestUnscopedRight>() == "TestUnscopedRight");
}

TEST_CASE("enum_name [runtime matches compile-time]") {
	CHECK(csim::enum_name(TestScoped::Alpha) == "Alpha");
	CHECK(csim::enum_name(TestScoped::Beta) == "Beta");
	CHECK(csim::enum_name(TestScoped::Gamma) == "Gamma");
	CHECK(csim::enum_name(TestUnscopedLeft) == "TestUnscopedLeft");
}

TEST_CASE("enum_name [runtime gap and out of range are empty]") {
	CHECK(csim::enum_name(static_cast<TestScoped>(3)).empty());
	CHECK(csim::enum_name(static_cast<TestScoped>(200)).empty());
	CHECK(csim::enum_name(static_cast<TestUnscoped>(-1)).empty());
	CHECK(
		csim::enum_name(static_cast<TestUnscoped>(csim::skEnumNameMaxValue))
		.empty()
	);
}
