#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y"), z = var("z");

TEST(CaseSplit, EachSolutionHasItsOwnDeterminedVariables) {
	const auto solutions = solutionsOf({equation(x * y, 0)});
	ASSERT_EQ(solutions.size(), 2u);
	ASSERT_EQ(solutions[0].values.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 0));
	ASSERT_EQ(solutions[1].values.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[1], "y"), 0));
}

TEST(CaseSplit, CoversAVanishingCoefficient) {
	const auto solutions = solutionsOf({equation(x * z, y)});
	ASSERT_EQ(solutions.size(), 2u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), y / z));
	EXPECT_EQ(restrictionOn(solutions[0], "z").exclusions.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[1], "y"), 0));
	EXPECT_TRUE(sameValue(valueOf(solutions[1], "z"), 0));
}

TEST(Restriction, ExcludesAZeroDenominator) {
	const auto solutions = solutionsOf({equation(x * z, 1)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 1 / z));
	const SolutionSet restriction = restrictionOn(solutions[0], "z");
	ASSERT_EQ(restriction.exclusions.size(), 1u);
	EXPECT_TRUE(sameValue(restriction.exclusions[0].base, 0));
	EXPECT_TRUE(sameValue(restriction.exclusions[0].step, 0));
}

TEST(Restriction, KeepsARadicandNonnegative) {
	const auto solutions = solutionsOf({equation(x * x, z)});
	ASSERT_EQ(solutions.size(), 2u);
	for (const SystemSolution & solution : solutions) {
		const SolutionSet restriction = restrictionOn(solution, "z");
		ASSERT_EQ(restriction.intervals.size(), 1u);
		EXPECT_TRUE(restriction.intervals[0].hasLower);
		EXPECT_TRUE(restriction.intervals[0].lowerClosed);
		EXPECT_FALSE(restriction.intervals[0].hasUpper);
		EXPECT_TRUE(sameValue(restriction.intervals[0].lower, 0));
	}
}

TEST(Restriction, MovesFromADeterminedToAnUndeterminedVariable) {
	const auto solutions = solutionsOf(
		{equation(1, 1, {nonzero(x)}), equation(x + y, 3)});
	ASSERT_EQ(solutions.size(), 1u);
	const SolutionSet restriction = restrictionOn(solutions[0], "y");
	ASSERT_EQ(restriction.exclusions.size(), 1u);
	EXPECT_TRUE(sameValue(restriction.exclusions[0].base, 3));
}

TEST(PrintSystem, RestrictionFollowsTheValues) {
	SolutionSet restriction(sym("z"));
	restriction.exclusions.push_back({0, 0});
	EXPECT_EQ(printed(SystemSolutionSet{{{{{sym("x"), 1 / z}}, {}, {restriction}}}}),
		"x = 1/z, z \\ne 0");
}

} // namespace
