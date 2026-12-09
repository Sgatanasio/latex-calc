#include "solver.hpp"

#include "ast/tree.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace {

// Appends `value` to `out` unless an equivalent element is already present.
// `equal` decides equivalence; returns true when the value was added.
template <typename T, typename Equal>
bool pushUnique(std::vector<T> & out, const T & value, Equal equal) {
	for (const T & existing : out) {
		if (equal(existing, value))
			return false;
	}
	out.push_back(value);
	return true;
}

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

bool hasDomainCondition(const GiNaC::ex & expression);

void cancelCommonAdditiveTerms(GiNaC::ex & lhs, GiNaC::ex & rhs) {
	const std::vector<GiNaC::ex> lhsTerms = additiveTerms(lhs);
	const std::vector<GiNaC::ex> rhsTerms = additiveTerms(rhs);
	std::vector<bool> lhsCancelled(lhsTerms.size(), false);
	std::vector<bool> rhsCancelled(rhsTerms.size(), false);

	for (std::size_t i = 0; i < lhsTerms.size(); ++i) {
		// A term that constrains the Domain must stay visible to the Domain
		// analysis, even when it appears on both sides.
		if (hasDomainCondition(lhsTerms[i]))
			continue;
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
		pushUnique(out, sym, [](const GiNaC::symbol & a,
		                        const GiNaC::symbol & b) {
			return a.is_equal(b);
		});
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

// A polynomial in one variable with exact rational coefficients, indexed by
// the power of that variable.
struct Polynomial {
	int degree = 0;
	std::vector<GiNaC::ex> coefficients;
};

bool extractPolynomial(const GiNaC::ex & expression,
                       const GiNaC::symbol & variable,
                       Polynomial & polynomial) {
	if (!expression.is_polynomial(variable))
		return false;

	polynomial.degree = expression.degree(variable);
	if (polynomial.degree < 0)
		return false;
	polynomial.coefficients.assign(
		static_cast<std::size_t>(polynomial.degree) + 1, GiNaC::ex(0));

	for (int i = 0; i <= polynomial.degree; ++i) {
		const GiNaC::ex coefficient = expression.coeff(variable, i);
		if (!GiNaC::is_a<GiNaC::numeric>(coefficient))
			return false;
		if (!GiNaC::ex_to<GiNaC::numeric>(coefficient).is_rational())
			return false;
		polynomial.coefficients[static_cast<std::size_t>(i)] = coefficient;
	}
	return true;
}

// Builds the exact real `degree`-th root of a rational. Returns false when no
// real root exists, which happens for an even degree and a negative radicand.
bool realNthRoot(const GiNaC::numeric & radicand, int degree,
                 GiNaC::ex & root) {
	if (radicand.is_zero()) {
		root = GiNaC::ex(0);
		return true;
	}

	const bool negative = radicand.is_negative();
	if (negative && degree % 2 == 0)
		return false;

	const GiNaC::numeric magnitude = negative ? -radicand : radicand;
	GiNaC::ex magnitudeRoot;
	if (degree == 1) {
		magnitudeRoot = GiNaC::ex(magnitude);
	} else {
		// Use the two-expression overload so GiNaC keeps an inexact radical
		// symbolic (2^(1/3)) instead of approximating it as a double.
		magnitudeRoot = GiNaC::pow(GiNaC::ex(magnitude),
		                           GiNaC::ex(GiNaC::numeric(1, degree)));
	}

	root = negative ? -magnitudeRoot : magnitudeRoot;
	return true;
}

// Handles a*x^n + b = 0, where n is the polynomial degree. Returns true when
// the polynomial has this shape, even if it has no real root.
bool solvePurePower(const Polynomial & polynomial,
                    std::vector<GiNaC::ex> & roots) {
	std::vector<int> nonZero;
	for (int i = 0; i <= polynomial.degree; ++i) {
		if (!polynomial.coefficients[static_cast<std::size_t>(i)].is_zero())
			nonZero.push_back(i);
	}

	const bool constantPlusPower = nonZero.size() == 2 && nonZero[0] == 0
		&& nonZero[1] == polynomial.degree;
	const bool powerOnly = nonZero.size() == 1
		&& nonZero[0] == polynomial.degree && polynomial.degree >= 1;
	if (!constantPlusPower && !powerOnly)
		return false;

	const GiNaC::ex leading
		= polynomial.coefficients[static_cast<std::size_t>(polynomial.degree)];
	const GiNaC::ex constant = constantPlusPower
		? polynomial.coefficients[0]
		: GiNaC::ex(0);
	const GiNaC::ex target = (-constant / leading).eval();
	const GiNaC::numeric & value = GiNaC::ex_to<GiNaC::numeric>(target);

	GiNaC::ex root;
	if (!realNthRoot(value, polynomial.degree, root))
		return true;
	roots.push_back(root);
	if (polynomial.degree % 2 == 0 && !root.is_zero())
		roots.push_back(-root);
	return true;
}

bool solveQuadratic(const GiNaC::ex & a, const GiNaC::ex & b,
                    const GiNaC::ex & c, std::vector<GiNaC::ex> & roots) {
	const GiNaC::ex discriminant = b * b - 4 * a * c;
	const GiNaC::numeric & value
		= GiNaC::ex_to<GiNaC::numeric>(discriminant);
	if (value.is_negative())
		return true; // No real roots from this factor.

	const GiNaC::ex squareRoot = GiNaC::sqrt(GiNaC::ex(value));
	const GiNaC::ex denominator = 2 * a;
	roots.push_back((-b + squareRoot) / denominator);
	roots.push_back((-b - squareRoot) / denominator);
	return true;
}

// Factors the polynomial over the rationals and solves each irreducible
// linear or quadratic factor. Returns false when a residual factor has degree
// three or more, which is outside the exactly solvable subset.
bool solveByFactoring(const GiNaC::ex & polynomial,
                      const GiNaC::symbol & variable,
                      std::vector<GiNaC::ex> & roots) {
	const GiNaC::ex factored = GiNaC::factor(polynomial);

	std::vector<GiNaC::ex> factors;
	if (GiNaC::is_a<GiNaC::mul>(factored)) {
		for (std::size_t i = 0; i < factored.nops(); ++i)
			factors.push_back(factored.op(i));
	} else {
		factors.push_back(factored);
	}

	for (const GiNaC::ex & factor : factors) {
		GiNaC::ex base = factor;
		if (GiNaC::is_a<GiNaC::power>(base))
			base = base.op(0);
		if (GiNaC::is_a<GiNaC::numeric>(base))
			continue;

		Polynomial factorPolynomial;
		if (!extractPolynomial(base, variable, factorPolynomial))
			return false;
		if (factorPolynomial.degree == 0)
			continue;

		if (factorPolynomial.degree == 1) {
			roots.push_back((-factorPolynomial.coefficients[0]
			                 / factorPolynomial.coefficients[1]).eval());
		} else if (factorPolynomial.degree == 2) {
			if (!solveQuadratic(factorPolynomial.coefficients[2],
			                    factorPolynomial.coefficients[1],
			                    factorPolynomial.coefficients[0], roots))
				return false;
		} else {
			return false;
		}
	}
	return true;
}

// Numeric approximation of a value, used only for ordering and range checks.
// Returns NaN when the value has no real numeric approximation (a symbol or a
// complex expression), so callers must treat NaN as incomparable.
double approximateValue(const GiNaC::ex & value) {
	const GiNaC::ex evaluated = value.evalf();
	if (!GiNaC::is_a<GiNaC::numeric>(evaluated))
		return std::nan("");
	const GiNaC::numeric & number
		= GiNaC::ex_to<GiNaC::numeric>(evaluated);
	if (!number.is_real())
		return std::nan("");
	return number.to_double();
}

// Total-order key for sorting: an incomparable value sorts as zero, which
// keeps the comparator a strict weak ordering.
double orderingKey(const GiNaC::ex & value) {
	const double approximate = approximateValue(value);
	return std::isnan(approximate) ? 0 : approximate;
}

void sortAndDeduplicate(std::vector<GiNaC::ex> & roots) {
	std::vector<GiNaC::ex> unique;
	for (const GiNaC::ex & root : roots) {
		pushUnique(unique, root, [](const GiNaC::ex & a,
		                            const GiNaC::ex & b) {
			return a.is_equal(b);
		});
	}

	std::stable_sort(unique.begin(), unique.end(),
		[](const GiNaC::ex & a, const GiNaC::ex & b) {
			return orderingKey(a) < orderingKey(b);
		});
	roots.swap(unique);
}

// ---------------------------------------------------------------------------
// Interval sets
//
// An Interval is one continuous range. A list of intervals is kept in
// canonical form: empty ranges dropped, sorted by their lower end, overlapping
// or touching ranges merged, and isolated points absorbed into any range that
// contains them.
// ---------------------------------------------------------------------------

Interval pointInterval(const GiNaC::ex & point) {
	Interval interval;
	interval.hasLower = true;
	interval.lower = point;
	interval.lowerClosed = true;
	interval.hasUpper = true;
	interval.upper = point;
	interval.upperClosed = true;
	return interval;
}

Interval allRealsInterval() {
	return Interval{};
}

bool isAllReals(const Interval & interval) {
	return !interval.hasLower && !interval.hasUpper;
}

bool isPointInterval(const Interval & interval) {
	return interval.hasLower && interval.hasUpper && interval.lowerClosed
		&& interval.upperClosed && interval.lower.is_equal(interval.upper);
}

int compareIntervalValues(const GiNaC::ex & a, const GiNaC::ex & b) {
	if (a.is_equal(b))
		return 0;
	const double left = orderingKey(a);
	const double right = orderingKey(b);
	if (left < right)
		return -1;
	if (left > right)
		return 1;
	return 0;
}

bool intervalIsEmpty(const Interval & interval) {
	if (!interval.hasLower || !interval.hasUpper)
		return false;
	const int order = compareIntervalValues(interval.lower, interval.upper);
	if (order > 0)
		return true;
	if (order == 0)
		return !(interval.lowerClosed && interval.upperClosed);
	return false;
}

double intervalLowerKey(const Interval & interval) {
	if (!interval.hasLower)
		return -std::numeric_limits<double>::infinity();
	return orderingKey(interval.lower);
}

double intervalUpperKey(const Interval & interval) {
	if (!interval.hasUpper)
		return std::numeric_limits<double>::infinity();
	return orderingKey(interval.upper);
}

bool intervalPrecedes(const Interval & a, const Interval & b) {
	const double aLower = intervalLowerKey(a);
	const double bLower = intervalLowerKey(b);
	if (aLower != bLower)
		return aLower < bLower;
	const double aUpper = intervalUpperKey(a);
	const double bUpper = intervalUpperKey(b);
	if (aUpper != bUpper)
		return aUpper < bUpper;
	if (a.lowerClosed != b.lowerClosed)
		return a.lowerClosed;
	return a.upperClosed && !b.upperClosed;
}

// True when the two ordered ranges overlap or meet without leaving a gap.
bool intervalsTouch(const Interval & a, const Interval & b) {
	if (!a.hasUpper || !b.hasLower)
		return true;
	const int order = compareIntervalValues(a.upper, b.lower);
	if (order > 0)
		return true;
	if (order < 0)
		return false;
	return a.upperClosed || b.lowerClosed;
}

void normalizeIntervalList(std::vector<Interval> & intervals) {
	std::vector<Interval> cleaned;
	for (const Interval & interval : intervals) {
		if (!intervalIsEmpty(interval))
			cleaned.push_back(interval);
	}
	std::stable_sort(cleaned.begin(), cleaned.end(), intervalPrecedes);

	std::vector<Interval> merged;
	for (const Interval & interval : cleaned) {
		if (!merged.empty() && intervalsTouch(merged.back(), interval))
			merged.back() = merged.back().mergedWith(interval);
		else
			merged.push_back(interval);
	}
	intervals.swap(merged);
}

bool intervalContains(const Interval & interval, const GiNaC::ex & point) {
	if (interval.hasLower) {
		const int order = compareIntervalValues(point, interval.lower);
		if (order < 0 || (order == 0 && !interval.lowerClosed))
			return false;
	}
	if (interval.hasUpper) {
		const int order = compareIntervalValues(point, interval.upper);
		if (order > 0 || (order == 0 && !interval.upperClosed))
			return false;
	}
	return true;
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

// Stores value/step when it is rational and reports whether it is an integer.
// Used to compare two arithmetic families without floating point.
bool integerRatio(const GiNaC::ex & value, const GiNaC::ex & step,
                  GiNaC::numeric & ratio) {
	const GiNaC::ex quotient = (value / step).eval();
	if (!rationalNumeric(quotient, ratio))
		return false;
	return ratio.is_integer();
}

int greatestCommonDivisor(int a, int b) {
	a = a < 0 ? -a : a;
	b = b < 0 ? -b : b;
	while (b != 0) {
		const int remainder = a % b;
		a = b;
		b = remainder;
	}
	return a;
}

int leastCommonMultiple(int a, int b) {
	if (a == 0 || b == 0)
		return 0;
	return a / greatestCommonDivisor(a, b) * b;
}

bool isSquareRootFactor(const GiNaC::ex & factor,
                        const GiNaC::symbol & variable) {
	if (!GiNaC::is_a<GiNaC::power>(factor))
		return false;
	GiNaC::numeric exponent;
	if (!rationalNumeric(factor.op(1), exponent)
	    || !exponent.is_equal(GiNaC::numeric(1, 2)))
		return false;
	return factor.op(0).has(variable);
}

bool containsSquareRoot(const GiNaC::ex & expression,
                        const GiNaC::symbol & variable) {
	if (isSquareRootFactor(expression, variable))
		return true;
	for (std::size_t i = 0; i < expression.nops(); ++i) {
		if (containsSquareRoot(expression.op(i), variable))
			return true;
	}
	return false;
}

// Splits a term into its square-root factor and the remaining coefficient.
// Only terms with exactly one square-root factor are supported.
bool extractSquareRootTerm(const GiNaC::ex & term,
                           const GiNaC::symbol & variable,
                           GiNaC::ex & coefficient,
                           GiNaC::ex & radicand) {
	coefficient = GiNaC::ex(1);
	radicand = GiNaC::ex(0);

	std::vector<GiNaC::ex> factors;
	if (GiNaC::is_a<GiNaC::mul>(term)) {
		factors.reserve(term.nops());
		for (std::size_t i = 0; i < term.nops(); ++i)
			factors.push_back(term.op(i));
	} else {
		factors.push_back(term);
	}

	bool found = false;
	for (const GiNaC::ex & factor : factors) {
		if (isSquareRootFactor(factor, variable)) {
			if (found)
				return false;
			found = true;
			radicand = factor.op(0);
		} else {
			if (containsSquareRoot(factor, variable))
				return false;
			coefficient *= factor;
		}
	}
	return found;
}

// Approximate check used only to discard extraneous roots introduced by
// squaring. The printed roots themselves stay exact.
bool satisfiesOriginalEquation(const GiNaC::ex & difference,
                               const GiNaC::symbol & variable,
                               const GiNaC::ex & candidate) {
	const GiNaC::ex value = difference.subs(variable == candidate).evalf();
	if (!GiNaC::is_a<GiNaC::numeric>(value))
		return false;
	const GiNaC::numeric & number = GiNaC::ex_to<GiNaC::numeric>(value);
	if (!number.is_real())
		return false;
	return std::abs(number.to_double()) < 1e-8;
}

// Reads one term as c*x^e with rational c and e. Returns false when the term
// is not a rational monomial in the variable.
bool extractRationalMonomial(const GiNaC::ex & term,
                             const GiNaC::symbol & variable,
                             GiNaC::numeric & coefficient,
                             GiNaC::numeric & exponent) {
	coefficient = GiNaC::numeric(1);
	exponent = GiNaC::numeric(0);

	if (GiNaC::is_a<GiNaC::numeric>(term)) {
		coefficient = GiNaC::ex_to<GiNaC::numeric>(term);
		return true;
	}

	if (term.is_equal(variable)) {
		exponent = GiNaC::numeric(1);
		return true;
	}

	if (GiNaC::is_a<GiNaC::power>(term)) {
		if (!term.op(0).is_equal(variable))
			return false;
		return rationalNumeric(term.op(1), exponent);
	}

	if (!GiNaC::is_a<GiNaC::mul>(term))
		return false;

	for (std::size_t i = 0; i < term.nops(); ++i) {
		const GiNaC::ex & factor = term.op(i);
		if (GiNaC::is_a<GiNaC::numeric>(factor)) {
			coefficient *= GiNaC::ex_to<GiNaC::numeric>(factor);
		} else if (factor.is_equal(variable)) {
			exponent += GiNaC::numeric(1);
		} else if (GiNaC::is_a<GiNaC::power>(factor)
		           && factor.op(0).is_equal(variable)) {
			GiNaC::numeric power;
			if (!rationalNumeric(factor.op(1), power))
				return false;
			exponent += power;
		} else {
			return false;
		}
	}
	return true;
}

// Solves equations that are polynomial in x^(1/q), where q is the common
// denominator of the rational exponents. The substitution u = x^(1/q) turns
// the equation into a polynomial in u; only real candidates are mapped back.
bool solveByRationalSubstitution(const GiNaC::ex & lhs,
                                 const GiNaC::ex & rhs,
                                 const GiNaC::symbol & variable,
                                 std::vector<GiNaC::ex> & roots) {
	struct Monomial {
		GiNaC::numeric coefficient;
		int numerator;
		int denominator;
	};

	const GiNaC::ex difference = GiNaC::expand(lhs - rhs);
	std::vector<Monomial> monomials;
	int commonDenominator = 1;

	for (const GiNaC::ex & term : additiveTerms(difference)) {
		GiNaC::numeric coefficient;
		GiNaC::numeric exponent;
		if (!extractRationalMonomial(term, variable, coefficient, exponent))
			return false;
		if (!coefficient.is_rational() || !exponent.is_rational())
			return false;

		const int numerator = exponent.numer().to_int();
		const int denominator = exponent.denom().to_int();
		if (denominator <= 0)
			return false;
		commonDenominator = leastCommonMultiple(commonDenominator, denominator);
		monomials.push_back({coefficient, numerator, denominator});
	}

	// q == 1 means the ordinary polynomial path should have handled it.
	if (commonDenominator <= 1 || commonDenominator > 64)
		return false;

	const GiNaC::symbol substitution("radical_substitution");
	GiNaC::ex polynomial(0);
	for (const Monomial & monomial : monomials) {
		const int power = monomial.numerator
			* (commonDenominator / monomial.denominator);
		if (power < 0)
			return false;
		polynomial += GiNaC::ex(monomial.coefficient)
			* GiNaC::pow(substitution, power);
	}
	polynomial = polynomial.expand();
	if (polynomial.is_zero())
		return false;

	Polynomial info;
	if (!extractPolynomial(polynomial, substitution, info))
		return false;
	if (info.degree == 0) {
		roots.clear();
		return true;
	}

	std::vector<GiNaC::ex> substitutedRoots;
	if (!solvePurePower(info, substitutedRoots)
	    && !solveByFactoring(polynomial, substitution, substitutedRoots))
		return false;

	for (const GiNaC::ex & candidate : substitutedRoots) {
		// For an even q, x^(1/q) is the principal (non-negative) root, so a
		// negative u does not correspond to the value that was substituted.
		if (commonDenominator % 2 == 0 && approximateValue(candidate) < 0)
			continue;
		roots.push_back(
			GiNaC::expand(GiNaC::pow(candidate, commonDenominator)));
	}
	return true;
}

// Solves equations with exactly one square-root term by isolating it,
// squaring both sides, and discarding roots that do not satisfy the original
// equation.
bool solveBySingleRadical(const GiNaC::ex & lhs,
                          const GiNaC::ex & rhs,
                          const GiNaC::symbol & variable,
                          std::vector<GiNaC::ex> & roots) {
	const GiNaC::ex difference = GiNaC::expand(lhs - rhs);

	bool foundRadical = false;
	GiNaC::ex radicalCoefficient(1);
	GiNaC::ex radicand(0);
	GiNaC::ex remainder(0);

	for (const GiNaC::ex & term : additiveTerms(difference)) {
		if (!containsSquareRoot(term, variable)) {
			remainder += term;
			continue;
		}

		GiNaC::ex coefficient;
		GiNaC::ex base;
		if (!extractSquareRootTerm(term, variable, coefficient, base))
			return false;
		if (foundRadical)
			return false;
		if (!base.is_polynomial(variable))
			return false;
		foundRadical = true;
		radicalCoefficient = coefficient;
		radicand = base;
	}

	if (!foundRadical)
		return false;

	// c*sqrt(S) + r = 0  =>  c^2*S - r^2 = 0.
	const GiNaC::ex squared = GiNaC::expand(
		radicand * radicalCoefficient * radicalCoefficient
		- remainder * remainder);
	if (squared.is_zero())
		return false;

	Polynomial info;
	if (!extractPolynomial(squared, variable, info))
		return false;
	if (info.degree == 0) {
		roots.clear();
		return true;
	}
	if (!solvePurePower(info, roots)
	    && !solveByFactoring(squared, variable, roots))
		return false;

	std::vector<GiNaC::ex> valid;
	for (const GiNaC::ex & candidate : roots) {
		if (satisfiesOriginalEquation(difference, variable, candidate))
			valid.push_back(candidate);
	}
	roots.swap(valid);
	return true;
}

// Reads a term as coefficient * base^exponent, where the base is a positive
// numeric constant other than one and the exponent contains the variable.
bool extractExponentialTerm(const GiNaC::ex & term,
                            const GiNaC::symbol & variable,
                            GiNaC::ex & coefficient,
                            GiNaC::numeric & base,
                            GiNaC::ex & exponent) {
	coefficient = GiNaC::ex(1);
	GiNaC::ex power;
	bool foundPower = false;

	if (GiNaC::is_a<GiNaC::power>(term)) {
		power = term;
		foundPower = true;
	} else if (GiNaC::is_a<GiNaC::mul>(term)) {
		for (std::size_t i = 0; i < term.nops(); ++i) {
			const GiNaC::ex & factor = term.op(i);
			if (factor.has(variable)) {
				if (foundPower || !GiNaC::is_a<GiNaC::power>(factor))
					return false;
				power = factor;
				foundPower = true;
			} else {
				if (!GiNaC::is_a<GiNaC::numeric>(factor))
					return false;
				coefficient *= factor;
			}
		}
	}

	if (!foundPower || !GiNaC::is_a<GiNaC::power>(power))
		return false;
	if (!power.op(1).has(variable))
		return false;
	if (!GiNaC::is_a<GiNaC::numeric>(power.op(0)))
		return false;

	const GiNaC::numeric candidate
		= GiNaC::ex_to<GiNaC::numeric>(power.op(0));
	if (!candidate.is_rational() || !candidate.is_positive()
	    || candidate.is_equal(GiNaC::numeric(1)))
		return false;

	base = candidate;
	exponent = power.op(1);
	return true;
}

// Finds the exact integer n with base^n == value for positive rational values
// and a base other than one. Searching by repeated exact multiplication keeps
// the result an integer without any floating-point approximation.
bool integerPowerExponent(const GiNaC::numeric & base,
                          const GiNaC::numeric & value,
                          int & exponent) {
	if (!base.is_rational() || !value.is_rational()
	    || !base.is_positive() || !value.is_positive())
		return false;

	const GiNaC::numeric one(1);
	if (value.is_equal(one)) {
		exponent = 0;
		return true;
	}

	const bool forward
		= (base.compare(one) > 0) == (value.compare(one) > 0);
	const GiNaC::numeric step
		= base.compare(one) > 0 ? base : one / base;
	const GiNaC::numeric target
		= value.compare(one) > 0 ? value : one / value;

	GiNaC::numeric current(one);
	const int limit = 10000;
	for (int magnitude = 1; magnitude <= limit; ++magnitude) {
		current = current * step;
		if (current.is_equal(target)) {
			exponent = forward ? magnitude : -magnitude;
			return true;
		}
		if (current.compare(target) > 0)
			return false;
	}
	return false;
}

// Solves a^x = c and a^(linear in x) = c for a positive numeric base other
// than one. A non-positive c has no real solution, and a non-linear exponent
// is left to the caller as an unsolved relation.
bool solveConstantBaseExponential(const GiNaC::ex & lhs,
                                  const GiNaC::ex & rhs,
                                  const GiNaC::symbol & variable,
                                  std::vector<GiNaC::ex> & roots) {
	const GiNaC::ex difference = GiNaC::expand(lhs - rhs);

	bool foundExponential = false;
	GiNaC::ex coefficient(1);
	GiNaC::numeric base;
	GiNaC::ex exponent;
	GiNaC::ex constant(0);

	for (const GiNaC::ex & term : additiveTerms(difference)) {
		if (!term.has(variable)) {
			if (!GiNaC::is_a<GiNaC::numeric>(term))
				return false;
			constant += term;
			continue;
		}

		GiNaC::ex termCoefficient;
		GiNaC::numeric termBase;
		GiNaC::ex termExponent;
		if (!extractExponentialTerm(term, variable, termCoefficient,
		                            termBase, termExponent))
			return false;
		if (foundExponential)
			return false;

		foundExponential = true;
		coefficient = termCoefficient;
		base = termBase;
		exponent = termExponent;
	}

	if (!foundExponential)
		return false;

	Polynomial exponentPolynomial;
	if (!extractPolynomial(exponent, variable, exponentPolynomial)
	    || exponentPolynomial.degree != 1)
		return false;

	const GiNaC::ex target = (-constant / coefficient).eval();
	GiNaC::numeric targetValue;
	if (!rationalNumeric(target, targetValue))
		return false;
	if (!targetValue.is_positive()) {
		roots.clear();
		return true;
	}

	GiNaC::ex logarithm;
	int integerExponent = 0;
	if (integerPowerExponent(base, targetValue, integerExponent))
		logarithm = GiNaC::ex(integerExponent);
	else
		logarithm = GiNaC::log(target) / GiNaC::log(GiNaC::ex(base));

	const GiNaC::ex root = ((logarithm - exponentPolynomial.coefficients[0])
	                        / exponentPolynomial.coefficients[1]).eval();
	roots.push_back(root);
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

// ---------------------------------------------------------------------------
// Function inversion
//
// A function equation is inverted one outer function at a time. Inverting a
// periodic function introduces a reserved integer parameter; an argument that
// is linear in the free variable then turns that parameter into a Solution
// family. Nested inversions that would need a constrained parameter are left
// unsolved and fall back to a Relation.
// ---------------------------------------------------------------------------

const GiNaC::symbol & parameterSymbol() {
	static const GiNaC::symbol parameter("__k");
	return parameter;
}

bool hasParameter(const GiNaC::ex & expression) {
	return expression.has(parameterSymbol());
}

bool withinRange(double value, double low, double high) {
	const double tolerance = 1e-10;
	return value >= low - tolerance && value <= high + tolerance;
}

enum class AtomKind {
	None,
	Abs,
	Exp,
	Floor,
	Ceil,
	Round,
	Log,
	Log10,
	Log2,
	Sqrt,
	Cbrt,
	Sin,
	Cos,
	Tan,
	Asin,
	Acos,
	Atan,
	Sinh,
	Cosh,
	Tanh,
	Asinh,
	Acosh,
	Atanh
};

struct Atom {
	AtomKind kind = AtomKind::None;
	GiNaC::ex argument;
	// For a square root written as a product of roots, each radicand keeps
	// its own domain restriction (all radicands must be non-negative).
	std::vector<GiNaC::ex> radicands;

	Atom() = default;
	Atom(AtomKind kind, const GiNaC::ex & argument)
		: kind(kind), argument(argument) {}
	Atom(AtomKind kind, const GiNaC::ex & argument,
	     const std::vector<GiNaC::ex> & radicands)
		: kind(kind), argument(argument), radicands(radicands) {}
};

bool namedFunction(const GiNaC::ex & expression, const std::string & name,
                   GiNaC::ex & argument) {
	if (!GiNaC::is_a<GiNaC::function>(expression))
		return false;
	const GiNaC::function & function
		= GiNaC::ex_to<GiNaC::function>(expression);
	if (function.get_name() != name || function.nops() != 1)
		return false;
	argument = function.op(0);
	return true;
}

// Matches log(argument)/log(base). The base logarithm must stay symbolic, so
// callers pass an exact expression such as GiNaC::ex(10).
bool namedLogarithm(const GiNaC::ex & expression, const GiNaC::ex & base,
                    GiNaC::ex & argument) {
	const GiNaC::ex scaled
		= (expression * GiNaC::log(base)).eval();
	return namedFunction(scaled, "log", argument);
}

bool squareRootFactor(const GiNaC::ex & factor, GiNaC::ex & radicand) {
	if (!GiNaC::is_a<GiNaC::power>(factor))
		return false;
	if (!factor.op(1).is_equal(GiNaC::numeric(1, 2)))
		return false;
	radicand = factor.op(0);
	return true;
}

// GiNaC rewrites sqrt(2*x) as sqrt(2)*sqrt(x). Reassemble such a product so
// the solver still sees one square-root atom.
bool detectSquareRootProduct(const GiNaC::ex & expression, Atom & atom) {
	if (!GiNaC::is_a<GiNaC::mul>(expression))
		return false;

	GiNaC::ex product(1);
	std::vector<GiNaC::ex> radicands;
	bool hasRoot = false;
	for (std::size_t i = 0; i < expression.nops(); ++i) {
		const GiNaC::ex & factor = expression.op(i);
		GiNaC::ex radicand;
		if (squareRootFactor(factor, radicand)) {
			hasRoot = true;
			radicands.push_back(radicand);
			product *= radicand;
			continue;
		}
		if (GiNaC::is_a<GiNaC::numeric>(factor)) {
			const GiNaC::numeric & number
				= GiNaC::ex_to<GiNaC::numeric>(factor);
			if (!number.is_real() || number.is_negative())
				return false;
			// c = sqrt(c^2), so a positive numeric factor moves inside.
			product *= factor * factor;
			continue;
		}
		return false;
	}
	if (!hasRoot)
		return false;

	atom = Atom{AtomKind::Sqrt, product.eval(), radicands};
	return true;
}

bool detectAtom(const GiNaC::ex & expression, Atom & atom) {
	GiNaC::ex argument;
	if (namedFunction(expression, "abs", argument)) {
		atom = Atom(AtomKind::Abs, argument);
		return true;
	}
	if (namedFunction(expression, "exp", argument)) {
		atom = Atom(AtomKind::Exp, argument);
		return true;
	}
	if (namedFunction(expression, "floor", argument)) {
		atom = Atom(AtomKind::Floor, argument);
		return true;
	}
	if (namedFunction(expression, "ceil", argument)) {
		atom = Atom(AtomKind::Ceil, argument);
		return true;
	}
	if (namedFunction(expression, "round", argument)) {
		atom = Atom(AtomKind::Round, argument);
		return true;
	}
	if (namedFunction(expression, "log", argument)) {
		atom = Atom(AtomKind::Log, argument);
		return true;
	}
	if (namedLogarithm(expression, GiNaC::ex(10), argument)) {
		atom = Atom(AtomKind::Log10, argument);
		return true;
	}
	if (namedLogarithm(expression, GiNaC::ex(2), argument)) {
		atom = Atom(AtomKind::Log2, argument);
		return true;
	}

	const struct {
		const char * name;
		AtomKind kind;
	} functions[] = {
		{"sin", AtomKind::Sin},     {"cos", AtomKind::Cos},
		{"tan", AtomKind::Tan},     {"asin", AtomKind::Asin},
		{"acos", AtomKind::Acos},   {"atan", AtomKind::Atan},
		{"sinh", AtomKind::Sinh},   {"cosh", AtomKind::Cosh},
		{"tanh", AtomKind::Tanh},   {"asinh", AtomKind::Asinh},
		{"acosh", AtomKind::Acosh}, {"atanh", AtomKind::Atanh}
	};
	for (const auto & entry : functions) {
		if (namedFunction(expression, entry.name, argument)) {
			atom = Atom(entry.kind, argument);
			return true;
		}
	}

	if (GiNaC::is_a<GiNaC::power>(expression)) {
		const GiNaC::ex & exponent = expression.op(1);
		if (exponent.is_equal(GiNaC::numeric(1, 2))) {
			atom = Atom{AtomKind::Sqrt, expression.op(0),
			            {expression.op(0)}};
			return true;
		}
		if (exponent.is_equal(GiNaC::numeric(1, 3))) {
			atom = Atom(AtomKind::Cbrt, expression.op(0));
			return true;
		}
	}

	return detectSquareRootProduct(expression, atom);
}

struct AtomCandidate {
	GiNaC::ex expression;
	Atom atom;
};

// Collects every function atom in the expression, innermost occurrences
// included, whose argument depends on the solved variable.
void collectAtomCandidates(const GiNaC::ex & expression,
                           const GiNaC::symbol & variable,
                           std::vector<AtomCandidate> & out) {
	Atom atom;
	if (detectAtom(expression, atom) && atom.kind != AtomKind::None
	    && atom.argument.has(variable)) {
		pushUnique(out, AtomCandidate{expression, atom},
		           [](const AtomCandidate & a, const AtomCandidate & b) {
			return a.expression.is_equal(b.expression);
		});
	}
	for (std::size_t i = 0; i < expression.nops(); ++i)
		collectAtomCandidates(expression.op(i), variable, out);
}

enum class InversionResult { Ok, Empty, Unsupported };

bool rangeRequired(AtomKind kind) {
	switch (kind) {
	case AtomKind::Abs:
	case AtomKind::Exp:
	case AtomKind::Sqrt:
	case AtomKind::Sin:
	case AtomKind::Cos:
	case AtomKind::Asin:
	case AtomKind::Acos:
	case AtomKind::Cosh:
	case AtomKind::Tanh:
	case AtomKind::Acosh:
		return true;
	default:
		return false;
	}
}

InversionResult invertAtom(const Atom & atom, const GiNaC::ex & constant,
                           std::vector<GiNaC::ex> & branches) {
	const GiNaC::ex k = parameterSymbol();
	const GiNaC::ex twoPi = 2 * GiNaC::Pi;

	if (rangeRequired(atom.kind) && hasParameter(constant))
		return InversionResult::Unsupported;

	const double value = approximateValue(constant);
	// A complex constant has no real solution. Constants carrying the
	// periodic parameter are handled by the range checks below.
	if (!hasParameter(constant) && std::isnan(value))
		return InversionResult::Empty;

	switch (atom.kind) {
	case AtomKind::Abs:
		// Absolute values are branched on sign by solveAbsoluteValue.
		return InversionResult::Unsupported;
	case AtomKind::Floor:
	case AtomKind::Ceil:
	case AtomKind::Round:
		// Step functions are solved as ranges by solveStepFunction.
		return InversionResult::Unsupported;
	case AtomKind::Exp:
		if (std::isnan(value) || value <= 0)
			return InversionResult::Empty;
		branches.push_back(GiNaC::log(constant));
		return InversionResult::Ok;
	case AtomKind::Log:
		branches.push_back(GiNaC::exp(constant));
		return InversionResult::Ok;
	case AtomKind::Log10:
		branches.push_back(
			GiNaC::pow(GiNaC::ex(10), constant));
		return InversionResult::Ok;
	case AtomKind::Log2:
		branches.push_back(GiNaC::pow(GiNaC::ex(2), constant));
		return InversionResult::Ok;
	case AtomKind::Sqrt:
		if (std::isnan(value) || value < 0)
			return InversionResult::Empty;
		branches.push_back(GiNaC::pow(constant, 2));
		return InversionResult::Ok;
	case AtomKind::Cbrt:
		branches.push_back(GiNaC::pow(constant, 3));
		return InversionResult::Ok;
	case AtomKind::Sin: {
		if (std::isnan(value) || !withinRange(value, -1, 1))
			return InversionResult::Empty;
		const GiNaC::ex principal = GiNaC::asin(constant);
		branches.push_back((principal + twoPi * k).eval());
		branches.push_back(
			(GiNaC::Pi - principal + twoPi * k).eval());
		return InversionResult::Ok;
	}
	case AtomKind::Cos: {
		if (std::isnan(value) || !withinRange(value, -1, 1))
			return InversionResult::Empty;
		const GiNaC::ex principal = GiNaC::acos(constant);
		branches.push_back((principal + twoPi * k).eval());
		branches.push_back((-principal + twoPi * k).eval());
		return InversionResult::Ok;
	}
	case AtomKind::Tan:
		branches.push_back(
			(GiNaC::atan(constant) + GiNaC::Pi * k).eval());
		return InversionResult::Ok;
	case AtomKind::Asin:
		if (std::isnan(value) || !withinRange(value, -1.5707963267948966,
		                                       1.5707963267948966))
			return InversionResult::Empty;
		branches.push_back(GiNaC::sin(constant));
		return InversionResult::Ok;
	case AtomKind::Acos:
		if (std::isnan(value)
		    || !withinRange(value, 0, 3.1415926535897932))
			return InversionResult::Empty;
		branches.push_back(GiNaC::cos(constant));
		return InversionResult::Ok;
	case AtomKind::Atan:
		branches.push_back(GiNaC::tan(constant));
		return InversionResult::Ok;
	case AtomKind::Sinh:
		branches.push_back(GiNaC::asinh(constant));
		return InversionResult::Ok;
	case AtomKind::Cosh:
		if (std::isnan(value) || value < 1)
			return InversionResult::Empty;
		branches.push_back(GiNaC::acosh(constant));
		branches.push_back(-GiNaC::acosh(constant));
		return InversionResult::Ok;
	case AtomKind::Tanh:
		if (std::isnan(value) || value >= 1 || value <= -1)
			return InversionResult::Empty;
		branches.push_back(GiNaC::atanh(constant));
		return InversionResult::Ok;
	case AtomKind::Asinh:
		branches.push_back(GiNaC::sinh(constant));
		return InversionResult::Ok;
	case AtomKind::Acosh:
		if (std::isnan(value) || value < 0)
			return InversionResult::Empty;
		branches.push_back(GiNaC::cosh(constant));
		return InversionResult::Ok;
	case AtomKind::Atanh:
		branches.push_back(GiNaC::tanh(constant));
		return InversionResult::Ok;
	case AtomKind::None:
		break;
	}
	return InversionResult::Unsupported;
}

enum class CoreStatus { Solved, Unsupported };

CoreStatus solveCore(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
                     const GiNaC::symbol & variable, SolutionSet & out);

bool filterSingleAtomDomain(SolutionSet & part, const Atom & atom,
                            const GiNaC::symbol & variable);

bool atomDomainHolds(const Atom & atom, const GiNaC::ex & solution,
                     const GiNaC::symbol & variable);

void appendSolutions(SolutionSet & target, const SolutionSet & source) {
	target.solutions.insert(target.solutions.end(),
	                        source.solutions.begin(),
	                        source.solutions.end());
	target.families.insert(target.families.end(),
	                       source.families.begin(),
	                       source.families.end());
	target.intervals.insert(target.intervals.end(),
	                        source.intervals.begin(),
	                        source.intervals.end());
	target.exclusions.insert(target.exclusions.end(),
	                         source.exclusions.begin(),
	                         source.exclusions.end());
}

// \e is exp(1), so GiNaC keeps \e^w as exp(1)^w. Rewriting it to exp(w) is
// exact and exposes the exponential atom to the solver.
GiNaC::ex rewriteExponentialBase(const GiNaC::ex & expression) {
	static const GiNaC::ex e = GiNaC::exp(GiNaC::ex(1));
	return expression.subs(
		GiNaC::pow(e, GiNaC::wild(0)) == GiNaC::exp(GiNaC::wild(0)));
}

// Splits a product equation A*B*...=0 into the union of its factors'
// solutions. Only a fully solvable product is accepted; otherwise nothing is
// appended so the caller can keep looking for another strategy.
CoreStatus solveByProduct(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
                          const GiNaC::symbol & variable, SolutionSet & out) {
	const GiNaC::ex difference = lhs - rhs;
	if (!GiNaC::is_a<GiNaC::mul>(difference))
		return CoreStatus::Unsupported;

	SolutionSet combined(variable);
	std::vector<AtomCandidate> atoms;
	bool foundFactor = false;
	for (std::size_t i = 0; i < difference.nops(); ++i) {
		const GiNaC::ex & factor = difference.op(i);
		// A numeric factor is never zero in a product that did not collapse
		// to zero, so it contributes no solution.
		if (GiNaC::is_a<GiNaC::numeric>(factor))
			continue;
		foundFactor = true;
		collectAtomCandidates(factor, variable, atoms);
		SolutionSet part(variable);
		if (solveCore(factor, GiNaC::ex(0), variable, part)
		    == CoreStatus::Unsupported)
			return CoreStatus::Unsupported;
		appendSolutions(combined, part);
	}

	if (!foundFactor)
		return CoreStatus::Unsupported;

	// A root of one factor is only a root of the product when every other
	// factor is defined there. Families are left untouched: deciding which
	// members survive a restricted domain needs exclusions, which the
	// SolutionSet does not model yet.
	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : combined.solutions) {
		bool inDomain = true;
		for (const AtomCandidate & atom : atoms) {
			if (!atomDomainHolds(atom.atom, solution, variable)) {
				inDomain = false;
				break;
			}
		}
		if (inDomain)
			kept.push_back(solution);
	}
	combined.solutions.swap(kept);

	appendSolutions(out, combined);
	return CoreStatus::Solved;
}

CoreStatus invertBranch(const Atom & atom, const GiNaC::ex & constant,
                        const GiNaC::symbol & variable, SolutionSet & out) {
	std::vector<GiNaC::ex> branches;
	const InversionResult result = invertAtom(atom, constant, branches);
	if (result == InversionResult::Empty)
		return CoreStatus::Solved;
	if (result == InversionResult::Unsupported)
		return CoreStatus::Unsupported;

	for (const GiNaC::ex & branch : branches) {
		SolutionSet part(variable);
		if (solveCore(atom.argument, branch, variable, part)
		    == CoreStatus::Unsupported)
			return CoreStatus::Unsupported;
		if (!filterSingleAtomDomain(part, atom, variable))
			return CoreStatus::Unsupported;
		appendSolutions(out, part);
	}
	return CoreStatus::Solved;
}

bool restrictedDomain(AtomKind kind) {
	switch (kind) {
	case AtomKind::Log:
	case AtomKind::Log10:
	case AtomKind::Log2:
	case AtomKind::Sqrt:
	case AtomKind::Asin:
	case AtomKind::Acos:
	case AtomKind::Acosh:
	case AtomKind::Atanh:
		return true;
	default:
		return false;
	}
}

bool valueInDomain(AtomKind kind, const GiNaC::ex & value) {
	const double number = approximateValue(value);
	if (std::isnan(number))
		return false;
	switch (kind) {
	case AtomKind::Log:
	case AtomKind::Log10:
	case AtomKind::Log2:
		return number > 0;
	case AtomKind::Sqrt:
		return number >= 0;
	case AtomKind::Asin:
	case AtomKind::Acos:
		return withinRange(number, -1, 1);
	case AtomKind::Acosh:
		return number >= 1;
	case AtomKind::Atanh:
		return number > -1 && number < 1;
	default:
		return true;
	}
}

bool atomDomainHolds(const Atom & atom, const GiNaC::ex & solution,
                     const GiNaC::symbol & variable) {
	if (!atom.radicands.empty()) {
		for (const GiNaC::ex & radicand : atom.radicands) {
			if (!valueInDomain(AtomKind::Sqrt,
			                   radicand.subs(variable == solution)))
				return false;
		}
		return true;
	}
	return valueInDomain(atom.kind,
	                     atom.argument.subs(variable == solution));
}

bool filterSingleAtomDomain(SolutionSet & part, const Atom & atom,
                            const GiNaC::symbol & variable) {
	if (atom.radicands.size() <= 1)
		return true;
	if (!part.families.empty())
		return false;

	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : part.solutions) {
		if (atomDomainHolds(atom, solution, variable))
			kept.push_back(solution);
	}
	part.solutions.swap(kept);
	return true;
}

bool filterDomain(SolutionSet & part, const Atom & left, const Atom & right,
                  const GiNaC::symbol & variable) {
	if (!restrictedDomain(left.kind))
		return true;
	if (!part.families.empty())
		return false;

	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : part.solutions) {
		if (atomDomainHolds(left, solution, variable)
		    && atomDomainHolds(right, solution, variable))
			kept.push_back(solution);
	}
	part.solutions.swap(kept);
	return true;
}

// ---------------------------------------------------------------------------
// Sign conditions
//
// An absolute-value branch is only valid where the other side is
// non-negative. The set where a condition is non-negative is built from the
// real roots of its numerator and denominator: the sign is constant between
// consecutive roots, poles are excluded, and numerator roots are included.
// ---------------------------------------------------------------------------

bool numericRealValue(const GiNaC::ex & expression, GiNaC::numeric & value) {
	if (!GiNaC::is_a<GiNaC::numeric>(expression))
		return false;
	const GiNaC::numeric & number
		= GiNaC::ex_to<GiNaC::numeric>(expression);
	if (!number.is_real())
		return false;
	value = number;
	return true;
}

bool isClearlyNonnegative(const GiNaC::ex & expression) {
	GiNaC::numeric number;
	if (numericRealValue(expression, number))
		return !number.is_negative();

	GiNaC::ex argument;
	if (namedFunction(expression, "abs", argument))
		return true;

	if (GiNaC::is_a<GiNaC::power>(expression)) {
		const GiNaC::ex & exponent = expression.op(1);
		if (GiNaC::is_a<GiNaC::numeric>(exponent)) {
			const GiNaC::numeric & power
				= GiNaC::ex_to<GiNaC::numeric>(exponent);
			if (power.is_integer() && power.is_even())
				return true;
			if (power.is_equal(GiNaC::numeric(1, 2)))
				return true;
		}
	}
	return false;
}

bool realRootsOf(const GiNaC::ex & expression,
                 const GiNaC::symbol & variable,
                 std::vector<GiNaC::ex> & roots) {
	SolutionSet part(variable);
	if (solveCore(expression, GiNaC::ex(0), variable, part)
	    != CoreStatus::Solved)
		return false;
	if (!part.families.empty() || !part.intervals.empty())
		return false;
	roots = part.solutions;
	sortAndDeduplicate(roots);
	return true;
}

bool conditionSignAt(const GiNaC::ex & condition,
                     const GiNaC::symbol & variable,
                     const GiNaC::ex & point, bool & nonnegative) {
	try {
		const GiNaC::ex value
			= condition.subs(variable == point).eval();
		GiNaC::numeric number;
		if (!numericRealValue(value, number))
			return false;
		nonnegative = !number.is_negative();
		return true;
	} catch (const std::exception &) {
		return false;
	}
}

// Fills `out` with the real values where `condition` is positive (strict) or
// non-negative. Returns false when the sign cannot be decided exactly.
bool signSet(const GiNaC::ex & condition,
             const GiNaC::symbol & variable,
             bool strict,
             std::vector<Interval> & out) {
	out.clear();
	if (!strict && (condition.is_zero() || isClearlyNonnegative(condition))) {
		out.push_back(allRealsInterval());
		return true;
	}
	if (!condition.has(variable)) {
		const GiNaC::ex value = condition.eval();
		GiNaC::numeric number;
		if (!numericRealValue(value, number))
			return false;
		const bool holds = strict ? number.is_positive()
		                          : !number.is_negative();
		if (holds)
			out.push_back(allRealsInterval());
		return true;
	}

	const GiNaC::ex numerator = condition.numer();
	const GiNaC::ex denominator = condition.denom();
	std::vector<GiNaC::ex> numeratorRoots;
	std::vector<GiNaC::ex> denominatorRoots;
	if (!realRootsOf(numerator, variable, numeratorRoots))
		return false;
	if (!realRootsOf(denominator, variable, denominatorRoots))
		return false;

	std::vector<GiNaC::ex> boundaries = numeratorRoots;
	boundaries.insert(boundaries.end(), denominatorRoots.begin(),
	                  denominatorRoots.end());
	sortAndDeduplicate(boundaries);

	for (std::size_t i = 0; i <= boundaries.size(); ++i) {
		Interval segment;
		if (i > 0) {
			segment.hasLower = true;
			segment.lower = boundaries[i - 1];
			segment.lowerClosed = false;
		}
		if (i < boundaries.size()) {
			segment.hasUpper = true;
			segment.upper = boundaries[i];
			segment.upperClosed = false;
		}

		GiNaC::ex sample(0);
		if (!boundaries.empty()) {
			if (i == 0)
				sample = (boundaries.front() - 1).eval();
			else if (i == boundaries.size())
				sample = (boundaries.back() + 1).eval();
			else
				sample = ((boundaries[i - 1] + boundaries[i]) / 2).eval();
		}

		bool nonnegative = false;
		if (!conditionSignAt(condition, variable, sample, nonnegative))
			return false;
		if (nonnegative)
			out.push_back(segment);
	}

	// A numerator root makes the condition zero and belongs to the set; a
	// denominator root is a pole and does not. A strict condition excludes
	// every boundary.
	if (!strict) {
		for (const GiNaC::ex & boundary : boundaries) {
			bool isPole = false;
			for (const GiNaC::ex & root : denominatorRoots) {
				if (root.is_equal(boundary)) {
					isPole = true;
					break;
				}
			}
			if (!isPole)
				out.push_back(pointInterval(boundary));
		}
	}

	normalizeIntervalList(out);
	return true;
}

bool nonnegativeSet(const GiNaC::ex & condition,
                    const GiNaC::symbol & variable,
                    std::vector<Interval> & out) {
	return signSet(condition, variable, false, out);
}

bool positiveSet(const GiNaC::ex & condition,
                 const GiNaC::symbol & variable,
                 std::vector<Interval> & out) {
	return signSet(condition, variable, true, out);
}

// Keeps only the part of a branch solution set where `condition >= 0`.
bool restrictToNonnegative(SolutionSet & part,
                           const GiNaC::ex & condition,
                           const GiNaC::symbol & variable) {
	std::vector<Interval> allowed;
	if (!nonnegativeSet(condition, variable, allowed))
		return false;

	if (allowed.empty()) {
		part.solutions.clear();
		part.families.clear();
		part.intervals.clear();
		return true;
	}
	if (allowed.size() == 1 && isAllReals(allowed[0]))
		return true;

	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : part.solutions) {
		bool inside = false;
		for (const Interval & interval : allowed) {
			if (intervalContains(interval, solution)) {
				inside = true;
				break;
			}
		}
		if (inside)
			kept.push_back(solution);
	}
	part.solutions.swap(kept);

	// An integer family cannot be cut down to a bounded range yet.
	if (!part.families.empty())
		return false;

	std::vector<Interval> restricted;
	for (const Interval & interval : part.intervals) {
		for (const Interval & allowedInterval : allowed) {
			Interval intersection;
			if (interval.intersectWith(allowedInterval,
			                       intersection))
				restricted.push_back(intersection);
		}
	}
	part.intervals.swap(restricted);
	return true;
}

