#include "solver.hpp"

#include "ast/tree.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace {

std::vector<GiNaC::ex> additiveTerms(const GiNaC::ex & expr) {
	std::vector<GiNaC::ex> terms;
	if (GiNaC::is_a<GiNaC::add>(expr)) {
		terms.reserve(expr.nops());
		for (std::size_t i = 0; i < expr.nops(); ++i)
			terms.push_back(expr.op(i));
	} else if (!expr.is_zero()) {
		terms.push_back(expr);
	}
	return terms;
}

GiNaC::ex sumTerms(const std::vector<GiNaC::ex> & terms) {
	GiNaC::ex sum(0);
	for (const GiNaC::ex & term : terms)
		sum += term;
	return sum.eval();
}

std::vector<GiNaC::ex> filterUncancelled(const std::vector<GiNaC::ex> & terms,
                                         const std::vector<bool> & cancelled) {
	std::vector<GiNaC::ex> remaining;
	for (std::size_t i = 0; i < terms.size(); ++i) {
		if (!cancelled[i])
			remaining.push_back(terms[i]);
	}
	return remaining;
}

void cancelCommonAdditiveTerms(GiNaC::ex & lhs, GiNaC::ex & rhs) {
	const std::vector<GiNaC::ex> lhsTerms = additiveTerms(lhs);
	const std::vector<GiNaC::ex> rhsTerms = additiveTerms(rhs);
	std::vector<bool> lhsCancelled(lhsTerms.size(), false);
	std::vector<bool> rhsCancelled(rhsTerms.size(), false);

	for (std::size_t i = 0; i < lhsTerms.size(); ++i) {
		for (std::size_t j = 0; j < rhsTerms.size(); ++j) {
			if (!rhsCancelled[j] && lhsTerms[i].is_equal(rhsTerms[j])) {
				lhsCancelled[i] = true;
				rhsCancelled[j] = true;
				break;
			}
		}
	}

	lhs = sumTerms(filterUncancelled(lhsTerms, lhsCancelled));
	rhs = sumTerms(filterUncancelled(rhsTerms, rhsCancelled));
}

void collectSymbols(const GiNaC::ex & expr, std::vector<GiNaC::symbol> & out) {
	if (GiNaC::is_a<GiNaC::symbol>(expr)) {
		const GiNaC::symbol & sym = GiNaC::ex_to<GiNaC::symbol>(expr);
		for (const GiNaC::symbol & existing : out) {
			if (existing.is_equal(sym))
				return;
		}
		out.push_back(sym);
		return;
	}
	for (std::size_t i = 0; i < expr.nops(); ++i)
		collectSymbols(expr.op(i), out);
}

std::vector<GiNaC::symbol> collectFreeVariables(const GiNaC::ex & lhs,
                                                const GiNaC::ex & rhs) {
	std::vector<GiNaC::symbol> vars;
	collectSymbols(lhs, vars);
	collectSymbols(rhs, vars);
	return vars;
}

bool rationalNumeric(const GiNaC::ex & value, GiNaC::numeric & out) {
	if (!GiNaC::is_a<GiNaC::numeric>(value))
		return false;
	const GiNaC::numeric & number = GiNaC::ex_to<GiNaC::numeric>(value);
	if (!number.is_rational())
		return false;
	out = number;
	return true;
}

// Extracts the numeric coefficient of a single expanded term by setting every
// free variable to one. Returns false when the coefficient is not rational.
bool numericCoefficient(const GiNaC::ex & term,
                        const GiNaC::lst & variables,
                        const GiNaC::lst & ones,
                        GiNaC::numeric & coefficient) {
	GiNaC::ex value = term.subs(variables, ones).eval();
	return rationalNumeric(value, coefficient);
}

// True when monomial a is the leading monomial under graded lexicographic order
// (higher total degree first, then larger exponent of the earlier variable).
bool monomialPrecedes(const std::vector<int> & a,
                      const std::vector<int> & b) {
	int aTotal = 0;
	int bTotal = 0;
	for (std::size_t i = 0; i < a.size(); ++i) {
		aTotal += a[i];
		bTotal += b[i];
	}
	if (aTotal != bTotal)
		return aTotal > bTotal;
	for (std::size_t i = 0; i < a.size(); ++i) {
		if (a[i] != b[i])
			return a[i] > b[i];
	}
	return false;
}

// True when the leading monomial of the polynomial has a negative numeric
// coefficient. The leading monomial uses graded lexicographic order, with the
// variables supplied in alphabetical order.
bool leadingCoefficientIsNegative(const GiNaC::ex & polynomial,
                                  const GiNaC::lst & variables,
                                  const GiNaC::lst & ones) {
	const std::vector<GiNaC::ex> terms = additiveTerms(polynomial);
	const GiNaC::ex * leading = nullptr;
	std::vector<int> leadingExponents;

	for (const GiNaC::ex & term : terms) {
		GiNaC::numeric coefficient;
		if (!numericCoefficient(term, variables, ones, coefficient))
			return false;
		if (GiNaC::is_a<GiNaC::numeric>(term))
			continue;

		std::vector<int> exponents;
		exponents.reserve(variables.nops());
		for (std::size_t i = 0; i < variables.nops(); ++i)
			exponents.push_back(term.degree(variables.op(i)));

		if (leading == nullptr
		    || monomialPrecedes(exponents, leadingExponents)) {
			leading = &term;
			leadingExponents = exponents;
		}
	}

	if (leading == nullptr)
		return false;

	GiNaC::numeric coefficient;
	if (!numericCoefficient(*leading, variables, ones, coefficient))
		return false;
	return coefficient.is_negative();
}

