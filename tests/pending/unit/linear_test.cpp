#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y");

TEST(LinearSystem, HasOneSolution) {
	const auto solutions = solutionsOf({equation(x + y, 3), equation(x - y, 1)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 2));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), 1));
	EXPECT_TRUE(solutions[0].parameters.empty());
	EXPECT_TRUE(solutions[0].restrictions.empty());
}

TEST(LinearSystem, KeepsExactFractions) {
	const auto solutions = solutionsOf({equation(2 * x + y, 1), equation(x - y, 1)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), GiNaC::numeric(2, 3)));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), GiNaC::numeric(-1, 3)));
}

TEST(LinearSystem, ListsVariablesAlphabetically) {
	// Created in reverse, so creation order cannot stand in for the names.
	const GiNaC::ex q = var("q"), p = var("p");
	const auto solutions = solutionsOf({equation(q + p, 3), equation(q - p, 1)});
	ASSERT_EQ(solutions.size(), 1u);
	ASSERT_EQ(solutions[0].values.size(), 2u);
	EXPECT_EQ(solutions[0].values[0].first.get_name(), "p");
	EXPECT_EQ(solutions[0].values[1].first.get_name(), "q");
}

TEST(LinearSystem, ExtraEquationMustAgree) {
	EXPECT_EQ(solutionsOf({equation(x + y, 3), equation(x - y, 1),
		equation(2 * x + y, 5)}).size(), 1u);
	EXPECT_TRUE(std::holds_alternative<Contradiction>(solveSystem(
		{equation(x + y, 3), equation(x - y, 1), equation(2 * x + y, 6)})));
}

TEST(LinearSystem, IdentityNeedsEveryEquation) {
	EXPECT_TRUE(std::holds_alternative<Identity>(
		solveSystem({equation(x, x), equation(y, y)})));
	EXPECT_EQ(solutionsOf({equation(x, x), equation(y, 1)}).size(), 1u);
}

TEST(LinearSystem, HonoursDomainRestrictions) {
	EXPECT_TRUE(std::holds_alternative<Contradiction>(
		solveSystem({equation(1, 1, {nonzero(x)}), equation(x, 0)})));
	EXPECT_EQ(solutionsOf(
		{equation(1, 1, {nonzero(x)}), equation(x, 2)}).size(), 1u);
}

TEST(UnsolvedSystem, KeepsOneRelationPerEquation) {
	const auto result = solveSystem(
		{equation(x + y, 3), equation(GiNaC::factorial(x) + y, 5)});
	EXPECT_EQ(std::get<SystemRelations>(result).relations.size(), 2u);
}

TEST(PrintSystem, OneSolutionHasNoParentheses) {
	EXPECT_EQ(printed(SystemSolutionSet{{{{{sym("x"), 2}, {sym("y"), 1}}, {}, {}}}}),
		"x = 2, y = 1");
}

TEST(PrintSystem, IdentityAndContradiction) {
	EXPECT_EQ(printed(Identity{}), "0=0");
	EXPECT_EQ(printed(Contradiction{0, 1}), "0=1");
}

TEST(PrintSystem, RelationsShareOneLine) {
	EXPECT_EQ(printed(SystemRelations{{{x + y, 3}, {x, y}}}), "x+y=3, x=y");
}

} // namespace
