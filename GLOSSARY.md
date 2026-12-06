# latex-calc

A symbolic calculator that accepts LaTeX-style mathematical input and prints the simplest form of each statement.

## Language

**Expression**:
A mathematical value built from numbers, **Variables**, constants, operators, and function calls. An Expression evaluates to a simplified value.

**Equation**:
A **Statement** asserting equality between exactly two **Expressions**, written with one `=`. An Equation is not an Expression and cannot appear inside one.
_Avoid_: Formula, equality

**Statement**:
One complete unit of input, ended by a newline or `;`. A Statement is either an **Expression** or an **Equation**.

**Variable**:
A named symbol, such as `x`, that stands for an unknown value. A Variable is never bound by solving.
_Avoid_: Unknown, parameter

**Free variable**:
A **Variable** that remains distinct after a **Statement** is simplified.

**Domain**:
The set of values for which an **Expression** is defined. A candidate **Root** outside the Domain is not a **Solution**.

**Solve**:
To rewrite an **Equation** with exactly one **Free variable** as its **Solution set**.

**Solution**:
An equality that gives the exact value of the **Free variable** of a solved **Equation**. A solved Equation may have several Solutions.
_Avoid_: Answer

**Solution family**:
An infinite set of **Solutions** described by an integer parameter, such as all values differing by a fixed period.

**Root**:
A value that makes an **Equation** true. A **Solution** pairs a **Variable** with one of its Roots.

**Extraneous root**:
A **Root** produced by a solving transformation that is not a **Root** of the original **Equation**.

**Solution set**:
The complete set of **Roots** of an **Equation**. A Solution set may contain **Solutions**, **Solution families**, **Intervals**, and **Exclusions**.

**Interval**:
A continuous range of real values, open or closed at each end and possibly unbounded.

**Inequality**:
A relation that compares an **Expression** to a value, such as `x < 1`, `x \ge 0`, or `x \ne 1`. Inequalities appear in **Solution sets**, not as input **Statements**.

**Exclusion**:
A value or **Solution family** removed from an otherwise complete **Solution set**.

**Relation**:
A simplified **Equation** that is not solved, typically because it has two or more **Free variables**. A Relation keeps both sides.
_Avoid_: Formula

**Identity**:
An **Equation** that holds for every value in its **Domain**, so its two sides simplify to the same **Expression**.

**Contradiction**:
An **Equation** that holds for no value in its **Domain**.

**Simplest form**:
The result printed for a **Statement**: a simplified **Expression**, a **Solution set**, a **Relation**, an **Identity**, or a **Contradiction**.
_Avoid_: Reduced form, answer
