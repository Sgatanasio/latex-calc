#ifndef CLI_HPP_
#define CLI_HPP_

// Runs the command given on the command line (everything except evaluating
// standard input) and returns the process exit code: 0 on success, 2 on a
// usage error. Requires argc > 1.
int runCommand(int argc, char ** argv);

// Tells an interactive user how to start. Prints nothing when standard input
// is not a terminal, so piped use stays clean.
void printInteractiveHint();

#endif
