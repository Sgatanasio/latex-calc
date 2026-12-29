# Pending tests

Tests for Systems, written before the feature. They are not part of `make test`
and fail until their ticket is implemented.

| Ticket                        | Unit tests                   | Fixtures                                   |
| ----------------------------- | ---------------------------- | ------------------------------------------ |
| Linear System                 | `unit/linear_test.cpp`       | `systems_linear`                           |
| Errors                        | none, this is input handling | `systems_errors`, `systems_error_eof`      |
| Undetermined variables        | `unit/undetermined_test.cpp` | `systems_undetermined`                     |
| Polynomial Systems            | `unit/polynomial_test.cpp`   | `systems_polynomial`                       |
| Case splits and restrictions  | `unit/case_splits_test.cpp`  | `systems_case_splits`                      |
| Substitution                  | `unit/substitution_test.cpp` | `systems_substitution`                     |
| Periodic Solutions            | `unit/periodic_test.cpp`     | `systems_periodic`                         |
| Interval Solutions            | `unit/intervals_test.cpp`    | `systems_intervals`                        |

When implementing a ticket, `git mv` its fixtures to `tests/fixtures/` and its
unit tests to `tests/unit/`. The first ticket also moves
`unit/system_test_support.hpp` and makes `make test` build and run `tests/unit/`
with GoogleTest. The unit tests target the interface in `src/solver/system.hpp`.
Delete this directory once it is empty.
