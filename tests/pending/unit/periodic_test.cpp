#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y");

TEST(PeriodicSolution, SharesItsParameterWithDependentVariables) {
	const auto solutions = solutionsOf(
		{equation(GiNaC::sin(x), 0), equation(y, x + 1)});
	ASSERT_EQ(solutions.size(), 1u);
	ASSERT_EQ(solutions[0].parameters.size(), 1u);
	const GiNaC::ex k = solutions[0].parameters[0];
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), k * GiNaC::Pi));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), 1 + k * GiNaC::Pi));
}

TEST(PeriodicSolution, KeepsIndependentParametersApart) {
	const auto solutions = solutionsOf(
		{equation(GiNaC::sin(x), 0), equation(GiNaC::sin(y), 0)});
	ASSERT_EQ(solutions.size(), 1u);
	ASSERT_EQ(solutions[0].parameters.size(), 2u);
	const GiNaC::ex k = solutions[0].parameters[0];
	const GiNaC::ex m = solutions[0].parameters[1];
	EXPECT_FALSE(k.is_equal(m));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), k * GiNaC::Pi));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), m * GiNaC::Pi));
}

TEST(PeriodicSolution, IsNarrowedByAnotherEquation) {
	const auto solutions = solutionsOf(
		{equation(GiNaC::sin(x), 0), equation(x, GiNaC::Pi)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_TRUE(solutions[0].parameters.empty());
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), GiNaC::Pi));
	EXPECT_TRUE(std::holds_alternative<Contradiction>(solveSystem(
		{equation(GiNaC::sin(x), 0), equation(x, GiNaC::Pi / 2)})));
}

} // namespace
