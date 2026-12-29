#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y"), z = var("z");

// Compares every Solution, in order, with the expected (x, y) pairs.
void expectPairs(const std::vector<SystemEquation> & equations,
                 const std::vector<std::pair<GiNaC::ex, GiNaC::ex>> & expected) {
	const auto solutions = solutionsOf(equations);
	ASSERT_EQ(solutions.size(), expected.size());
	for (std::size_t i = 0; i < expected.size(); ++i) {
		EXPECT_TRUE(sameValue(valueOf(solutions[i], "x"), expected[i].first));
		EXPECT_TRUE(sameValue(valueOf(solutions[i], "y"), expected[i].second));
	}
}

TEST(PolynomialSystem, CircleAndLine) {
	expectPairs({equation(x * x + y * y, 25), equation(x + y, 7)},
		{{3, 4}, {4, 3}});
}

TEST(PolynomialSystem, OrdersSolutionsByEachVariableInTurn) {
	expectPairs({equation(x * x + y * y, 5), equation(x * x - y * y, 3)},
		{{-2, -1}, {-2, 1}, {2, -1}, {2, 1}});
}

TEST(PolynomialSystem, KeepsExactRadicals) {
	const GiNaC::ex root = GiNaC::sqrt(GiNaC::ex(2));
	expectPairs({equation(x * x + y * y, 4), equation(x, y)},
		{{-root, -root}, {root, root}});
}

TEST(PolynomialSystem, ListsARepeatedSolutionOnce) {
	expectPairs({equation(y, x * x), equation(y, 2 * x - 1)}, {{1, 1}});
}

TEST(PolynomialSystem, ThreeVariables) {
	const auto solutions = solutionsOf(
		{equation(x + y + z, 6), equation(x, 1), equation(y * z, 6)});
	ASSERT_EQ(solutions.size(), 2u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "z"), 3));
	EXPECT_TRUE(sameValue(valueOf(solutions[1], "z"), 2));
}

TEST(PolynomialSystem, WithoutRealSolutionsIsAContradiction) {
	EXPECT_TRUE(std::holds_alternative<Contradiction>(solveSystem(
		{equation(x * x + y * y, 1), equation(x + y, 5)})));
}

TEST(PolynomialSystem, WithoutAnExactMethodStaysUnsolved) {
	EXPECT_TRUE(std::holds_alternative<SystemRelations>(solveSystem(
		{equation(GiNaC::pow(x, 5) - x, 1), equation(y, x + 1)})));
}

TEST(PrintSystem, SeveralSolutionsAreParenthesized) {
	EXPECT_EQ(printed(SystemSolutionSet{{
			{{{sym("x"), 3}, {sym("y"), 4}}, {}, {}},
			{{{sym("x"), 4}, {sym("y"), 3}}, {}, {}}}}),
		"(x = 3, y = 4) or (x = 4, y = 3)");
}

} // namespace