// Solves abs(u) = c as (u = c and c >= 0) or (u = -c and c >= 0). When one
// branch is an identity (u == c or u == -c), the other branch's solutions are
// a subset of it, so only the identity branch needs solving.
CoreStatus solveAbsoluteValue(const Atom & atom,
                              const GiNaC::ex & constant,
                              const GiNaC::symbol & variable,
                              SolutionSet & out) {
	const GiNaC::ex targets[] = {constant, (-constant).eval()};
	const GiNaC::ex differences[] = {
		(atom.argument - targets[0]).expand(),
		(atom.argument - targets[1]).expand()
	};
	int identityBranch = -1;
	if (differences[0].is_zero())
		identityBranch = 0;
	else if (differences[1].is_zero())
		identityBranch = 1;

	for (int i = 0; i < 2; ++i) {
		if (identityBranch >= 0 && i != identityBranch)
			continue;
		SolutionSet part(variable);
		if (i == identityBranch) {
			part.intervals.push_back(allRealsInterval());
		} else if (solveCore(atom.argument, targets[i], variable, part)
		           == CoreStatus::Unsupported) {
			return CoreStatus::Unsupported;
		}
		if (!restrictToNonnegative(part, constant, variable))
			return CoreStatus::Unsupported;
		appendSolutions(out, part);
	}
	return CoreStatus::Solved;
}

