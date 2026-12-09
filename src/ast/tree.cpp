#include "tree.hpp"

#include <cln/cln.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

// floor, ceil, and round stay symbolic when their argument is not a number,
// so the solver can invert them. GiNaC has no built-in step functions, so each
// one is registered as an ordinary one-argument function.
unsigned floorSerial = GiNaC::function::register_new(
	GiNaC::function_options("floor", 1));
unsigned ceilSerial = GiNaC::function::register_new(
	GiNaC::function_options("ceil", 1));
unsigned roundSerial = GiNaC::function::register_new(
	GiNaC::function_options("round", 1));
// \mod stays symbolic when either operand is symbolic, so the solver can
// report a Relation instead of mistaking it for a numeric value.
unsigned modSerial = GiNaC::function::register_new(
	GiNaC::function_options("mod", 2));

GiNaC::ex stepFunction(const std::string & name, const GiNaC::ex & argument) {
	if (name == "floor")
		return GiNaC::function(floorSerial, argument);
	if (name == "ceil")
		return GiNaC::function(ceilSerial, argument);
	return GiNaC::function(roundSerial, argument);
}

// Exact floor of a real numeric. Non-rational reals (floats) go through CLN
// too, so the result is always an integer rather than a floating value.
GiNaC::numeric floorNumeric(const GiNaC::numeric & value) {
	if (value.is_integer())
		return value;
	if (!value.is_real())
		return GiNaC::numeric(std::floor(value.to_double()));
	const cln::cl_R real = cln::the<cln::cl_R>(value.to_cl_N());
	return GiNaC::numeric(cln::cl_N(cln::floor1(real)));
}

GiNaC::numeric ceilNumeric(const GiNaC::numeric & value) {
	return -floorNumeric(-value);
}

// std::round's rule: half away from zero.
GiNaC::numeric roundNumeric(const GiNaC::numeric & value) {
	const GiNaC::numeric half(1, 2);
	if (value.is_negative())
		return -floorNumeric(-value + half);
	return floorNumeric(value + half);
}

GiNaC::numeric parseDecimalLiteral(const std::string & literal) {
	const std::size_t expPos = literal.find_first_of("eE");
	const std::string mantissa = (expPos == std::string::npos)
		? literal
		: literal.substr(0, expPos);

	const std::size_t dotPos = mantissa.find('.');
	const std::string intPart = (dotPos == std::string::npos)
		? mantissa
		: mantissa.substr(0, dotPos);
	const std::string fracPart = (dotPos == std::string::npos)
		? std::string()
		: mantissa.substr(dotPos + 1);

	std::string digits = intPart + fracPart;
	const std::size_t firstNonZero = digits.find_first_not_of('0');
	if (firstNonZero == std::string::npos)
		return GiNaC::numeric(0);
	digits.erase(0, firstNonZero);

	const std::size_t lastNonZero = digits.find_last_not_of('0');
	const std::size_t trailingZeros = digits.size() - 1 - lastNonZero;
	digits.erase(lastNonZero + 1);

	long long exp10 = 0;
	if (expPos != std::string::npos) {
		std::size_t idx = expPos + 1;
		bool negExp = false;
		if (idx < literal.size() && (literal[idx] == '+' || literal[idx] == '-')) {
			negExp = (literal[idx] == '-');
			++idx;
		}
		for (; idx < literal.size(); ++idx) {
			if (exp10 > 100000000LL)
				throw std::overflow_error("decimal exponent out of range");
			exp10 = exp10 * 10 + (literal[idx] - '0');
		}
		if (negExp)
			exp10 = -exp10;
	}

	const long long netExp = exp10
		- static_cast<long long>(fracPart.size())
		+ static_cast<long long>(trailingZeros);

	if (netExp >= 0) {
		digits.append(static_cast<std::size_t>(netExp), '0');
		const cln::cl_I numerator(digits.c_str());
		return GiNaC::numeric(cln::cl_N(numerator));
	}

	const std::size_t denomZeros = static_cast<std::size_t>(-netExp);
	const std::string denomDigits = "1" + std::string(denomZeros, '0');
	const cln::cl_I numerator(digits.c_str());
	const cln::cl_I denominator(denomDigits.c_str());
	const cln::cl_RA rational = cln::cl_RA(numerator) / denominator;
	return GiNaC::numeric(cln::cl_N(rational));
}

