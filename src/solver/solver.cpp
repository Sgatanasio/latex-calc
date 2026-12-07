#include "solver.hpp"

#include "ast/tree.hpp"

#include <algorithm>
#include <cmath>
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

double approximateValue(const GiNaC::ex & value) {
	const GiNaC::ex evaluated = value.evalf();
	if (!GiNaC::is_a<GiNaC::numeric>(evaluated))
		return 0;
	return GiNaC::ex_to<GiNaC::numeric>(evaluated).to_double();
}

void sortAndDeduplicate(std::vector<GiNaC::ex> & roots) {
	std::vector<GiNaC::ex> unique;
	for (const GiNaC::ex & root : roots) {
		bool duplicate = false;
		for (const GiNaC::ex & existing : unique) {
			if (existing.is_equal(root)) {
				duplicate = true;
				break;
			}
		}
		if (!duplicate)
			unique.push_back(root);
	}

	std::stable_sort(unique.begin(), unique.end(),
		[](const GiNaC::ex & a, const GiNaC::ex & b) {
			return approximateValue(a) < approximateValue(b);
		});
	roots.swap(unique);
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

EquationResult solveUnivariate(const GiNaC::ex & lhs,
                             const GiNaC::ex & rhs,
                             const GiNaC::symbol & variable) {
	const GiNaC::ex polynomial = (lhs - rhs).expand();
	if (polynomial.is_zero())
		return Identity{};

	Polynomial info;
	std::vector<GiNaC::ex> roots;
	if (extractPolynomial(polynomial, variable, info)) {
		if (info.degree == 0)
			return Contradiction{GiNaC::ex(0), GiNaC::ex(1)};
		if (!solvePurePower(info, roots)
		    && !solveByFactoring(polynomial, variable, roots))
			return Relation{lhs, rhs};
	} else if (!solveByRationalSubstitution(lhs, rhs, variable, roots)
	           && !solveBySingleRadical(lhs, rhs, variable, roots)
	           && !solveConstantBaseExponential(lhs, rhs, variable, roots)) {
		return Relation{lhs, rhs};
	}

	sortAndDeduplicate(roots);
	if (roots.empty())
		return Contradiction{GiNaC::ex(0), GiNaC::ex(1)};
	return SolutionSet{variable, roots};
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
			out << (negative ? '-' : '+');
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

void printSolutionValue(std::ostream & out, const GiNaC::ex & value) {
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
				out << " or ";
			printExpression(out, solutionSet->variable);
			out << '=';
			printSolutionValue(out, solutionSet->solutions[i]);
		}
	}
}