bool isStepFunction(AtomKind kind) {
	return kind == AtomKind::Floor || kind == AtomKind::Ceil
		|| kind == AtomKind::Round;
}

// Solves floor/ceil/round(u) = c. A step function only takes integer values,
// so a non-integer c leaves the set empty. For an integer c the equation is a
// range on u: [c, c+1) for floor, (c-1, c] for ceil, and for round (half away
// from zero) [c-1/2, c+1/2) when c > 0, (c-1/2, c+1/2] when c < 0, and
// (-1/2, 1/2) when c = 0. A linear u is inverted into an interval for the
// variable. The fixed point u = u is instead exactly the integer family u = k.
CoreStatus solveStepFunction(const Atom & atom, const GiNaC::ex & constant,
                             const GiNaC::symbol & variable,
                             SolutionSet & out) {
	if (hasParameter(constant))
		return CoreStatus::Unsupported;

	if (atom.argument.is_equal(constant)) {
		Polynomial info;
		if (!extractPolynomial(atom.argument, variable, info)
		    || info.degree != 1)
			return CoreStatus::Unsupported;
		GiNaC::numeric slope;
		if (!rationalNumeric(info.coefficients[1], slope)
		    || slope.is_zero())
			return CoreStatus::Unsupported;
		const GiNaC::ex base
			= (-info.coefficients[0] / info.coefficients[1]).eval();
		const GiNaC::ex step = (1 / info.coefficients[1]).eval();
		out.families.push_back(SolutionFamily{base, step});
		return CoreStatus::Solved;
	}

	GiNaC::numeric target;
	if (!rationalNumeric(constant, target))
		return CoreStatus::Unsupported;
	if (!target.is_integer())
		return CoreStatus::Solved;

	Interval argumentRange;
	argumentRange.hasLower = true;
	argumentRange.hasUpper = true;
	switch (atom.kind) {
	case AtomKind::Floor:
		argumentRange.lower = constant;
		argumentRange.lowerClosed = true;
		argumentRange.upper = (constant + 1).eval();
		argumentRange.upperClosed = false;
		break;
	case AtomKind::Ceil:
		argumentRange.lower = (constant - 1).eval();
		argumentRange.lowerClosed = false;
		argumentRange.upper = constant;
		argumentRange.upperClosed = true;
		break;
	case AtomKind::Round:
		// round is half away from zero: the end that rounds toward the
		// target is closed, the other one is open. For zero both ends
		// are open because -1/2 rounds to -1 and 1/2 rounds to 1.
		argumentRange.lower
			= (constant - GiNaC::numeric(1, 2)).eval();
		argumentRange.upper
			= (constant + GiNaC::numeric(1, 2)).eval();
		argumentRange.lowerClosed = target.is_positive();
		argumentRange.upperClosed = target.is_negative();
		break;
	default:
		return CoreStatus::Unsupported;
	}

	Polynomial info;
	if (!extractPolynomial(atom.argument, variable, info))
		return CoreStatus::Unsupported;
	if (info.degree == 0) {
		if (intervalContains(argumentRange, info.coefficients[0]))
			out.intervals.push_back(allRealsInterval());
		return CoreStatus::Solved;
	}
	if (info.degree != 1)
		return CoreStatus::Unsupported;

	const GiNaC::ex slope = info.coefficients[1];
	const GiNaC::ex intercept = info.coefficients[0];
	GiNaC::numeric slopeValue;
	if (!rationalNumeric(slope, slopeValue) || slopeValue.is_zero())
		return CoreStatus::Unsupported;

	Interval result;
	result.hasLower = true;
	result.hasUpper = true;
	if (slopeValue.is_positive()) {
		result.lower = ((argumentRange.lower - intercept) / slope).eval();
		result.lowerClosed = argumentRange.lowerClosed;
		result.upper = ((argumentRange.upper - intercept) / slope).eval();
		result.upperClosed = argumentRange.upperClosed;
	} else {
		result.lower = ((argumentRange.upper - intercept) / slope).eval();
		result.lowerClosed = argumentRange.upperClosed;
		result.upper = ((argumentRange.lower - intercept) / slope).eval();
		result.upperClosed = argumentRange.lowerClosed;
	}
	if (!intervalIsEmpty(result))
		out.intervals.push_back(result);
	return CoreStatus::Solved;
}

