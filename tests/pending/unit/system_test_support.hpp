#ifndef SYSTEM_TEST_SUPPORT_HPP_
#define SYSTEM_TEST_SUPPORT_HPP_

#include <gtest/gtest.h>

#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "solver/system.hpp"

inline GiNaC::ex var(const std::string & name) {
	return internedSymbol(name);
}

inline GiNaC::symbol sym(const std::string & name) {
	return GiNaC::ex_to<GiNaC::symbol>(internedSymbol(name));
}

inline SystemEquation equation(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
                               std::vector<DomainRestriction> restrictions = {}) {
	return {lhs, rhs, std::move(restrictions)};
}

inline DomainRestriction nonzero(const GiNaC::ex & expression) {
	return {DomainRestriction::Kind::Nonzero, expression};
}

// Solves and returns the Solutions. Any other kind of result throws, which
// GoogleTest reports as a failure of the calling test.
inline std::vector<SystemSolution> solutionsOf(
		const std::vector<SystemEquation> & equations) {
	return std::get<SystemSolutionSet>(solveSystem(equations)).solutions;
}

// The value a Solution gives to a Determined variable.
inline GiNaC::ex valueOf(const SystemSolution & solution,
                         const std::string & name) {
	for (const auto & entry : solution.values)
		if (entry.first.is_equal(sym(name)))
			return entry.second;
	throw std::runtime_error(name + " is not a Determined variable");
}

// The restriction a Solution places on an Undetermined variable.
inline SolutionSet restrictionOn(const SystemSolution & solution,
                                 const std::string & name) {
	for (const SolutionSet & restriction : solution.restrictions)
		if (restriction.variable.is_equal(sym(name)))
			return restriction;
	throw std::runtime_error(name + " is not restricted");
}

inline testing::AssertionResult sameValue(const GiNaC::ex & actual,
                                          const GiNaC::ex & expected) {
	if ((actual - expected).normal().expand().is_zero())
		return testing::AssertionSuccess();
	std::ostringstream message;
	message << "got " << actual << ", expected " << expected;
	return testing::AssertionFailure() << message.str();
}

inline std::string printed(const SystemResult & result) {
	std::ostringstream out;
	printSystemResult(out, result);
	return out.str();
}

#endif
