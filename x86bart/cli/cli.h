#ifndef BART_CLI_H
#define BART_CLI_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
	const char* name;
	const char** value;
	bool* flag;
} CliOption;

typedef struct {
	const char *tool, *usage, *help;
	const CliOption* option;
	const char** input;
	int inputs;
} Cli;

enum { CLI_CONTINUE = -1, CLI_EXIT_SUCCESS = 0, CLI_EXIT_ERROR = 1 };

int cli_parse(const Cli* cli, int argc, char** argv);
bool cli_output_name(char* out, size_t size, const char* input, bool replace,
			  const char* suffix);
int cli_fail(const Cli* cli, const char* file, const char* reason);
int cli_batch(char* tool, int (*run)(int argc, char** argv));
double cli_clock(void);
void cli_report_elapsed(const Cli* cli, bool verbose, const char* what, double since);

#endif