CoreStatus solveSameFunction(const Atom & left, const Atom & right,
                             const GiNaC::symbol & variable,
                             SolutionSet & out) {
	const GiNaC::ex k = parameterSymbol();
	const GiNaC::ex twoPi = 2 * GiNaC::Pi;

	std::vector<GiNaC::ex> branches;
	switch (left.kind) {
	case AtomKind::Sin:
		branches.push_back((right.argument + twoPi * k).eval());
		branches.push_back(
			(GiNaC::Pi - right.argument + twoPi * k).eval());
		break;
	case AtomKind::Cos:
		branches.push_back((right.argument + twoPi * k).eval());
		branches.push_back((-right.argument + twoPi * k).eval());
		break;
	case AtomKind::Tan:
		branches.push_back(
			(right.argument + GiNaC::Pi * k).eval());
		break;
	case AtomKind::Cosh:
		branches.push_back(right.argument);
		branches.push_back((-right.argument).eval());
		break;
	default:
		branches.push_back(right.argument);
		break;
	}

	for (const GiNaC::ex & branch : branches) {
		SolutionSet part(variable);
		if (solveCore(left.argument, branch, variable, part)
		    == CoreStatus::Unsupported)
			return CoreStatus::Unsupported;
		if (!filterDomain(part, left, right, variable))
			return CoreStatus::Unsupported;
		appendSolutions(out, part);
	}
	return CoreStatus::Solved;
}

