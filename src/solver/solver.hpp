#ifndef SOLVER_HPP_
#define SOLVER_HPP_

#include <ginac/ginac.h>

#include <ostream>
#include <variant>
#include <vector>

struct Identity {};

struct Contradiction {
	GiNaC::ex lhs;
	GiNaC::ex rhs;
};

struct Relation {
	GiNaC::ex lhs;
	GiNaC::ex rhs;
};

// Exact real solutions for a one-variable equation. An empty set is reported
// as a Contradiction instead, so `solutions` always holds at least one value.
struct SolutionSet {
	GiNaC::symbol variable;
	std::vector<GiNaC::ex> solutions;
};

using EquationResult = std::variant<Identity, Contradiction, Relation, SolutionSet>;

// Simplifies both sides of an equation, cancels common additive terms,
// and dispatches on the number of remaining free variables.
EquationResult solveEquation(const GiNaC::ex & lhs, const GiNaC::ex & rhs);

// Prints an EquationResult in simplest form.
void printEquationResult(std::ostream & out, const EquationResult & result);

#endif
