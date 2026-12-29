#include "system_test_support.hpp"

namespace {

const GiNaC::ex x = var("x"), y = var("y");
const GiNaC::ex powerOfTwo = GiNaC::pow(GiNaC::ex(2), x);

TEST(Substitution, WorksFromEitherVariable) {
	for (const SystemEquation & known : {equation(x, 3), equation(y, 8)}) {
		const auto solutions = solutionsOf({equation(y, powerOfTwo), known});
		ASSERT_EQ(solutions.size(), 1u);
		EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), 3));
		EXPECT_TRUE(sameValue(valueOf(solutions[0], "y"), 8));
	}
}

TEST(Substitution, KeepsEveryBranch) {
	const auto solutions = solutionsOf(
		{equation(GiNaC::abs(x), 2), equation(y, x * x)});
	ASSERT_EQ(solutions.size(), 2u);
	EXPECT_TRUE(sameValue(valueOf(solutions[0], "x"), -2));
	EXPECT_TRUE(sameValue(valueOf(solutions[1], "x"), 2));
}

TEST(Substitution, RejectsExtraneousRoots) {
	EXPECT_TRUE(std::holds_alternative<Contradiction>(solveSystem(
		{equation(GiNaC::sqrt(x), y), equation(y, -1)})));
}

TEST(Substitution, StaysUnsolvedWhenCompletenessIsUnknown) {
	EXPECT_TRUE(std::holds_alternative<SystemRelations>(solveSystem(
		{equation(y, powerOfTwo), equation(x + y, 3)})));
}

} // namespace