// Solves equations that are polynomial in a single function atom u, such as
// exp(x)^2 - 3*exp(x) + 2 = 0 or sin(x)^2 = 1/4. The polynomial is solved in u
// and each root is fed back through the inversion machinery, which also
// produces periodic families for trigonometric atoms.
CoreStatus solvePolynomialInAtom(const GiNaC::ex & lhs,
                                 const GiNaC::ex & rhs,
                                 const GiNaC::symbol & variable,
                                 SolutionSet & out) {
	const GiNaC::ex difference = GiNaC::expand(lhs - rhs);
	std::vector<AtomCandidate> candidates;
	collectAtomCandidates(difference, variable, candidates);

	const GiNaC::symbol substitution("__u");
	for (const AtomCandidate & candidate : candidates) {
		GiNaC::ex substituted
			= difference.subs(candidate.expression == substitution);

		if (candidate.atom.kind == AtomKind::Exp) {
			// exp(n*argument) is exp(argument)^n, so every positive
			// integer multiple of the same exponent still belongs to
			// the polynomial in the atom.
			for (const AtomCandidate & other : candidates) {
				if (other.atom.kind != AtomKind::Exp)
					continue;
				const GiNaC::ex ratio
					= (other.atom.argument
					   / candidate.atom.argument).expand().eval();
				GiNaC::numeric power;
				if (!rationalNumeric(ratio, power)
				    || !power.is_integer() || !power.is_positive())
					continue;
				substituted = substituted.subs(
					other.expression
					== GiNaC::pow(substitution, power));
			}
		}

		if (substituted.has(variable))
			continue;

		Polynomial info;
		if (!extractPolynomial(substituted, substitution, info)
		    || info.degree < 1)
			continue;

		std::vector<GiNaC::ex> roots;
		if (!solvePurePower(info, roots)
		    && !solveByFactoring(substituted, substitution, roots))
			continue;

		SolutionSet part(variable);
		bool solved = true;
		for (const GiNaC::ex & root : roots) {
			if (invertBranch(candidate.atom, root, variable, part)
			    == CoreStatus::Unsupported) {
				solved = false;
				break;
			}
		}
		if (!solved)
			continue;

		appendSolutions(out, part);
		return CoreStatus::Solved;
	}
	return CoreStatus::Unsupported;
}

bool solveLinear(const GiNaC::ex & difference,
                 const GiNaC::symbol & variable, SolutionSet & out) {
	const GiNaC::ex coefficient = difference.coeff(variable, 1);
	const GiNaC::ex constant = difference.subs(variable == 0);
	if (hasParameter(coefficient))
		return false;
	if (coefficient.is_zero())
		return false;

	const GiNaC::ex value = (-constant / coefficient).eval();
	if (!hasParameter(value)) {
		if (std::isnan(approximateValue(value)))
			return true; // Complex candidate: no real solution.
		out.solutions.push_back(value);
		return true;
	}

	const GiNaC::ex k = parameterSymbol();
	const GiNaC::ex base = value.subs(k == 0).eval();
	const GiNaC::ex step = value.diff(parameterSymbol()).eval();
	if (hasParameter(base) || hasParameter(step))
		return false;
	if (std::isnan(approximateValue(base)) || std::isnan(approximateValue(step)))
		return true;
	if (!(value - (base + step * k)).expand().is_zero())
		return false;

	if (step.is_zero()) {
		out.solutions.push_back(base);
		return true;
	}
	out.families.push_back(SolutionFamily{base, step});
	return true;
}

CoreStatus solveCore(const GiNaC::ex & rawLhs, const GiNaC::ex & rawRhs,
                     const GiNaC::symbol & variable, SolutionSet & out) {
	const GiNaC::ex lhs = rewriteExponentialBase(rawLhs);
	const GiNaC::ex rhs = rewriteExponentialBase(rawRhs);

	if (solveByProduct(lhs, rhs, variable, out) == CoreStatus::Solved)
		return CoreStatus::Solved;

	const GiNaC::ex difference = (lhs - rhs).expand();
	if (difference.is_zero())
		return CoreStatus::Unsupported;

	if (difference.is_polynomial(variable)) {
		const int degree = difference.degree(variable);
		if (degree == 0)
			return hasParameter(difference) ? CoreStatus::Unsupported
			                                : CoreStatus::Solved;
		if (degree == 1) {
			return solveLinear(difference, variable, out)
				? CoreStatus::Solved
				: CoreStatus::Unsupported;
		}
		if (hasParameter(difference))
			return CoreStatus::Unsupported;

		Polynomial info;
		if (!extractPolynomial(difference, variable, info))
			return CoreStatus::Unsupported;

		std::vector<GiNaC::ex> roots;
		if (!solvePurePower(info, roots)
		    && !solveByFactoring(difference, variable, roots))
			return CoreStatus::Unsupported;
		sortAndDeduplicate(roots);
		out.solutions = roots;
		return CoreStatus::Solved;
	}

	// A non-zero numeric constant numerator cannot vanish, whatever the
	// denominator. A symbolic numerator might, so it is left to the atom
	// solvers below.
	const GiNaC::ex numerator = difference.numer();
	if (!numerator.has(variable) && GiNaC::is_a<GiNaC::numeric>(numerator))
		return numerator.is_zero() ? CoreStatus::Unsupported
		                           : CoreStatus::Solved;

	Atom left;
	Atom right;
	const bool leftAtom = detectAtom(lhs, left);
	const bool rightAtom = detectAtom(rhs, right);
	const bool lhsFree = !lhs.has(variable);
	const bool rhsFree = !rhs.has(variable);

	if (leftAtom && left.kind == AtomKind::Abs)
		return solveAbsoluteValue(left, rhs, variable, out);
	if (rightAtom && right.kind == AtomKind::Abs)
		return solveAbsoluteValue(right, lhs, variable, out);
	if (leftAtom && isStepFunction(left.kind))
		return solveStepFunction(left, rhs, variable, out);
	if (rightAtom && isStepFunction(right.kind))
		return solveStepFunction(right, lhs, variable, out);
	if (leftAtom && rhsFree)
		return invertBranch(left, rhs, variable, out);
	if (rightAtom && lhsFree)
		return invertBranch(right, lhs, variable, out);
	if (leftAtom && rightAtom && left.kind == right.kind)
		return solveSameFunction(left, right, variable, out);
	return solvePolynomialInAtom(lhs, rhs, variable, out);
}

// ---------------------------------------------------------------------------
// Domain analysis
//
// Every side of an equation constrains the values its free variable may take:
// denominators must not vanish, logarithm arguments must be positive, even
// roots need a non-negative radicand, inverse trigonometric arguments must lie
// in their range, and tan excludes its poles. Each restriction is collected
// independently and then intersected. A restriction that cannot be reduced to
// a linear, quadratic, or factorable expression marks the whole Domain as too
// complex, so no partial Domain is ever printed.
// ---------------------------------------------------------------------------

enum class DomainConditionKind { Nonzero, Positive, Nonnegative, TanPole };

struct DomainCondition {
	DomainConditionKind kind;
	GiNaC::ex expression;
};

struct DomainInfo {
	std::vector<Interval> allowed;
	std::vector<Exclusion> exclusions;
	bool tooComplex = false;
};

void collectDomainConditions(const GiNaC::ex & expression,
                             std::vector<DomainCondition> & conditions) {
	if (GiNaC::is_a<GiNaC::power>(expression)) {
		const GiNaC::ex & base = expression.op(0);
		const GiNaC::ex & exponent = expression.op(1);
		if (GiNaC::is_a<GiNaC::numeric>(exponent)) {
			const GiNaC::numeric & power
				= GiNaC::ex_to<GiNaC::numeric>(exponent);
			if (power.is_negative())
				conditions.push_back(
					{DomainConditionKind::Nonzero, base});
			if (!power.is_integer() && power.is_rational()
			    && power.denom().is_even())
				conditions.push_back(
					{DomainConditionKind::Nonnegative, base});
			if (!power.is_integer() && !power.is_rational())
				conditions.push_back(
					{DomainConditionKind::Positive, base});
		}
	}

	GiNaC::ex argument;
	if (namedFunction(expression, "log", argument)) {
		conditions.push_back({DomainConditionKind::Positive, argument});
	} else if (namedFunction(expression, "tan", argument)) {
		conditions.push_back({DomainConditionKind::TanPole, argument});
	} else if (namedFunction(expression, "asin", argument)
	           || namedFunction(expression, "acos", argument)) {
		conditions.push_back(
			{DomainConditionKind::Nonnegative, argument + 1});
		conditions.push_back(
			{DomainConditionKind::Nonnegative, 1 - argument});
	} else if (namedFunction(expression, "acosh", argument)) {
		conditions.push_back(
			{DomainConditionKind::Nonnegative, argument - 1});
	} else if (namedFunction(expression, "atanh", argument)) {
		conditions.push_back(
			{DomainConditionKind::Positive, argument + 1});
		conditions.push_back(
			{DomainConditionKind::Positive, 1 - argument});
	}

	for (std::size_t i = 0; i < expression.nops(); ++i)
		collectDomainConditions(expression.op(i), conditions);
}

