#include "system_test_support.hpp"

#include <memory>

namespace {

const GiNaC::ex x = var("x"), y = var("y");

// \floor is defined by the calculator, not by GiNaC.
GiNaC::ex floorOf(const std::string & name) {
	return CallNode("floor", std::make_unique<SymNode>(name)).evaluate();
}

TEST(IntervalSolution, LeavesTheRangedVariableUndetermined) {
	const auto solutions = solutionsOf(
		{equation(floorOf("x"), 2), equation(x + y, 5)});
	ASSERT_EQ(solutions.size(), 1u);
	ASSERT_EQ(solutions[0].values.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), 5 - x));

	const SolutionSet restriction = restrictionOn(solutions[0], "x");
	ASSERT_EQ(restriction.intervals.size(), 1u);
	const Interval & range = restriction.intervals[0];
	EXPECT_TRUE(range.hasLower && range.lowerClosed);
	EXPECT_TRUE(range.hasUpper && !range.upperClosed);
	EXPECT_TRUE(sameValue(range.lower, 2));
	EXPECT_TRUE(sameValue(range.upper, 3));
}

TEST(IntervalSolution, IsNarrowedByAnotherEquation) {
	const auto solutions = solutionsOf(
		{equation(floorOf("x"), 2), equation(2 * x, 5)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_TRUE(solutions[0].restrictions.empty());
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), GiNaC::numeric(5, 2)));
	EXPECT_TRUE(std::holds_alternative<Contradiction>(solveSystem(
		{equation(floorOf("x"), 2), equation(x, 7)})));
}

} // namespace
