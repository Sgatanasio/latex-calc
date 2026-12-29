# latex-calc

A symbolic calculator that accepts LaTeX-style mathematical input and prints the simplest form of each statement.

## Language

**Expression**:
A mathematical value built from numbers, **Variables**, constants, operators, and function calls. An Expression evaluates to a simplified value.

**Equation**:
A **Statement** asserting equality between exactly two **Expressions**, written with one `=`. An Equation is not an Expression and cannot appear inside one.
_Avoid_: Formula, equality

**System**:
A collection of one or more **Equations** that must all hold at once.
_Avoid_: Equation set, simultaneous equations

**Statement**:
One complete unit of input, ended by a newline or `;`. A Statement is an **Expression**, an **Equation**, or a **Command**.

**Command**:
A **Statement** that controls a **System** rather than stating mathematics.

**Variable**:
A named symbol, such as `x`, that stands for an unknown value. A Variable is never bound by solving.
_Avoid_: Unknown, parameter

**Free variable**:
A **Variable** that remains distinct after a **Statement** is simplified.

**Domain**:
The set of values for which an **Expression** is defined. A candidate **Root** outside the Domain is not a **Solution**.

**Solve**:
To rewrite an **Equation** with exactly one **Free variable**, or a **System**, as its **Solution set**.

**Solution**:
For an **Equation**, an equality that gives the exact value of its **Free variable**. For a **System**, one equality for every **Determined variable**, all holding together. Either may have several Solutions.
_Avoid_: Answer

**Determined variable**:
A **Variable** of a **System** whose value a **Solution** gives, either exactly or in terms of **Undetermined variables**.

**Undetermined variable**:
A **Variable** of a **System** that the **Equations** leave free to vary, so that other Variables are expressed in terms of it. Its values may still be restricted by an **Inequality** or **Interval**, and different **Solutions** of one System may leave different Variables undetermined.
_Avoid_: Parameter, free variable

**Solution family**:
An infinite set of **Solutions** described by an integer parameter, such as all values differing by a fixed period. In a **System**, a Solution family may have several independent integer parameters.

**Root**:
A value that makes an **Equation** true. A **Solution** pairs a **Variable** with one of its Roots.

**Extraneous root**:
A **Root** produced by a solving transformation that is not a **Root** of the original **Equation**.

**Solution set**:
The complete set of **Roots** of an **Equation**, or of **Solutions** of a **System**. A Solution set may contain **Solutions**, **Solution families**, **Intervals**, and **Exclusions**.

**Interval**:
A continuous range of real values, open or closed at each end and possibly unbounded.

**Inequality**:
A relation that compares an **Expression** to a value, such as `x < 1`, `x \ge 0`, or `x \ne 1`. Inequalities appear in **Solution sets**, not as input **Statements**.

**Exclusion**:
A value or **Solution family** removed from an otherwise complete **Solution set**.

**Relation**:
A simplified **Equation** that is not solved, typically because it has two or more **Free variables**. A Relation keeps both sides. A **System** that is not solved becomes one Relation per **Equation**.
_Avoid_: Formula

**Identity**:
An **Equation** that holds for every value in its **Domain**, so its two sides simplify to the same **Expression**. A **System** is an Identity when all of its Equations are.

**Contradiction**:
An **Equation** that holds for no value in its **Domain**, or a **System** whose **Equations** never all hold at once.

**Simplest form**:
The result printed for an **Expression**, **Equation**, or **System**: a simplified Expression, a **Solution set**, one or more **Relations**, an **Identity**, or a **Contradiction**.
_Avoid_: Reduced form, answer