// True when a term constrains its variable's Domain (a constant restriction
// such as sqrt(2) >= 0 does not).
bool hasDomainCondition(const GiNaC::ex & expression) {
	std::vector<DomainCondition> conditions;
	collectDomainConditions(expression, conditions);
	for (const DomainCondition & condition : conditions) {
		std::vector<GiNaC::symbol> symbols;
		collectSymbols(condition.expression, symbols);
		if (!symbols.empty())
			return true;
	}
	return false;
}

// The complement of a normalized interval list, with the boundary inclusions
// flipped. Used for non-zero conditions such as denominators.
void complementIntervalList(const std::vector<Interval> & intervals,
                            std::vector<Interval> & complement) {
	complement.clear();
	bool bounded = false;
	GiNaC::ex value;
	bool closed = false;

	for (const Interval & interval : intervals) {
		if (interval.hasLower) {
			Interval piece;
			piece.hasLower = bounded;
			piece.lower = value;
			piece.lowerClosed = closed;
			piece.hasUpper = true;
			piece.upper = interval.lower;
			piece.upperClosed = !interval.lowerClosed;
			if (!intervalIsEmpty(piece))
				complement.push_back(piece);
		}
		if (!interval.hasUpper)
			return;
		bounded = true;
		value = interval.upper;
		closed = !interval.upperClosed;
	}

	Interval piece;
	piece.hasLower = bounded;
	piece.lower = value;
	piece.lowerClosed = closed;
	complement.push_back(piece);
}

void intersectIntervalLists(std::vector<Interval> & target,
                            const std::vector<Interval> & other) {
	std::vector<Interval> result;
	for (const Interval & a : target) {
		for (const Interval & b : other) {
			Interval intersection;
			if (a.intersectWith(b, intersection))
				result.push_back(intersection);
		}
	}
	normalizeIntervalList(result);
	target.swap(result);
}

bool sameExclusion(const Exclusion & a, const Exclusion & b) {
	return a.base.is_equal(b.base) && a.step.is_equal(b.step);
}

void normalizeExclusions(std::vector<Exclusion> & exclusions) {
	for (Exclusion & exclusion : exclusions) {
		if (!exclusion.step.is_zero() && approximateValue(exclusion.step) < 0)
			exclusion.step = (-exclusion.step).eval();
	}

	std::vector<Exclusion> unique;
	for (const Exclusion & exclusion : exclusions)
		pushUnique(unique, exclusion, sameExclusion);

	std::stable_sort(unique.begin(), unique.end(),
		[](const Exclusion & a, const Exclusion & b) {
			const double aBase = orderingKey(a.base);
			const double bBase = orderingKey(b.base);
			if (aBase != bBase)
				return aBase < bBase;
			return orderingKey(a.step) < orderingKey(b.step);
		});
	exclusions.swap(unique);
}

bool allowedContains(const std::vector<Interval> & allowed,
                     const GiNaC::ex & point) {
	for (const Interval & interval : allowed) {
		if (intervalContains(interval, point))
			return true;
	}
	return false;
}

// Drops point Exclusions that the allowed region already leaves out. A family
// Exclusion is kept because deciding whether it meets the region needs more
// than the interval algebra.
void dropIrrelevantExclusions(const std::vector<Interval> & allowed,
                              std::vector<Exclusion> & exclusions) {
	std::vector<Exclusion> kept;
	for (const Exclusion & exclusion : exclusions) {
		if (exclusion.step.is_zero()
		    && !allowedContains(allowed, exclusion.base))
			continue;
		kept.push_back(exclusion);
	}
	exclusions.swap(kept);
}

// A point Exclusion sitting exactly on a closed end of the allowed region
// simply opens that end, so x >= 0 and x != 0 becomes x > 0.
void absorbBoundaryExclusions(std::vector<Interval> & allowed,
                              std::vector<Exclusion> & exclusions) {
	std::vector<Exclusion> kept;
	for (const Exclusion & exclusion : exclusions) {
		if (!exclusion.step.is_zero()) {
			kept.push_back(exclusion);
			continue;
		}
		bool absorbed = false;
		for (Interval & interval : allowed) {
			if (interval.hasLower && interval.lowerClosed
			    && interval.lower.is_equal(exclusion.base)) {
				interval.lowerClosed = false;
				absorbed = true;
			}
			if (interval.hasUpper && interval.upperClosed
			    && interval.upper.is_equal(exclusion.base)) {
				interval.upperClosed = false;
				absorbed = true;
			}
		}
		if (!absorbed)
			kept.push_back(exclusion);
	}
	exclusions.swap(kept);
	normalizeIntervalList(allowed);
}

// The values where `expression` is non-zero: the complement of its zero set.
bool nonzeroSet(const GiNaC::ex & expression,
                const GiNaC::symbol & variable,
                std::vector<Interval> & allowed,
                std::vector<Exclusion> & exclusions) {
	allowed.clear();
	exclusions.clear();

	if (!expression.has(variable)) {
		const double value = approximateValue(expression);
		if (std::isnan(value))
			return false;
		if (value != 0)
			allowed.push_back(allRealsInterval());
		return true;
	}

	SolutionSet zeroSet(variable);
	if (solveCore(expression, GiNaC::ex(0), variable, zeroSet)
	    != CoreStatus::Solved)
		return false;

	if (zeroSet.intervals.empty())
		allowed.push_back(allRealsInterval());
	else
		complementIntervalList(zeroSet.intervals, allowed);

	for (const GiNaC::ex & solution : zeroSet.solutions)
		exclusions.push_back(Exclusion{solution, GiNaC::ex(0)});
	for (const SolutionFamily & family : zeroSet.families)
		exclusions.push_back(Exclusion{family.base, family.step});
	return true;
}

// tan(argument) is undefined exactly when argument = pi/2 + k*pi. A linear
// argument turns those poles into a Solution family Exclusion; anything else
// is too complex to characterize.
bool tanPoleExclusions(const GiNaC::ex & argument,
                       const GiNaC::symbol & variable,
                       std::vector<Interval> & allowed,
                       std::vector<Exclusion> & exclusions) {
	allowed.clear();
	exclusions.clear();
	allowed.push_back(allRealsInterval());

	if (!argument.has(variable)) {
		const double cosine = approximateValue(GiNaC::cos(argument).eval());
		if (std::isnan(cosine))
			return false;
		if (std::abs(cosine) < 1e-12)
			allowed.clear();
		return true;
	}

	if (!argument.is_polynomial(variable)
	    || argument.degree(variable) > 1)
		return false;

	const GiNaC::ex coefficient = argument.coeff(variable, 1);
	if (!GiNaC::is_a<GiNaC::numeric>(coefficient))
		return false;
	const GiNaC::numeric & slope
		= GiNaC::ex_to<GiNaC::numeric>(coefficient);
	if (!slope.is_real() || slope.is_zero())
		return false;

	const GiNaC::ex constant = (argument - coefficient * variable).eval();
	exclusions.push_back(Exclusion{
		((GiNaC::Pi / 2 - constant) / coefficient).eval(),
		(GiNaC::Pi / coefficient).eval()});
	return true;
}

DomainInfo analyzeDomain(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
                         const GiNaC::symbol & variable,
                         const std::vector<DomainRestriction> & extraRestrictions) {
	std::vector<DomainCondition> conditions;
	collectDomainConditions(lhs, conditions);
	collectDomainConditions(rhs, conditions);
	for (const DomainRestriction & restriction : extraRestrictions) {
		DomainConditionKind kind = DomainConditionKind::Nonzero;
		switch (restriction.kind) {
		case DomainRestriction::Kind::Nonzero:
			kind = DomainConditionKind::Nonzero;
			break;
		case DomainRestriction::Kind::Positive:
			kind = DomainConditionKind::Positive;
			break;
		case DomainRestriction::Kind::Nonnegative:
			kind = DomainConditionKind::Nonnegative;
			break;
		case DomainRestriction::Kind::TanPole:
			kind = DomainConditionKind::TanPole;
			break;
		}
		conditions.push_back({kind, restriction.expression});
	}

	DomainInfo info;
	info.allowed.push_back(allRealsInterval());

	for (const DomainCondition & condition : conditions) {
		std::vector<Interval> allowed;
		std::vector<Exclusion> exclusions;
		bool characterized = false;

		switch (condition.kind) {
		case DomainConditionKind::Nonzero:
			characterized = nonzeroSet(condition.expression, variable,
			                           allowed, exclusions);
			break;
		case DomainConditionKind::Positive:
			characterized = positiveSet(condition.expression, variable,
			                            allowed);
			break;
		case DomainConditionKind::Nonnegative:
			characterized = nonnegativeSet(condition.expression, variable,
			                               allowed);
			break;
		case DomainConditionKind::TanPole:
			characterized = tanPoleExclusions(condition.expression, variable,
			                                  allowed, exclusions);
			break;
		}

		if (!characterized) {
			info.tooComplex = true;
			return info;
		}

		intersectIntervalLists(info.allowed, allowed);
		info.exclusions.insert(info.exclusions.end(),
		                       exclusions.begin(), exclusions.end());
		if (info.allowed.empty())
			break;
	}

	normalizeExclusions(info.exclusions);
	dropIrrelevantExclusions(info.allowed, info.exclusions);
	absorbBoundaryExclusions(info.allowed, info.exclusions);
	return info;
}

// The result of an equation that holds everywhere on its Domain: report the
// Domain itself, or the canonical Identity when the Domain is unconstrained or
// too complex to characterize.
EquationResult domainOnlyResult(const DomainInfo & domain,
                                const GiNaC::symbol & variable) {
	if (domain.tooComplex)
		return Identity{};
	if (domain.allowed.empty())
		return Contradiction{GiNaC::ex(0), GiNaC::ex(1)};

	SolutionSet set(variable);
	const bool allReals = domain.allowed.size() == 1
		&& isAllReals(domain.allowed[0]);
	if (!allReals)
		set.intervals = domain.allowed;
	set.exclusions = domain.exclusions;
	if (allReals && set.exclusions.empty())
		return Identity{};
	return set;
}

bool cancelsToZero(const GiNaC::ex & difference) {
	try {
		return difference.normal().is_zero();
	} catch (const std::exception &) {
		return false;
	}
}

// Writes lhs-rhs over a common denominator. Returns false when there is no
// symbolic denominator, which leaves the equation to the ordinary solver.
// normal() cancels common factors, so the denominator here is the surviving
// part; the original tree is what the Domain analysis still sees.
bool clearRationalDenominator(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
                              const GiNaC::symbol & variable,
                              GiNaC::ex & numerator,
                              GiNaC::ex & denominator) {
	try {
		const GiNaC::ex normal = (lhs - rhs).normal();
		denominator = normal.denom();
		if (!denominator.has(variable))
			return false;
		numerator = normal.numer();
		return true;
	} catch (const std::exception &) {
		return false;
	}
}

// Every base of a negative power is a denominator: 1/x, (x-1)^(-2), ...
void collectDenominatorBases(const GiNaC::ex & expression,
                             std::vector<GiNaC::ex> & out) {
	if (GiNaC::is_a<GiNaC::power>(expression)) {
		const GiNaC::ex & exponent = expression.op(1);
		if (GiNaC::is_a<GiNaC::numeric>(exponent)
		    && GiNaC::ex_to<GiNaC::numeric>(exponent).is_negative())
			out.push_back(expression.op(0));
	}
	for (std::size_t i = 0; i < expression.nops(); ++i)
		collectDenominatorBases(expression.op(i), out);
}

bool vanishesAt(const GiNaC::ex & expression,
                const GiNaC::symbol & variable, const GiNaC::ex & value) {
	try {
		const GiNaC::ex substituted = expression.subs(variable == value).eval();
		if (substituted.is_zero())
			return true;
		// An exact numeric remainder decides exactly, so a tiny but
		// non-zero denominator is not mistaken for a root.
		if (GiNaC::is_a<GiNaC::numeric>(substituted))
			return false;
		const GiNaC::ex evaluated = substituted.evalf();
		if (!GiNaC::is_a<GiNaC::numeric>(evaluated))
			return false;
		const GiNaC::numeric & number
			= GiNaC::ex_to<GiNaC::numeric>(evaluated);
		return number.is_real() && std::abs(number.to_double()) < 1e-12;
	} catch (const std::exception &) {
		return false;
	}
}

// Cleared denominators may still exclude candidate values: reject every
// candidate that is a root of a denominator of the original equation. The
// check is structural because normal() may have cancelled the factor away.
void rejectDenominatorRoots(SolutionSet & set, const GiNaC::ex & lhs,
                            const GiNaC::ex & rhs) {
	std::vector<GiNaC::ex> denominators;
	collectDenominatorBases(lhs, denominators);
	collectDenominatorBases(rhs, denominators);
	if (denominators.empty())
		return;

	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : set.solutions) {
		bool rejected = false;
		for (const GiNaC::ex & denominator : denominators) {
			if (vanishesAt(denominator, set.variable, solution)) {
				rejected = true;
				break;
			}
		}
		if (!rejected)
			kept.push_back(solution);
	}
	set.solutions.swap(kept);
}

