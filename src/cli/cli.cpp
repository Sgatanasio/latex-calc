#include "cli.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

#include "table/init.hpp"

namespace {

struct Example {
	std::string input;
	std::string output;
};

struct Topic {
	std::string name;
	std::string summary;
	void (*print)();
};

std::string padRight(const std::string & text, std::size_t width) {
	return text + std::string(width - std::min(width, text.size()), ' ');
}

// Prints "input => output" lines. tests/run.sh evaluates every one of them.
void printExamples(const std::vector<Example> & examples) {
	std::size_t width = 0;
	for (const Example & example : examples)
		width = std::max(width, example.input.size());
	std::cout << "\nExamples:\n";
	for (const Example & example : examples)
		std::cout << "  " << padRight(example.input, width)
			<< " => " << example.output << "\n";
}

// Prints the documented entries of a symbol table array, each followed by
// the other names that share its token.
template <std::size_t N>
void printEntries(const SymbolEntry (&entries)[N]) {
	std::size_t width = 0;
	for (const SymbolEntry & entry : entries)
		width = std::max(width, entry.usage.size());
	for (const SymbolEntry & entry : entries) {
		if (entry.description.empty())
			continue;
		std::cout << "  " << padRight(entry.usage, width) << "  "
			<< entry.description;
		for (const SymbolEntry & alias : entries)
			if (alias.token == entry.token && alias.name != entry.name)
				std::cout << " (also " << alias.name << ")";
		std::cout << "\n";
	}
}

void printEquations() {
	std::cout <<
R"(Equation solving

An Equation is two Expressions joined by one =. When exactly one Free variable
remains after simplifying, it is solved exactly over the real numbers.

Supported Equations:
  polynomials      linear, quadratic, and factorable higher degrees
  rational         denominators are cleared, extraneous roots rejected
  radicals         roots and rational powers
  exponentials     constant bases, such as 2^x=8
  functions        logarithmic, trigonometric, hyperbolic, and inverses
  absolute value   \abs(x) or |x|
  step functions   \floor, \ceil, and \round equal to a constant

Results:
  x = 2 or x = 3        every Solution
  x = 2k\pi, k \in ...  a Solution family, one Solution per integer k
  2 \le x < 3           an Interval of Solutions
  x \ne 0               every value except an Exclusion
  0=0                   an Identity, always true
  0=1, 1=2, ...         a Contradiction, no real Solution
  x+y=3                 a Relation: several Free variables, or no method applies
)";
	printExamples({
		{"x^2-5x+6=0", "x = 2 or x = 3"},
		{"1/(x-1)=2", "x = 3/2"},
		{"\\sqrt{x}=x-2", "x = 4"},
		{"2^x=8", "x = 3"},
		{"\\sin(2x)=1", "x = \\pi/4 + k\\pi, k \\in \\mathbb{Z}"},
		{"|x-1|=2", "x = -1 or x = 3"},
		{"\\floor(x)=2", "2 \\le x < 3"},
		{"1/x=1/x", "x \\ne 0"},
		{"x+1=x+2", "1=2"},
		{"x+y=3", "x+y=3"},
	});
}

void printFunctions() {
	std::cout << "Predefined functions\n\n"
		"Arguments need (), [], or {}: write \\sin(x), not \\sin x.\n\n"
		"Functions:\n";
	printEntries(functions);
	std::cout << "\nConstants and units:\n";
	printEntries(constants);
	printExamples({
		{"\\sin(30deg)", "1/2"},
		{"\\ln(\\e^2)", "2"},
		{"\\cbrt{8}", "2"},
		{"10 \\mod 3", "1"},
		{"\\gcd(12, 18)", "6"},
		{"\\ncr(5, 2)", "10"},
	});
}

void printNotation() {
	std::cout <<
R"(Notation

Statements:
  newline or ;     ends a Statement; the last one needs it too
  % at line start  comment

Numbers and Variables:
  2, 0.5, 1.5e3    decimals are kept as exact fractions
  x, speed         a Variable is a run of letters, so xy is one Variable
                   and x y is x times y

Operators:
  + - * /          arithmetic
  2x, 2(x+1)       implicit multiplication
  ^ or **          power, right-associative; group exponents as x^{n+1}
  x%               percent, x/100
  n!               factorial
  x \mod y         remainder

Grouping:
  () [] {}         interchangeable, but must match
  |x|              absolute value

Not supported: \frac, \cdot, \left, \right, and \sqrt[n]{x}. Write a/b, a*b,
plain brackets, and x^{1/n} instead. Unknown commands are read as Variables,
not reported as errors.
)";
	printExamples({
		{"0.1+0.2", "3/10"},
		{"3x^2+2x^2", "5x^2"},
		{"2(x+1)", "2x+2"},
		{"2^3^2", "512"},
		{"200*15%", "30"},
		{"5!", "120"},
		{"|-3|", "3"},
	});
}

const std::vector<Topic> topics = {
	{"equations", "what can be solved and how to read the results", printEquations},
	{"functions", "predefined functions, constants, and units", printFunctions},
	{"notation", "how to write numbers, operators, and Statements", printNotation},
};

void printOverview() {
	std::cout <<
R"(latex-calc - a symbolic calculator for LaTeX-style math

Reads Statements from standard input and prints the simplest form of each one.
Expressions are simplified exactly; Equations are solved.

Usage:
  latex-calc               evaluate Statements from standard input
  latex-calc help [topic]  show this help, or the help for a topic
  latex-calc -h, --help    show this help

Topics:
)";
	std::size_t width = 0;
	for (const Topic & topic : topics)
		width = std::max(width, topic.name.size());
	for (const Topic & topic : topics)
		std::cout << "  " << padRight(topic.name, width) << "  "
			<< topic.summary << "\n";
	std::cout <<
R"(
Example:
  $ echo 'x^2-5x+6=0' | latex-calc
  x = 2 or x = 3
)";
}

int usageError(const std::string & message) {
	std::cerr << "latex-calc: " << message
		<< "\nTry 'latex-calc help'." << std::endl;
	return 2;
}

} // namespace

int runCommand(int argc, char ** argv) {
	const std::vector<std::string> args(argv + 1, argv + argc);
	const std::string & command = args.front();
	const bool isHelp = command == "help";

	if (!isHelp && command != "-h" && command != "--help")
		return usageError("unknown argument '" + command + "'");
	if (args.size() > (isHelp ? 2u : 1u))
		return usageError("too many arguments");

	if (args.size() == 1) {
		printOverview();
		return 0;
	}
	std::string names;
	for (const Topic & topic : topics) {
		if (topic.name == args[1]) {
			topic.print();
			return 0;
		}
		names += (names.empty() ? "" : ", ") + topic.name;
	}
	return usageError("unknown topic '" + args[1] + "' (topics: " + names + ")");
}

void printInteractiveHint() {
	if (isatty(STDIN_FILENO))
		std::cerr << "latex-calc: type a Statement and press Enter, Ctrl-D to quit. "
			"See 'latex-calc help' for features." << std::endl;
}
