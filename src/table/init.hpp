#ifndef INIT_HPP_
#define INIT_HPP_

#include <string>

#include "parser.tab.h"
#include "table.hpp"

// An entry without a description is either an alias of the documented entry
// with the same token or plain punctuation.
struct SymbolEntry {
	std::string name;
	int token;
	std::string usage = "";
	std::string description = "";
};


// Funciones matemáticas
static SymbolEntry functions[] = {
	// Notación LaTeX (comandos con backslash)
	{"\\mod", MOD, "x \\mod y", "remainder of x divided by y"},

	{"\\sqrt", SQRT, "\\sqrt{x}", "square root"},
	{"\\cbrt", CBRT, "\\cbrt{x}", "cube root"},
	{"\\exp", EXP, "\\exp(x)", "exponential, \\e^x"},

	{"\\log", LOG, "\\log(x)", "natural logarithm, same as \\ln"},
	{"\\log10", LOG10, "\\log10(x)", "base-10 logarithm"},
	{"\\log2", LOG2, "\\log2(x)", "base-2 logarithm"},
	{"\\ln", LN, "\\ln(x)", "natural logarithm"},

	{"\\sin", SIN, "\\sin(x)", "sine, x in radians"},
	{"\\cos", COS, "\\cos(x)", "cosine, x in radians"},
	{"\\tan", TAN, "\\tan(x)", "tangent, x in radians"},
	{"\\arcsin", ARCSIN, "\\arcsin(x)", "inverse sine"},
	{"\\asin", ARCSIN},
	{"\\arccos", ARCCOS, "\\arccos(x)", "inverse cosine"},
	{"\\acos", ARCCOS},
	{"\\arctan", ARCTAN, "\\arctan(x)", "inverse tangent"},
	{"\\atan", ARCTAN},

	{"\\sinh", SINH, "\\sinh(x)", "hyperbolic sine"},
	{"\\cosh", COSH, "\\cosh(x)", "hyperbolic cosine"},
	{"\\tanh", TANH, "\\tanh(x)", "hyperbolic tangent"},
	{"\\arcsinh", ARCSINH, "\\arcsinh(x)", "inverse hyperbolic sine"},
	{"\\asinh", ARCSINH},
	{"\\arccosh", ARCCOSH, "\\arccosh(x)", "inverse hyperbolic cosine"},
	{"\\acosh", ARCCOSH},
	{"\\arctanh", ARCTANH, "\\arctanh(x)", "inverse hyperbolic tangent"},
	{"\\atanh", ARCTANH},

	{"\\abs", ABS, "\\abs(x)", "absolute value, same as |x|"},
	{"\\floor", FLOOR, "\\floor(x)", "round down to an integer"},
	{"\\ceil", CEIL, "\\ceil(x)", "round up to an integer"},
	{"\\round", ROUND, "\\round(x)", "round to the nearest integer, halves away from zero"},
	{"\\gcd", GCD, "\\gcd(a, b)", "greatest common divisor"},
	{"\\lcm", LCM, "\\lcm(a, b)", "least common multiple"},
	{"\\ncr", NCR, "\\ncr(n, r)", "combinations of r items out of n"},
	{"\\npr", NPR, "\\npr(n, r)", "permutations of r items out of n"},
};

// Constantes
static SymbolEntry constants[] = {
	{"\\pi", PI, "\\pi", "ratio of circumference to diameter"},
	{"\\e", E, "\\e", "base of the natural logarithm (plain e is a Variable)"},
	{"\\ans", ANS, "\\ans", "reserved name; does not recall the previous result"},

	// Unidades de ángulo
	{"deg", DEG, "30deg", "degrees, converts to radians"},
	{"rad", RAD, "2rad", "radians"},
};

// Símbolos de agrupación, separación y asignación
static SymbolEntry symbols[] = {
	{"(", LPAREN},
	{")", RPAREN},
	{"[", LBRACKET},
	{"]", RBRACKET},
	{"{", LBRACE},
	{"}", RBRACE},
	{"|", BAR},
	{",", COMMA},
	{";", STMT_END},
	{"=", EQUAL},
};


void init(SymbolTable &t);

#endif