void printTree(const ExpNode & node, std::ostream & out,
               const std::string & prefix, bool isLast, bool isRoot) {
	out << (isRoot ? "" : prefix + (isLast ? "└── " : "├── "));
	node.printLabel(out);
	out << '\n';

	const std::string childPrefix = isRoot
		? std::string()
		: prefix + (isLast ? "    " : "│   ");

	const std::vector<const ExpNode *> children = node.children();
	for (std::size_t i = 0; i < children.size(); ++i) {
		printTree(*children[i], out, childPrefix, i + 1 == children.size(), false);
	}
}

} // namespace

GiNaC::ex internedSymbol(const std::string & name) {
	static std::map<std::string, GiNaC::symbol> cache;
	std::map<std::string, GiNaC::symbol>::iterator it = cache.find(name);
	if (it == cache.end())
		it = cache.emplace(name, GiNaC::symbol(name)).first;
	return it->second;
}

// ---------------------------------------------------------------------------
// Expression printing with implicit multiplication
// ---------------------------------------------------------------------------

namespace {

// A printed expression plus the context needed to decide how it can be joined
// to the next factor without changing how the result is read.
struct PrintedExpr {
	std::string text;
	bool numeric = false;
	bool constant = false;
	bool function = false;
};

PrintedExpr printExpr(const GiNaC::ex & expression);

// True when a term of a sum is written with a leading minus sign.
bool isNegativeTerm(const GiNaC::ex & expression) {
	if (GiNaC::is_a<GiNaC::numeric>(expression))
		return GiNaC::ex_to<GiNaC::numeric>(expression).is_negative();
	if (GiNaC::is_a<GiNaC::mul>(expression) && expression.nops() > 0) {
		const GiNaC::ex & coefficient = expression.op(expression.nops() - 1);
		if (GiNaC::is_a<GiNaC::numeric>(coefficient))
			return GiNaC::ex_to<GiNaC::numeric>(coefficient).is_negative();
	}
	return false;
}

std::string toString(const GiNaC::ex & expression) {
	std::ostringstream out;
	out << expression;
	return out.str();
}

// True when a base needs parentheses under a power.
bool needsBaseParens(const GiNaC::ex & base) {
	if (GiNaC::is_a<GiNaC::add>(base) || GiNaC::is_a<GiNaC::mul>(base))
		return true;
	if (GiNaC::is_a<GiNaC::numeric>(base)) {
		const GiNaC::numeric & value = GiNaC::ex_to<GiNaC::numeric>(base);
		return value.is_negative() || (value.is_rational() && !value.is_integer());
	}
	return false;
}

// True when an exponent needs parentheses under a power.
bool needsExponentParens(const GiNaC::ex & exponent) {
	if (GiNaC::is_a<GiNaC::add>(exponent) || GiNaC::is_a<GiNaC::mul>(exponent))
		return true;
	if (GiNaC::is_a<GiNaC::numeric>(exponent)) {
		const GiNaC::numeric & value = GiNaC::ex_to<GiNaC::numeric>(exponent);
		return value.is_negative() || (value.is_rational() && !value.is_integer());
	}
	return false;
}

PrintedExpr printSum(const GiNaC::ex & expression) {
	struct SumTerm {
		bool numeric;
		bool negative;
		PrintedExpr printed;
	};

	std::vector<SumTerm> terms;
	terms.reserve(expression.nops());
	for (std::size_t i = 0; i < expression.nops(); ++i) {
		const GiNaC::ex & term = expression.op(i);
		const bool negative = isNegativeTerm(term);
		terms.push_back({
			GiNaC::is_a<GiNaC::numeric>(term),
			negative,
			printExpr(negative ? -term : term)
		});
	}

	// GiNaC orders non-numeric expairseq terms by ASLR-dependent hashes; sort
	// them deterministically while keeping any numeric constant term last.
	std::stable_sort(terms.begin(), terms.end(),
		[](const SumTerm & a, const SumTerm & b) {
			if (a.numeric != b.numeric)
				return !a.numeric;
			return a.printed.text < b.printed.text;
		});

	PrintedExpr result;
	for (std::size_t i = 0; i < terms.size(); ++i) {
		if (i == 0) {
			if (terms[i].negative)
				result.text += '-';
		} else {
			result.text += terms[i].negative ? '-' : '+';
		}
		result.text += terms[i].printed.text;
	}
	return result;
}

// Prints an expression as a factor of a product, parenthesizing sums.
PrintedExpr printFactor(const GiNaC::ex & expression) {
	PrintedExpr printed = printExpr(expression);
	if (GiNaC::is_a<GiNaC::add>(expression))
		printed.text = '(' + printed.text + ')';
	return printed;
}

PrintedExpr printPower(const GiNaC::ex & expression) {
	const GiNaC::ex & base = expression.op(0);
	const GiNaC::ex & exponent = expression.op(1);

	const PrintedExpr printedBase = printExpr(base);
	const PrintedExpr printedExponent = printExpr(exponent);

	PrintedExpr result;
	if (needsBaseParens(base))
		result.text += '(' + printedBase.text + ')';
	else
		result.text += printedBase.text;

	result.text += '^';
	if (needsExponentParens(exponent))
		result.text += '(' + printedExponent.text + ')';
	else
		result.text += printedExponent.text;

	return result;
}

PrintedExpr printProduct(const GiNaC::ex & expression) {
	std::size_t count = expression.nops();
	GiNaC::ex coefficient(1);
	bool hasCoefficient = false;

	// GiNaC stores a product's numeric coefficient as its last operand.
	if (count > 0 && GiNaC::is_a<GiNaC::numeric>(expression.op(count - 1))) {
		coefficient = expression.op(count - 1);
		hasCoefficient = true;
		--count;
	}

	bool negative = hasCoefficient
		&& GiNaC::ex_to<GiNaC::numeric>(coefficient).is_negative();
	if (negative)
		coefficient = -coefficient;

	std::vector<PrintedExpr> parts;
	if (hasCoefficient && !coefficient.is_equal(1)) {
		PrintedExpr printedCoefficient;
		printedCoefficient.text = toString(coefficient);
		printedCoefficient.numeric = true;
		parts.push_back(printedCoefficient);
	}
	std::vector<PrintedExpr> factors;
	factors.reserve(count);
	for (std::size_t i = 0; i < count; ++i)
		factors.push_back(printFactor(expression.op(i)));

	std::sort(factors.begin(), factors.end(),
		[](const PrintedExpr & a, const PrintedExpr & b) {
			return a.text < b.text;
		});
	parts.insert(parts.end(), factors.begin(), factors.end());

	PrintedExpr result;
	if (negative)
		result.text += '-';

	for (std::size_t i = 0; i < parts.size(); ++i) {
		if (i > 0) {
			const char left = parts[i - 1].text.back();
			const char right = parts[i].text.front();

			// Add an explicit '*' only where omitting it would merge tokens
			// or change the meaning of the expression.
			if (std::isalnum(static_cast<unsigned char>(left))
			    && std::isalnum(static_cast<unsigned char>(right))) {
				bool star = false;
				if (parts[i - 1].numeric)
					star = std::isdigit(static_cast<unsigned char>(right)) != 0;
				else if (parts[i].constant || parts[i].function
				         || parts[i - 1].constant)
					star = true;
				if (star)
					result.text += '*';
			}
		}
		result.text += parts[i].text;
	}

	return result;
}

PrintedExpr printExpr(const GiNaC::ex & expression) {
	if (GiNaC::is_a<GiNaC::add>(expression))
		return printSum(expression);

	if (GiNaC::is_a<GiNaC::mul>(expression))
		return printProduct(expression);

	if (GiNaC::is_a<GiNaC::power>(expression))
		return printPower(expression);

	if (GiNaC::is_a<GiNaC::symbol>(expression)) {
		PrintedExpr result;
		result.text = GiNaC::ex_to<GiNaC::symbol>(expression).get_name();
		return result;
	}

	if (GiNaC::is_a<GiNaC::constant>(expression)) {
		PrintedExpr result;
		result.text = GiNaC::ex_to<GiNaC::constant>(expression).get_name();
		result.constant = true;
		return result;
	}

	if (GiNaC::is_a<GiNaC::function>(expression)) {
		const GiNaC::function & function
			= GiNaC::ex_to<GiNaC::function>(expression);

		PrintedExpr result;
		result.text = function.get_name() + '(';
		for (std::size_t i = 0; i < function.nops(); ++i) {
			if (i > 0)
				result.text += ',';
			result.text += printExpr(function.op(i)).text;
		}
		result.text += ')';
		result.function = true;
		return result;
	}

	PrintedExpr result;
	result.text = toString(expression);
	result.numeric = GiNaC::is_a<GiNaC::numeric>(expression);
	return result;
}

} // namespace

