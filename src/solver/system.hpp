#ifndef SYSTEM_HPP_
#define SYSTEM_HPP_

#include <ginac/ginac.h>

#include <ostream>
#include <utility>
#include <variant>
#include <vector>

#include "ast/tree.hpp"
#include "solver/solver.hpp"

// One Equation of a System. `restrictions` are the Domain restrictions
// collected from the raw input tree before evaluation could cancel them away.
struct SystemEquation {
	GiNaC::ex lhs;
	GiNaC::ex rhs;
	std::vector<DomainRestriction> restrictions;
};

// One Solution of a System. All of its parts hold together.
struct SystemSolution {
	// Determined variables in alphabetical order. A value may refer to
	// Undetermined variables and to `parameters`.
	std::vector<std::pair<GiNaC::symbol, GiNaC::ex>> values;

	// Independent integer parameters of a Solution family, in print order.
	std::vector<GiNaC::symbol> parameters;

	// At most one entry per restricted Undetermined variable, in alphabetical
	// order. Only `intervals` and `exclusions` are used. Unrestricted
	// Undetermined variables have no entry.
	std::vector<SolutionSet> restrictions;
};

// The complete Solution set of a System. It is never empty: a System without
// Solutions is a Contradiction.
struct SystemSolutionSet {
	std::vector<SystemSolution> solutions;
};

// A System that could not be solved exactly and completely: its Equations as
// entered, each simplified.
struct SystemRelations {
	std::vector<Relation> relations;
};

using SystemResult = std::variant<Identity, Contradiction, SystemRelations,
	SystemSolutionSet>;

// Solves a non-empty System exactly over the reals. See
// docs/adr/0001-exact-or-unsolved-systems.md.
SystemResult solveSystem(const std::vector<SystemEquation> & equations);

// Prints a SystemResult in simplest form, on one line without a line break.
void printSystemResult(std::ostream & out, const SystemResult & result);

#endif
