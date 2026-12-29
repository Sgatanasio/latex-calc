#include "cli/cli.hpp"
#include "table/table.hpp"
#include "table/init.hpp"

SymbolTable table;

int main(int argc, char ** argv){
	if(argc > 1)
		return runCommand(argc, argv);

	init(table);
	printInteractiveHint();
	return yyparse() != 0;
}