void printExpression(std::ostream & out, const GiNaC::ex & expression) {
	out << printExpr(expression).text;
}

void ExpNode::printAST() const {
	printTree(*this, std::cout, "", true, true);
}

// ---------------------------------------------------------------------------
// Leaves
// ---------------------------------------------------------------------------

void NumNode::printLabel(std::ostream & out) const {
	out << this->_literal;
}

std::vector<const ExpNode *> NumNode::children() const {
	return {};
}

GiNaC::ex NumNode::evaluate() const {
	return parseDecimalLiteral(this->_literal);
}

void SymNode::printLabel(std::ostream & out) const {
	out << this->_name;
}

std::vector<const ExpNode *> SymNode::children() const {
	return {};
}

GiNaC::ex SymNode::evaluate() const {
	return internedSymbol(this->_name);
}

// ---------------------------------------------------------------------------
// Literal values (constants)
// ---------------------------------------------------------------------------

void LiteralNode::printLabel(std::ostream & out) const {
	out << this->_label;
}

std::vector<const ExpNode *> LiteralNode::children() const {
	return {};
}

GiNaC::ex LiteralNode::evaluate() const {
	return this->_value;
}

// ---------------------------------------------------------------------------
// Operator bases
// ---------------------------------------------------------------------------

void UnaryOpNode::printLabel(std::ostream & out) const {
	out << this->_label;
}