// Canonicalizes a multi-variable relation: expands the difference of the two
// sides, divides out the numeric content of the coefficients, clears numeric
// denominators, flips a negative leading coefficient, and splits the terms into
// a canonical two-sided form. Symbolic factors are never cancelled.
bool canonicalizeRelation(const GiNaC::ex & difference,
                          const GiNaC::lst & variables,
                          GiNaC::ex & lhs,
                          GiNaC::ex & rhs) {
	GiNaC::ex polynomial = GiNaC::expand(difference);
	if (!polynomial.is_polynomial(variables))
		return false;

	GiNaC::numeric denominator;
	if (!rationalNumeric(polynomial.denom(), denominator)
	    || denominator.is_negative())
		return false;

	polynomial = GiNaC::expand(polynomial.numer());
	const GiNaC::numeric content = polynomial.integer_content();
	if (content.is_zero())
		return false;
	if (!content.is_equal(1))
		polynomial = GiNaC::expand(polynomial / content);

	GiNaC::lst ones;
	for (std::size_t i = 0; i < variables.nops(); ++i)
		ones.append(1);

	if (leadingCoefficientIsNegative(polynomial, variables, ones))
		polynomial = -polynomial;

	GiNaC::ex canonicalLhs(0);
	GiNaC::ex canonicalRhs(0);
	for (const GiNaC::ex & term : additiveTerms(polynomial)) {
		GiNaC::numeric coefficient;
		if (!numericCoefficient(term, variables, ones, coefficient))
			return false;
		if (coefficient.is_negative())
			canonicalRhs += -term;
		else
			canonicalLhs += term;
	}

	lhs = canonicalLhs.eval();
	rhs = canonicalRhs.eval();
	return true;
}

EquationResult solveUnivariate(const GiNaC::ex & lhs,
                             const GiNaC::ex & rhs,
                             const GiNaC::symbol & /*variable*/) {
	return Relation{lhs, rhs};
}

void printSides(std::ostream & out, const GiNaC::ex & lhs, const GiNaC::ex & rhs) {
	printExpression(out, lhs);
	out << '=';
	printExpression(out, rhs);
}

} // namespace

EquationResult solveEquation(const GiNaC::ex & rawLhs, const GiNaC::ex & rawRhs) {
	GiNaC::ex lhs = rawLhs.eval();
	GiNaC::ex rhs = rawRhs.eval();
	cancelCommonAdditiveTerms(lhs, rhs);

	const std::vector<GiNaC::symbol> freeVars = collectFreeVariables(lhs, rhs);
	if (freeVars.empty()) {
		if ((lhs - rhs).is_zero())
			return Identity{};
		return Contradiction{lhs, rhs};
	}
	if (freeVars.size() == 1)
		return solveUnivariate(lhs, rhs, freeVars[0]);

	// Canonical monomial order is graded lexicographic with variables sorted by
	// name, so it does not depend on the order symbols were encountered in.
	std::vector<GiNaC::symbol> orderedVars = freeVars;
	std::sort(orderedVars.begin(), orderedVars.end(),
		[](const GiNaC::symbol & a, const GiNaC::symbol & b) {
			return a.get_name() < b.get_name();
		});

	GiNaC::lst variables;
	for (const GiNaC::symbol & variable : orderedVars)
		variables.append(variable);

	GiNaC::ex canonicalLhs;
	GiNaC::ex canonicalRhs;
	if (canonicalizeRelation(lhs - rhs, variables, canonicalLhs, canonicalRhs))
		return Relation{canonicalLhs, canonicalRhs};
	return Relation{lhs, rhs};
}

void printEquationResult(std::ostream & out, const EquationResult & result) {
	if (std::holds_alternative<Identity>(result)) {
		out << "0=0";
		return;
	}
	if (const auto * contradiction = std::get_if<Contradiction>(&result)) {
		printSides(out, contradiction->lhs, contradiction->rhs);
		return;
	}
	if (const auto * relation = std::get_if<Relation>(&result)) {
		printSides(out, relation->lhs, relation->rhs);
		return;
	}
	if (const auto * solutionSet = std::get_if<SolutionSet>(&result)) {
		for (std::size_t i = 0; i < solutionSet->solutions.size(); ++i) {
			if (i > 0)
				out << ", ";
			printSides(out, solutionSet->variable, solutionSet->solutions[i]);
		}
	}
}