bool valueIsExcluded(const std::vector<Exclusion> & exclusions,
                     const GiNaC::ex & value) {
	for (const Exclusion & exclusion : exclusions) {
		if (exclusion.step.is_zero()) {
			if (exclusion.base.is_equal(value))
				return true;
			continue;
		}
		GiNaC::numeric number;
		if (integerRatio(value - exclusion.base, exclusion.step, number))
			return true;
	}
	return false;
}

bool familyIsExcluded(const std::vector<Exclusion> & exclusions,
                      const SolutionFamily & family) {
	for (const Exclusion & exclusion : exclusions) {
		if (exclusion.step.is_zero())
			continue;
		GiNaC::numeric ratio;
		if (!integerRatio(family.step, exclusion.step, ratio)
		    || !ratio.is_positive())
			continue;
		GiNaC::numeric offset;
		if (integerRatio(family.base - exclusion.base, exclusion.step,
		                 offset))
			return true;
	}
	return false;
}

// Intersects a solved set with its Domain: points outside the allowed region
// or removed by an Exclusion disappear, families wholly inside an excluded
// family disappear, and intervals are cut to the allowed region.
void restrictSolutionSetToDomain(SolutionSet & set,
                                 const DomainInfo & domain) {
	const bool allReals = domain.allowed.size() == 1
		&& isAllReals(domain.allowed[0]);

	std::vector<GiNaC::ex> kept;
	for (const GiNaC::ex & solution : set.solutions) {
		if (!allowedContains(domain.allowed, solution))
			continue;
		if (valueIsExcluded(domain.exclusions, solution))
			continue;
		kept.push_back(solution);
	}
	set.solutions.swap(kept);

	std::vector<SolutionFamily> families;
	for (const SolutionFamily & family : set.families) {
		if (!familyIsExcluded(domain.exclusions, family))
			families.push_back(family);
	}
	set.families.swap(families);

	if (allReals)
		return;

	std::vector<Interval> restricted;
	for (const Interval & interval : set.intervals) {
		for (const Interval & allowed : domain.allowed) {
			Interval intersection;
			if (interval.intersectWith(allowed, intersection))
				restricted.push_back(intersection);
		}
	}
	set.intervals.swap(restricted);
}

bool sameFamily(const SolutionFamily & a, const SolutionFamily & b) {
	return a.base.is_equal(b.base) && a.step.is_equal(b.step);
}

void deduplicateFamilies(std::vector<SolutionFamily> & families) {
	std::vector<SolutionFamily> unique;
	for (const SolutionFamily & family : families)
		pushUnique(unique, family, sameFamily);
	families.swap(unique);
}

// Two cosets of the same step merge into one family only when their bases
// differ by half a step (or by a whole step, in which case they are equal).
bool mergeFamilyPair(std::vector<SolutionFamily> & families) {
	for (std::size_t i = 0; i < families.size(); ++i) {
		for (std::size_t j = i + 1; j < families.size(); ++j) {
			if (!families[i].step.is_equal(families[j].step))
				continue;
			const GiNaC::ex difference
				= families[j].base - families[i].base;
			GiNaC::numeric value;
			if (integerRatio(difference, families[i].step, value)) {
				families.erase(families.begin()
				               + static_cast<std::ptrdiff_t>(j));
				return true;
			}
			// The bases differ by half a step when twice their ratio is
			// an odd integer.
			GiNaC::numeric doubled;
			if (integerRatio(2 * difference, families[i].step, doubled)) {
				families[i].step
					= (families[i].step / 2).eval();
				// Both bases describe the same coset. Reduce the kept
				// base into [0, step) so the printed family does not
				// depend on the order the branches happened to arrive
				// in.
				const GiNaC::ex turns
					= (families[i].base / families[i].step).eval();
				if (GiNaC::is_a<GiNaC::numeric>(turns)) {
					const GiNaC::numeric & value
						= GiNaC::ex_to<GiNaC::numeric>(turns);
					if (value.is_rational()) {
						// Exact floor of a rational;
						// numeric::to_int is only
						// reliable for integers.
						const long numerator
							= value.numer().to_int();
						const long denominator
							= value.denom().to_int();
						long whole = numerator / denominator;
						if (numerator % denominator != 0
						    && numerator < 0)
							--whole;
						families[i].base
							= (families[i].base
							   - families[i].step
							     * whole).eval();
					}
				}
				families.erase(families.begin()
				               + static_cast<std::ptrdiff_t>(j));
				return true;
			}
		}
	}
	return false;
}

bool removeSubsetFamily(std::vector<SolutionFamily> & families) {
	for (std::size_t i = 0; i < families.size(); ++i) {
		for (std::size_t j = 0; j < families.size(); ++j) {
			if (i == j)
				continue;
			GiNaC::numeric stepRatio;
			if (!integerRatio(families[i].step, families[j].step,
			                  stepRatio)
			    || !stepRatio.is_positive())
				continue;
			GiNaC::numeric offsetValue;
			if (!integerRatio(families[i].base - families[j].base,
			                  families[j].step, offsetValue))
				continue;
			families.erase(families.begin()
			               + static_cast<std::ptrdiff_t>(i));
			return true;
		}
	}
	return false;
}

void normalizeFamilies(std::vector<SolutionFamily> & families) {
	for (SolutionFamily & family : families) {
		if (approximateValue(family.step) < 0)
			family.step = (-family.step).eval();
	}

	deduplicateFamilies(families);
	while (mergeFamilyPair(families)) {
	}
	while (removeSubsetFamily(families)) {
	}

	std::stable_sort(families.begin(), families.end(),
		[](const SolutionFamily & a, const SolutionFamily & b) {
			const double aBase = orderingKey(a.base);
			const double bBase = orderingKey(b.base);
			if (aBase != bBase)
				return aBase < bBase;
			return orderingKey(a.step) < orderingKey(b.step);
		});
}

// sqrt(w^(2m)) is |w|^m for real w, so \sqrt{x^2} becomes \abs(x) before
// solving. The rewrite is applied recursively to both sides.
GiNaC::ex rewriteRealSquareRoots(const GiNaC::ex & expression) {
	if (GiNaC::is_a<GiNaC::power>(expression)
	    && expression.op(1).is_equal(GiNaC::numeric(1, 2))) {
		const GiNaC::ex radicand
			= rewriteRealSquareRoots(expression.op(0));
		if (GiNaC::is_a<GiNaC::power>(radicand)) {
			const GiNaC::ex & exponent = radicand.op(1);
			if (GiNaC::is_a<GiNaC::numeric>(exponent)) {
				const GiNaC::numeric & degree
					= GiNaC::ex_to<GiNaC::numeric>(exponent);
				if (degree.is_integer() && degree.is_even()
				    && degree.is_positive()) {
					const int half = degree.to_int() / 2;
					return GiNaC::pow(GiNaC::abs(radicand.op(0)),
					                  half);
				}
			}
		}
		return GiNaC::sqrt(radicand);
	}

	if (expression.nops() == 0)
		return expression;

	GiNaC::exmap replacements;
	for (std::size_t i = 0; i < expression.nops(); ++i) {
		const GiNaC::ex & operand = expression.op(i);
		const GiNaC::ex rewritten = rewriteRealSquareRoots(operand);
		if (!rewritten.is_equal(operand))
			replacements[operand] = rewritten;
	}
	if (replacements.empty())
		return expression;
	return expression.subs(replacements);
}

// Folds isolated points into the interval list, merges overlapping ranges, and
// splits true singletons back out as plain solutions.
void normalizeIntervalsAndPoints(SolutionSet & set) {
	std::vector<Interval> intervals = set.intervals;
	for (const GiNaC::ex & solution : set.solutions)
		intervals.push_back(pointInterval(solution));
	normalizeIntervalList(intervals);

	std::vector<GiNaC::ex> points;
	std::vector<Interval> ranges;
	for (const Interval & interval : intervals) {
		if (isPointInterval(interval))
			points.push_back(interval.lower);
		else
			ranges.push_back(interval);
	}
	set.solutions.swap(points);
	set.intervals.swap(ranges);
}

void normalizeSolutionSet(SolutionSet & set) {
	sortAndDeduplicate(set.solutions);
	normalizeFamilies(set.families);
	normalizeIntervalsAndPoints(set);
	normalizeExclusions(set.exclusions);
}

EquationResult solveUnivariate(const GiNaC::ex & rawLhs,
                             const GiNaC::ex & rawRhs,
                             const GiNaC::symbol & variable,
                             const std::vector<DomainRestriction> & extraRestrictions,
                             int depth = 0) {
	const GiNaC::ex lhs = rewriteRealSquareRoots(rawLhs);
	const GiNaC::ex rhs = rewriteRealSquareRoots(rawRhs);
	const DomainInfo domain
		= analyzeDomain(lhs, rhs, variable, extraRestrictions);
	const GiNaC::ex polynomial = (lhs - rhs).expand();
	if (polynomial.is_zero() || cancelsToZero(lhs - rhs))
		return domainOnlyResult(domain, variable);

	SolutionSet solutions(variable);
	if (solveCore(lhs, rhs, variable, solutions) == CoreStatus::Unsupported) {
		// Bring a rational equation over a common denominator and solve
		// its numerator. The denominator's roots are rejected below.
		bool cleared = false;
		GiNaC::ex numerator;
		GiNaC::ex denominator;
		if (depth < 4
		    && clearRationalDenominator(lhs, rhs, variable, numerator,
		                                denominator)) {
			const EquationResult result
				= solveUnivariate(numerator, GiNaC::ex(0), variable, {},
				                  depth + 1);
			if (const auto * set = std::get_if<SolutionSet>(&result)) {
				solutions = *set;
				cleared = true;
			} else if (std::holds_alternative<Identity>(result)) {
				return domainOnlyResult(domain, variable);
			} else if (std::holds_alternative<Contradiction>(result)) {
				return Contradiction{GiNaC::ex(0), GiNaC::ex(1)};
			}
		}

		if (!cleared) {
			std::vector<GiNaC::ex> roots;
			if (!solveByRationalSubstitution(lhs, rhs, variable, roots)
			    && !solveBySingleRadical(lhs, rhs, variable, roots)
			    && !solveConstantBaseExponential(lhs, rhs, variable, roots))
				return Relation{lhs, rhs};
			solutions.solutions = roots;
		}
	}

	rejectDenominatorRoots(solutions, lhs, rhs);
	if (!domain.tooComplex)
		restrictSolutionSetToDomain(solutions, domain);

	normalizeSolutionSet(solutions);
	for (const Interval & interval : solutions.intervals) {
		if (isAllReals(interval) && solutions.exclusions.empty())
			return Identity{};
	}
	if (solutions.solutions.empty() && solutions.families.empty()
	    && solutions.intervals.empty() && solutions.exclusions.empty())
		return Contradiction{GiNaC::ex(0), GiNaC::ex(1)};
	return solutions;
}

void printSides(std::ostream & out, const GiNaC::ex & lhs, const GiNaC::ex & rhs) {
	printExpression(out, lhs);
	out << '=';
	printExpression(out, rhs);
}

// ---------------------------------------------------------------------------
// Solution-value printing
//
// Solution values use LaTeX-style braced exponents, so an exact radical prints
// as 2^{1/3} instead of the ordinary expression form 2^(1/3). This path is
// separate from printExpression so ordinary Expression statements are
// unchanged, and later tickets can extend it with \pi, families, intervals,
// and exclusions.
// ---------------------------------------------------------------------------

bool isNegativeSolutionValue(const GiNaC::ex & value);

bool solutionValueNeedsParens(const GiNaC::ex & value) {
	if (GiNaC::is_a<GiNaC::add>(value) || GiNaC::is_a<GiNaC::mul>(value))
		return true;
	if (GiNaC::is_a<GiNaC::numeric>(value)) {
		const GiNaC::numeric & number = GiNaC::ex_to<GiNaC::numeric>(value);
		return number.is_negative()
			|| (number.is_rational() && !number.is_integer());
	}
	return false;
}

void printSolutionValue(std::ostream & out, const GiNaC::ex & value);

void printSolutionPower(std::ostream & out, const GiNaC::ex & value) {
	const GiNaC::ex & base = value.op(0);
	const GiNaC::ex & exponent = value.op(1);

	const bool parenthesize = solutionValueNeedsParens(base);
	if (parenthesize)
		out << '(';
	printSolutionValue(out, base);
	if (parenthesize)
		out << ')';

	out << "^{";
	printSolutionValue(out, exponent);
	out << '}';
}

// Prints a rational multiple of pi such as \pi/6 or 5\pi/6. Returns false when
// the value is not of that shape.
bool printPiMultiple(std::ostream & out, const GiNaC::ex & value) {
	if (value.is_equal(GiNaC::Pi)) {
		out << "\\pi";
		return true;
	}
	if (!GiNaC::is_a<GiNaC::mul>(value))
		return false;

	GiNaC::ex coefficient(1);
	bool hasPi = false;
	for (std::size_t i = 0; i < value.nops(); ++i) {
		const GiNaC::ex & factor = value.op(i);
		if (factor.is_equal(GiNaC::Pi) && !hasPi) {
			hasPi = true;
			continue;
		}
		if (GiNaC::is_a<GiNaC::numeric>(factor)) {
			coefficient *= factor;
			continue;
		}
		return false;
	}
	if (!hasPi)
		return false;

	GiNaC::numeric number;
	if (!rationalNumeric(coefficient, number))
		return false;

	const bool negative = number.is_negative();
	if (negative) {
		number = -number;
		out << '-';
	}
	if (number.is_equal(1)) {
		out << "\\pi";
		return true;
	}
	if (number.is_integer()) {
		out << number << "\\pi";
		return true;
	}
	if (number.numer().is_equal(1)) {
		out << "\\pi/" << number.denom();
		return true;
	}
	out << number.numer() << "\\pi/" << number.denom();
	return true;
}