std::vector<const ExpNode *> UnaryOpNode::children() const {
	return {this->_arg.get()};
}

void BinaryOpNode::printLabel(std::ostream & out) const {
	out << this->_label;
}

std::vector<const ExpNode *> BinaryOpNode::children() const {
	return {this->_left.get(), this->_right.get()};
}

// Domain restrictions
// ---------------------------------------------------------------------------

void ExpNode::collectDomainRestrictions(
	std::vector<DomainRestriction> & out) const {
	for (const ExpNode * child : this->children())
		child->collectDomainRestrictions(out);
}

// ---------------------------------------------------------------------------
// Binary operators
// ---------------------------------------------------------------------------

GiNaC::ex PlusNode::evaluate() const {
	return this->_left->evaluate() + this->_right->evaluate();
}

GiNaC::ex MinusNode::evaluate() const {
	return this->_left->evaluate() - this->_right->evaluate();
}

GiNaC::ex TimesNode::evaluate() const {
	return this->_left->evaluate() * this->_right->evaluate();
}

void DivNode::collectDomainRestrictions(
	std::vector<DomainRestriction> & out) const {
	out.push_back({DomainRestriction::Kind::Nonzero,
	               this->_right->evaluate()});
	ExpNode::collectDomainRestrictions(out);
}

GiNaC::ex DivNode::evaluate() const {
	return this->_left->evaluate() / this->_right->evaluate();
}

void PowerNode::collectDomainRestrictions(
	std::vector<DomainRestriction> & out) const {
	const GiNaC::ex exponent = this->_right->evaluate();
	if (GiNaC::is_a<GiNaC::numeric>(exponent)) {
		const GiNaC::numeric & power
			= GiNaC::ex_to<GiNaC::numeric>(exponent);
		if (power.is_negative())
			out.push_back({DomainRestriction::Kind::Nonzero,
			               this->_left->evaluate()});
		if (!power.is_integer() && power.is_rational()
		    && power.denom().is_even())
			out.push_back({DomainRestriction::Kind::Nonnegative,
			               this->_left->evaluate()});
		if (!power.is_integer() && !power.is_rational())
			out.push_back({DomainRestriction::Kind::Positive,
			               this->_left->evaluate()});
	}
	ExpNode::collectDomainRestrictions(out);
}

GiNaC::ex PowerNode::evaluate() const {
	return GiNaC::pow(this->_left->evaluate(), this->_right->evaluate());
}

GiNaC::ex ModNode::evaluate() const {
	const GiNaC::ex left = this->_left->evaluate();
	const GiNaC::ex right = this->_right->evaluate();
	if (!GiNaC::is_a<GiNaC::numeric>(left)
	    || !GiNaC::is_a<GiNaC::numeric>(right))
		return GiNaC::function(modSerial, left, right);
	return GiNaC::mod(GiNaC::ex_to<GiNaC::numeric>(left),
	                  GiNaC::ex_to<GiNaC::numeric>(right));
}

// ---------------------------------------------------------------------------
// Unary operators
// ---------------------------------------------------------------------------

GiNaC::ex PercentNode::evaluate() const {
	return this->_arg->evaluate() / 100;
}

GiNaC::ex FactorialNode::evaluate() const {
	return GiNaC::factorial(this->_arg->evaluate());
}

GiNaC::ex UnaryMinusNode::evaluate() const {
	return -this->_arg->evaluate();
}

GiNaC::ex UnaryPlusNode::evaluate() const {
	return this->_arg->evaluate();
}

// ---------------------------------------------------------------------------
// Function calls
// ---------------------------------------------------------------------------

void CallNode::printLabel(std::ostream & out) const {
	out << this->_name;
}

