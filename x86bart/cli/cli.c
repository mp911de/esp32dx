#include "cli.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static int usage(const Cli* cli) {
	(void)fprintf(stderr, "Usage: %s\nTry '%s --help'.\n", cli->usage,
				  cli->tool);
	return CLI_EXIT_ERROR;
}

static int argument_error(const Cli* cli, const char* what, const char* arg) {
	(void)fprintf(stderr, "%s: %s %s\n", cli->tool, what, arg);
	return CLI_EXIT_ERROR;
}

static const CliOption* find(const Cli* cli, const char* arg, size_t length) {
	for (const CliOption* o = cli->option; o && o->name; o++) {
		if (strlen(o->name) == length && !strncmp(o->name, arg, length)) {
			return o;
		}
	}
	return NULL;
}

int cli_parse(const Cli* cli, int argc, char** argv) {
	if (argc < 2) {
		return usage(cli);
	}
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--help")) {
			(void)printf("Usage: %s\n\n%s", cli->usage, cli->help);
			return CLI_EXIT_SUCCESS;
		}
	}
	int inputs = 0;
	bool plain = false;
	for (int i = 1; i < argc; i++) {
		const char* arg = argv[i];
		if (!plain && !strcmp(arg, "--")) {
			plain = true;
			continue;
		}
		if (plain || arg[0] != '-' || !arg[1]) {
			if (inputs == cli->inputs) {
				return argument_error(cli, "unexpected argument", arg);
			}
			cli->input[inputs++] = arg;
			continue;
		}
		const char* equals = arg[1] == '-' ? strchr(arg, '=') : NULL;
		const CliOption* o =
			find(cli, arg, equals ? (size_t)(equals - arg) : strlen(arg));
		if (!o || (equals && !o->value)) {
			return argument_error(cli, "unknown option", arg);
		}
		if (o->flag) {
			if (*o->flag) {
				return argument_error(cli, "option given twice:", o->name);
			}
			*o->flag = true;
		}
		if (!o->value) {
			continue;
		}
		if (*o->value) {
			return argument_error(cli, "option given twice:", o->name);
		}
		if (!equals && i + 1 == argc) {
			return argument_error(cli, "option needs a value:", o->name);
		}
		*o->value = equals ? equals + 1 : argv[++i];
	}
	if (inputs != cli->inputs) {
		return usage(cli);
	}
	return CLI_CONTINUE;
}

bool cli_output_name(char* out, size_t size, const char* input, bool replace,
			  const char* suffix) {
	const char* slash = strrchr(input, '/');
	const char* base = slash ? slash + 1 : input;
	const char* dot = replace ? strrchr(base, '.') : NULL;
	size_t stem = dot && dot != base ? (size_t)(dot - base) : strlen(base);
	int length = snprintf(out, size, "%.*s%s", (int)stem, base, suffix);
	return stem && length > 0 && (size_t)length < size;
}

int cli_fail(const Cli* cli, const char* file, const char* reason) {
	(void)fprintf(stderr, "%s: %s: %s\n", cli->tool, file, reason);
	return 1;
}

double cli_clock(void) {
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

void cli_report_elapsed(const Cli* cli, bool verbose, const char* what, double since) {
	if (verbose) {
		(void)fprintf(stderr, "%s: %s %.2f s\n", cli->tool, what,
					  cli_clock() - since);
	}
}

int cli_batch(char* tool, int (*run)(int argc, char** argv)) {
	char line[8192];
	while (fgets(line, sizeof line, stdin)) {
		char *argv[16] = {tool}, *end = strchr(line, '\n');
		int argc = 1;
		if (!end) {
			return 2;
		}
		*end = 0;
		for (char* at = line; at && argc < 15; argc++) {
			argv[argc] = strsep(&at, "\t");
		}
		printf("= %d\n", run(argc, argv));
		(void)fflush(stdout);
	}
	return 0;
}
