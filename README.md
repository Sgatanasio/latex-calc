# latex-calc

A symbolic calculator that accepts LaTeX-style mathematical input and prints
the simplest form of each statement.

```sh
make
echo 'x^2-5x+6=0' | bin/latex-calc   # x = 2 or x = 3
```

Run `bin/latex-calc help` for an overview, or `bin/latex-calc help <topic>` for
`equations`, `functions`, or `notation`.