std::vector<const ExpNode *> CallNode::children() const {
	std::vector<const ExpNode *> result;
	result.reserve(this->_args.size());
	for (std::size_t i = 0; i < this->_args.size(); ++i)
		result.push_back(this->_args[i].get());
	return result;
}

void CallNode::collectDomainRestrictions(
	std::vector<DomainRestriction> & out) const {
	if (!this->_args.empty()) {
		const GiNaC::ex argument = this->_args[0]->evaluate();
		if (this->_name == "log" || this->_name == "ln"
		    || this->_name == "log10" || this->_name == "log2") {
			out.push_back({DomainRestriction::Kind::Positive, argument});
		} else if (this->_name == "tan") {
			out.push_back({DomainRestriction::Kind::TanPole, argument});
		} else if (this->_name == "asin" || this->_name == "acos") {
			out.push_back({DomainRestriction::Kind::Nonnegative,
			               argument + 1});
			out.push_back({DomainRestriction::Kind::Nonnegative,
			               1 - argument});
		} else if (this->_name == "acosh") {
			out.push_back({DomainRestriction::Kind::Nonnegative,
			               argument - 1});
		} else if (this->_name == "atanh") {
			out.push_back({DomainRestriction::Kind::Positive,
			               argument + 1});
			out.push_back({DomainRestriction::Kind::Positive,
			               1 - argument});
		} else if (this->_name == "sqrt") {
			out.push_back({DomainRestriction::Kind::Nonnegative,
			               argument});
		}
	}
	ExpNode::collectDomainRestrictions(out);
}

GiNaC::ex CallNode::evaluate() const {
	std::vector<GiNaC::ex> args;
	args.reserve(this->_args.size());
	for (std::size_t i = 0; i < this->_args.size(); ++i)
		args.push_back(this->_args[i]->evaluate());

	if (this->_name == "sqrt")
		return GiNaC::sqrt(args[0]);
	if (this->_name == "cbrt")
		return GiNaC::pow(args[0], GiNaC::numeric(1, 3));
	if (this->_name == "exp")
		return GiNaC::exp(args[0]);

	if (this->_name == "log" || this->_name == "ln")
		return GiNaC::log(args[0]);
	// The base must stay symbolic. Passing a numeric would evaluate log(10)
	// to an inexact floating value and break exact solving.
	if (this->_name == "log10")
		return GiNaC::log(args[0]) / GiNaC::log(GiNaC::ex(10));
	if (this->_name == "log2")
		return GiNaC::log(args[0]) / GiNaC::log(GiNaC::ex(2));

	if (this->_name == "sin")
		return GiNaC::sin(args[0]);
	if (this->_name == "cos")
		return GiNaC::cos(args[0]);
	if (this->_name == "tan")
		return GiNaC::tan(args[0]);

	if (this->_name == "asin")
		return GiNaC::asin(args[0]);
	if (this->_name == "acos")
		return GiNaC::acos(args[0]);
	if (this->_name == "atan")
		return GiNaC::atan(args[0]);

	if (this->_name == "sinh")
		return GiNaC::sinh(args[0]);
	if (this->_name == "cosh")
		return GiNaC::cosh(args[0]);
	if (this->_name == "tanh")
		return GiNaC::tanh(args[0]);

	if (this->_name == "asinh")
		return GiNaC::asinh(args[0]);
	if (this->_name == "acosh")
		return GiNaC::acosh(args[0]);
	if (this->_name == "atanh")
		return GiNaC::atanh(args[0]);

	if (this->_name == "abs")
		return GiNaC::abs(args[0]);
	if (this->_name == "floor" || this->_name == "ceil"
	    || this->_name == "round") {
		if (!GiNaC::is_a<GiNaC::numeric>(args[0]))
			return stepFunction(this->_name, args[0]);
		const GiNaC::numeric & value
			= GiNaC::ex_to<GiNaC::numeric>(args[0]);
		if (this->_name == "floor")
			return floorNumeric(value);
		if (this->_name == "ceil")
			return ceilNumeric(value);
		return roundNumeric(value);
	}

	if (this->_name == "gcd")
		return GiNaC::gcd(args[0], args[1]);
	if (this->_name == "lcm")
		return GiNaC::lcm(args[0], args[1]);
	if (this->_name == "ncr")
		return GiNaC::binomial(args[0], args[1]);
	if (this->_name == "npr")
		return GiNaC::factorial(args[0])
			/ GiNaC::factorial(args[0] - args[1]);

	throw std::runtime_error("unknown function: " + this->_name);
}
