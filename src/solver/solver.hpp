#ifndef SOLVER_HPP_
#define SOLVER_HPP_

#include <ginac/ginac.h>

#include <ostream>
#include <variant>
#include <vector>

#include "ast/tree.hpp"

struct Identity {};

struct Contradiction {
	GiNaC::ex lhs;
	GiNaC::ex rhs;
};

struct Relation {
	GiNaC::ex lhs;
	GiNaC::ex rhs;
};

// An infinite arithmetic family base + step*k, where k ranges over the
// integers. The reserved parameter symbol is internal to the solver.
struct SolutionFamily {
	GiNaC::ex base;
	GiNaC::ex step;
};

// A continuous range of real values. An end without a value is unbounded;
// lowerClosed and upperClosed say whether a finite end is included.
struct Interval {
	bool hasLower = false;
	GiNaC::ex lower;
	bool lowerClosed = false;
	bool hasUpper = false;
	GiNaC::ex upper;
	bool upperClosed = false;

	// The smallest range containing both ranges.
	Interval mergedWith(const Interval & other) const;

	// Intersects two ranges. Returns false when the intersection is empty,
	// in which case `result` is left empty.
	bool intersectWith(const Interval & other, Interval & result) const;
};

// A value or Solution family removed from an otherwise complete Solution set.
// A zero step removes only the single value `base`.
struct Exclusion {
	GiNaC::ex base;
	GiNaC::ex step;
};

// Exact real solutions for a one-variable equation. An empty set is reported
// as a Contradiction instead, so a SolutionSet always holds at least one
// finite value, family, interval, or Exclusion.
struct SolutionSet {
	explicit SolutionSet(const GiNaC::symbol & variable)
		: variable(variable) {}

	GiNaC::symbol variable;
	std::vector<GiNaC::ex> solutions;
	std::vector<SolutionFamily> families;
	std::vector<Interval> intervals;
	std::vector<Exclusion> exclusions;
};

using EquationResult = std::variant<Identity, Contradiction, Relation, SolutionSet>;

// Simplifies both sides of an equation, cancels common additive terms,
// and dispatches on the number of remaining free variables.
// `extraRestrictions` are Domain restrictions collected from the raw input
// tree before evaluation could cancel them away.
EquationResult solveEquation(const GiNaC::ex & lhs, const GiNaC::ex & rhs,
	const std::vector<DomainRestriction> & extraRestrictions);

// Prints an EquationResult in simplest form.
void printEquationResult(std::ostream & out, const EquationResult & result);

#endif
