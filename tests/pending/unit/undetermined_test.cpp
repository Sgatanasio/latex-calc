#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y"), z = var("z");

TEST(UndeterminedVariable, ExpressesTheOthers) {
	const auto solutions = solutionsOf({equation(x + y + z, 6), equation(x - y, 0)});
	ASSERT_EQ(solutions.size(), 1u);
	ASSERT_EQ(solutions[0].values.size(), 2u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 3 - z / 2));
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), 3 - z / 2));
	EXPECT_TRUE(solutions[0].restrictions.empty());
}

TEST(UndeterminedVariable, IsTheAlphabeticallyLast) {
	for (const auto & equations : std::vector<std::vector<SystemEquation>>{
			{equation(x + y, 3)}, {equation(y, 3 - x)}}) {
		const auto solutions = solutionsOf(equations);
		ASSERT_EQ(solutions.size(), 1u);
		ASSERT_EQ(solutions[0].values.size(), 1u);
		EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 3 - y));
	}
}

TEST(UndeterminedVariable, RedundantEquationsAddNothing) {
	const auto solutions = solutionsOf(
		{equation(x + y, 3), equation(2 * x + 2 * y, 6)});
	ASSERT_EQ(solutions.size(), 1u);
	EXPECT_EQ(solutions[0].values.size(), 1u);
}

TEST(PrintSystem, ValuesInTermsOfUndeterminedVariables) {
	const auto value = [](const GiNaC::ex & v) {
		return printed(SystemSolutionSet{{{{{sym("x"), v}}, {}, {}}}});
	};
	EXPECT_EQ(value(3 - z / 2), "x = 3-z/2");
	EXPECT_EQ(value(2 * y), "x = 2y");
	EXPECT_EQ(value(-z - y), "x = -y-z");
	EXPECT_EQ(value(1 + 3 * z - 2 * y), "x = 1-2y+3z");
}

} // namespace
