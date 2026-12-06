#include "solver.hpp"

#include "ast/tree.hpp"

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