// True when a product factor is a power with a negative numeric exponent, such
// as log(3)^(-1). Those factors are printed as a division instead of a
// negative power.
bool isNegativePowerFactor(const GiNaC::ex & factor) {
	if (!GiNaC::is_a<GiNaC::power>(factor))
		return false;
	if (!GiNaC::is_a<GiNaC::numeric>(factor.op(1)))
		return false;
	return GiNaC::ex_to<GiNaC::numeric>(factor.op(1)).is_negative();
}

void printSolutionFactor(std::ostream & out, const GiNaC::ex & factor) {
	const bool parenthesize = GiNaC::is_a<GiNaC::add>(factor);
	if (parenthesize)
		out << '(';
	printSolutionValue(out, factor);
	if (parenthesize)
		out << ')';
}

void printSolutionProduct(std::ostream & out, const GiNaC::ex & value) {
	if (printPiMultiple(out, value))
		return;

	std::size_t count = value.nops();
	GiNaC::ex coefficient(1);
	bool hasCoefficient = false;

	// GiNaC stores a product's numeric coefficient as its last operand.
	if (count > 0 && GiNaC::is_a<GiNaC::numeric>(value.op(count - 1))) {
		coefficient = value.op(count - 1);
		hasCoefficient = true;
		--count;
	}

	const bool negative = hasCoefficient
		&& GiNaC::ex_to<GiNaC::numeric>(coefficient).is_negative();
	if (negative)
		coefficient = -coefficient;

	std::vector<GiNaC::ex> numerator;
	std::vector<GiNaC::ex> denominator;
	for (std::size_t i = 0; i < count; ++i) {
		const GiNaC::ex & factor = value.op(i);
		if (isNegativePowerFactor(factor))
			denominator.push_back(
				GiNaC::pow(factor.op(0), -factor.op(1)));
		else
			numerator.push_back(factor);
	}

	if (negative)
		out << '-';

	bool wrote = false;
	if (hasCoefficient && !coefficient.is_equal(1)) {
		out << coefficient;
		wrote = true;
	}

	for (const GiNaC::ex & factor : numerator) {
		if (wrote)
			out << '*';
		printSolutionFactor(out, factor);
		wrote = true;
	}

	if (!denominator.empty()) {
		if (!wrote)
			out << '1';
		out << '/';
		for (std::size_t i = 0; i < denominator.size(); ++i) {
			if (i > 0)
				out << '*';
			printSolutionFactor(out, denominator[i]);
		}
		wrote = true;
	}

	if (!wrote)
		out << '1';
}

void printSolutionSum(std::ostream & out, const GiNaC::ex & value) {
	for (std::size_t i = 0; i < value.nops(); ++i) {
		const GiNaC::ex & term = value.op(i);
		const bool negative = isNegativeSolutionValue(term);
		if (i == 0) {
			if (negative)
				out << '-';
		} else {
			out << (negative ? " - " : " + ");
		}
		printSolutionValue(out, negative ? -term : term);
	}
}

bool isNegativeSolutionValue(const GiNaC::ex & value) {
	if (GiNaC::is_a<GiNaC::numeric>(value))
		return GiNaC::ex_to<GiNaC::numeric>(value).is_negative();
	if (GiNaC::is_a<GiNaC::mul>(value) && value.nops() > 0) {
		const GiNaC::ex & coefficient = value.op(value.nops() - 1);
		if (GiNaC::is_a<GiNaC::numeric>(coefficient))
			return GiNaC::ex_to<GiNaC::numeric>(coefficient).is_negative();
	}
	return false;
}

void printParameterCoefficient(std::ostream & out,
                               GiNaC::numeric coefficient, bool withPi) {
	const bool negative = coefficient.is_negative();
	if (negative) {
		coefficient = -coefficient;
		out << '-';
	}

	if (withPi) {
		if (coefficient.is_equal(1)) {
			out << "k\\pi";
			return;
		}
		if (coefficient.is_integer()) {
			out << coefficient << "k\\pi";
			return;
		}
		if (!coefficient.numer().is_equal(1))
			out << coefficient.numer();
		out << "k\\pi/" << coefficient.denom();
		return;
	}

	if (coefficient.is_equal(1)) {
		out << 'k';
		return;
	}
	if (coefficient.is_integer()) {
		out << coefficient << 'k';
		return;
	}
	if (!coefficient.numer().is_equal(1))
		out << coefficient.numer();
	out << "k/" << coefficient.denom();
}

// Prints the step coefficient times the reserved integer parameter.
void printFamilyStep(std::ostream & out, const GiNaC::ex & step) {
	GiNaC::numeric coefficient;
	const GiNaC::ex piRatio = (step / GiNaC::Pi).eval();
	if (rationalNumeric(piRatio, coefficient)) {
		printParameterCoefficient(out, coefficient, true);
		return;
	}
	if (rationalNumeric(step, coefficient)) {
		printParameterCoefficient(out, coefficient, false);
		return;
	}

	const bool parenthesize = solutionValueNeedsParens(step);
	if (parenthesize)
		out << '(';
	printSolutionValue(out, step);
	if (parenthesize)
		out << ')';
	out << 'k';
}

void printFamilyValue(std::ostream & out, const GiNaC::ex & base,
                      const GiNaC::ex & step) {
	if (!base.is_zero()) {
		const bool negative = isNegativeSolutionValue(base);
		if (negative)
			out << '-';
		printSolutionValue(out, negative ? -base : base);
		out << " + ";
	}
	printFamilyStep(out, step);
}

void printFamily(std::ostream & out, const SolutionSet & set,
                 const SolutionFamily & family) {
	printExpression(out, set.variable);
	out << " = ";
	printFamilyValue(out, family.base, family.step);
}

void printExclusion(std::ostream & out, const SolutionSet & set,
                    const Exclusion & exclusion) {
	printExpression(out, set.variable);
	out << " \\ne ";
	if (exclusion.step.is_zero()) {
		const bool negative = isNegativeSolutionValue(exclusion.base);
		if (negative)
			out << '-';
		printSolutionValue(out,
		                   negative ? -exclusion.base : exclusion.base);
		return;
	}
	printFamilyValue(out, exclusion.base, exclusion.step);
}

void printSolutionValue(std::ostream & out, const GiNaC::ex & value) {
	if (value.is_equal(GiNaC::Pi)) {
		out << "\\pi";
		return;
	}
	if (GiNaC::is_a<GiNaC::power>(value)) {
		printSolutionPower(out, value);
		return;
	}
	if (GiNaC::is_a<GiNaC::mul>(value)) {
		printSolutionProduct(out, value);
		return;
	}
	if (GiNaC::is_a<GiNaC::add>(value)) {
		printSolutionSum(out, value);
		return;
	}
	printExpression(out, value);
}

void printInterval(std::ostream & out, const SolutionSet & set,
                   const Interval & interval) {
	const GiNaC::ex & variable = set.variable;
	if (!interval.hasLower && !interval.hasUpper) {
		out << "0=0";
		return;
	}
	if (!interval.hasLower) {
		printExpression(out, variable);
		out << (interval.upperClosed ? " \\le " : " < ");
		printSolutionValue(out, interval.upper);
		return;
	}
	if (!interval.hasUpper) {
		printExpression(out, variable);
		out << (interval.lowerClosed ? " \\ge " : " > ");
		printSolutionValue(out, interval.lower);
		return;
	}
	printSolutionValue(out, interval.lower);
	out << (interval.lowerClosed ? " \\le " : " < ");
	printExpression(out, variable);
	out << (interval.upperClosed ? " \\le " : " < ");
	printSolutionValue(out, interval.upper);
}

} // namespace

// The endpoint selection needs the ordering and emptiness helpers above, so
// the members are defined here rather than inside the anonymous namespace.
Interval Interval::mergedWith(const Interval & other) const {
	Interval merged;

	if (!this->hasLower || !other.hasLower) {
		merged.hasLower = false;
	} else {
		const int order = compareIntervalValues(this->lower, other.lower);
		if (order < 0) {
			merged.hasLower = true;
			merged.lower = this->lower;
			merged.lowerClosed = this->lowerClosed;
		} else if (order > 0) {
			merged.hasLower = true;
			merged.lower = other.lower;
			merged.lowerClosed = other.lowerClosed;
		} else {
			merged.hasLower = true;
			merged.lower = this->lower;
			merged.lowerClosed = this->lowerClosed || other.lowerClosed;
		}
	}

	if (!this->hasUpper || !other.hasUpper) {
		merged.hasUpper = false;
	} else {
		const int order = compareIntervalValues(this->upper, other.upper);
		if (order > 0) {
			merged.hasUpper = true;
			merged.upper = this->upper;
			merged.upperClosed = this->upperClosed;
		} else if (order < 0) {
			merged.hasUpper = true;
			merged.upper = other.upper;
			merged.upperClosed = other.upperClosed;
		} else {
			merged.hasUpper = true;
			merged.upper = this->upper;
			merged.upperClosed = this->upperClosed || other.upperClosed;
		}
	}
	return merged;
}

bool Interval::intersectWith(const Interval & other, Interval & result) const {
	result = Interval{};

	if (!this->hasLower) {
		result.hasLower = other.hasLower;
		result.lower = other.lower;
		result.lowerClosed = other.lowerClosed;
	} else if (!other.hasLower) {
		result.hasLower = true;
		result.lower = this->lower;
		result.lowerClosed = this->lowerClosed;
	} else {
		const int order = compareIntervalValues(this->lower, other.lower);
		if (order > 0) {
			result.hasLower = true;
			result.lower = this->lower;
			result.lowerClosed = this->lowerClosed;
		} else if (order < 0) {
			result.hasLower = true;
			result.lower = other.lower;
			result.lowerClosed = other.lowerClosed;
		} else {
			result.hasLower = true;
			result.lower = this->lower;
			result.lowerClosed = this->lowerClosed && other.lowerClosed;
		}
	}

	if (!this->hasUpper) {
		result.hasUpper = other.hasUpper;
		result.upper = other.upper;
		result.upperClosed = other.upperClosed;
	} else if (!other.hasUpper) {
		result.hasUpper = true;
		result.upper = this->upper;
		result.upperClosed = this->upperClosed;
	} else {
		const int order = compareIntervalValues(this->upper, other.upper);
		if (order < 0) {
			result.hasUpper = true;
			result.upper = this->upper;
			result.upperClosed = this->upperClosed;
		} else if (order > 0) {
			result.hasUpper = true;
			result.upper = other.upper;
			result.upperClosed = other.upperClosed;
		} else {
			result.hasUpper = true;
			result.upper = this->upper;
			result.upperClosed = this->upperClosed && other.upperClosed;
		}
	}

	return !intervalIsEmpty(result);
}

EquationResult solveEquation(const GiNaC::ex & rawLhs, const GiNaC::ex & rawRhs,
	const std::vector<DomainRestriction> & extraRestrictions) {
	GiNaC::ex lhs = rawLhs.eval();
	GiNaC::ex rhs = rawRhs.eval();
	cancelCommonAdditiveTerms(lhs, rhs);

	const std::vector<GiNaC::symbol> freeVars = collectFreeVariables(lhs, rhs);
	if (freeVars.empty()) {
		if ((lhs - rhs).is_zero()) {
			// The sides cancelled to an Identity, but a raw Domain
			// restriction may still bind a variable (x/x = 1).
			std::vector<GiNaC::symbol> restrictionVars;
			for (const DomainRestriction & restriction : extraRestrictions)
				collectSymbols(restriction.expression, restrictionVars);
			if (restrictionVars.size() == 1)
				return solveUnivariate(lhs, rhs, restrictionVars[0],
				                       extraRestrictions);
			return Identity{};
		}
		return Contradiction{lhs, rhs};
	}
	if (freeVars.size() == 1)
		return solveUnivariate(lhs, rhs, freeVars[0], extraRestrictions);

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
		bool first = true;
		const auto separate = [&out, &first]() {
			if (!first)
				out << " or ";
			first = false;
		};
		for (const GiNaC::ex & solution : solutionSet->solutions) {
			separate();
			printExpression(out, solutionSet->variable);
			out << " = ";
			printSolutionValue(out, solution);
		}
		for (const Interval & interval : solutionSet->intervals) {
			separate();
			printInterval(out, *solutionSet, interval);
		}
		for (const SolutionFamily & family : solutionSet->families) {
			separate();
			printFamily(out, *solutionSet, family);
		}
		if (!solutionSet->exclusions.empty()) {
			if (!first)
				out << " and ";
			bool firstExclusion = true;
			for (const Exclusion & exclusion : solutionSet->exclusions) {
				if (!firstExclusion)
					out << " and ";
				printExclusion(out, *solutionSet, exclusion);
				firstExclusion = false;
			}
		}
		bool hasFamily = !solutionSet->families.empty();
		for (const Exclusion & exclusion : solutionSet->exclusions)
			hasFamily = hasFamily || !exclusion.step.is_zero();
		if (hasFamily)
			out << ", k \\in \\mathbb{Z}";
	}
}
