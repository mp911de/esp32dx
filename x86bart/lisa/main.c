#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../cle/publish.h"
#include "../cli/cli.h"
#include "tier.h"

static const char help[] =
	"Apply a Tier, or a list of Passes, to Translation IR.\n"
	"\n"
	"  -o FILE          write the Translation IR to FILE, defaults to "
	"FILE.<tier>.ir\n"
	"  --tier NAME      Tier from lisa/tiers.def, none applies no Pass, 0 "
	"means none\n"
	"  --passes LIST    apply the Passes in LIST, in that order, and no Tier.\n"
	"                   LIST is Pass names with commas between them.\n"
	"  --report FILE    write the report to FILE\n"
	"  -v               print each Pass, how long it took, and the files "
	"written\n"
	"  --help           print this help\n";

static bool is_standard_stream(const char* path) { return !strcmp(path, "-"); }

static bool same_file(const char* a, const char* b) {
	struct stat x, y;
	return !strcmp(a, b) || (!stat(a, &x) && !stat(b, &y) &&
							 x.st_dev == y.st_dev && x.st_ino == y.st_ino);
}

static bool report_name(char* out, size_t size, const char* output) {
	size_t stem = strlen(output);
	if (stem > 3 && !strcmp(output + stem - 3, ".ir")) {
		stem -= 3;
	}
	int length = snprintf(out, size, "%.*s.report.txt", (int)stem, output);
	return length > 0 && (size_t)length < size;
}

static bool apply_passes(const Cli* cli, const Tier* tier, Ir* ir, FILE* report,
						 char* error, size_t size, bool verbose) {
	for (const PassInfo* const* at = tier->pass; *at; at++) {
		double since = cli_clock();
		if (!pass_run_checked(*at, ir, report, error, size)) {
			return false;
		}
		char what[128];
		(void)snprintf(what, sizeof what, "pass %s", (*at)->name);
		cli_report_elapsed(cli, verbose, what, since);
	}
	return true;
}

static bool flush_report(FILE* report, char* error, size_t size) {
	if (fflush(report)) {
		(void)snprintf(error, size, "%s", strerror(errno));
		return false;
	}
	return true;
}

static bool write_output(const Cli* cli, const Ir* ir, const char* output,
						 char* error, size_t size, bool verbose) {
	double since = cli_clock();
	(void)snprintf(error, size, "cannot write");
	if (!(is_standard_stream(output) ? ir_print(ir, stdout)
									 : ir_write(ir, output, error, size))) {
		return false;
	}
	cli_report_elapsed(cli, verbose, output, since);
	return true;
}

static int run(const Cli* cli, const Tier* tier, Ir* ir, const char* input,
			   const char* output, const char* report, long base,
			   bool verbose) {
	char error[512];
	Publish p = {0};
	if (!publish_open(&p, report)) {
		return cli_fail(cli, report, strerror(errno));
	}
	enum {
		APPLY_PASSES,
		BIND_BASE,
		FLUSH_REPORT,
		WRITE_OUTPUT,
		PUBLISH_REPORT,
		FINISHED
	} step = APPLY_PASSES;
	const char* const file[] = {[APPLY_PASSES] = input,
								[BIND_BASE] = input,
								[FLUSH_REPORT] = report,
								[WRITE_OUTPUT] = output,
								[PUBLISH_REPORT] = report};
	if (apply_passes(cli, tier, ir, p.file, error, sizeof error, verbose)) {
		step = BIND_BASE;
	}
	if (step == BIND_BASE &&
		(base < 0 || ir_bind_base(ir, (unsigned)base, error, sizeof error))) {
		step = FLUSH_REPORT;
	}
	if (step == FLUSH_REPORT && flush_report(p.file, error, sizeof error)) {
		step = WRITE_OUTPUT;
	}
	if (step == WRITE_OUTPUT &&
		write_output(cli, ir, output, error, sizeof error, verbose)) {
		step = PUBLISH_REPORT;
	}
	double since = cli_clock();
	if (publish_close(&p, step == PUBLISH_REPORT)) {
		step = FINISHED;
	} else if (step == PUBLISH_REPORT) {
		(void)snprintf(error, sizeof error, "cannot write");
	}
	if (step != FINISHED) {
		return cli_fail(cli, file[step], error);
	}
	cli_report_elapsed(cli, verbose, report, since);
	return 0;
}

static int run_command(int argc, char** argv) {
	const char *input = NULL, *output = NULL, *name = NULL, *passes = NULL;
	const char *report = NULL, *segment = NULL;
	bool verbose = false;
	const CliOption options[] = {
		{"-o", &output, NULL},       {"--tier", &name, NULL},
		{"--passes", &passes, NULL}, {"--report", &report, NULL},
		{"--base", &segment, NULL},  {"-v", NULL, &verbose},
		{NULL, NULL, NULL},
	};
	const Cli cli = {"lisa", "lisa [options] FILE.ir", help, options, &input,
					 1};
	int status = cli_parse(&cli, argc, argv);
	if (status != CLI_CONTINUE) {
		return status;
	}
	char error[512];
	long base = -1;
	if (segment) {
		char* end = NULL;
		unsigned long value = strtoul(segment, &end, 0);
		if (!*segment || *end || value > 0xffff) {
			(void)snprintf(error, sizeof error, "bad segment %s", segment);
			return cli_fail(&cli, input, error);
		}
		base = (long)value;
	}
	if (name && passes) {
		return cli_fail(&cli, input, "--tier and --passes exclude each other");
	}
	if (!output && (!name || is_standard_stream(input))) {
		return cli_fail(&cli, input, "-o is required");
	}
	if (!report && output && is_standard_stream(output)) {
		return cli_fail(&cli, input, "standard output needs --report");
	}
	if (report && is_standard_stream(report)) {
		return cli_fail(&cli, input, "the report cannot go to standard output");
	}
	if (name && !strcmp(name, "0")) {
		name = "none";
	}
	(void)snprintf(error, sizeof error, "unknown tier %s", name ? name : "");
	Tier* tier = passes ? tier_build(passes, error, sizeof error)
						: tier_find(name ? name : "none");
	if (!tier) {
		return cli_fail(&cli, input, error);
	}
	char named[4096], reported[4096], suffix[128];
	const char* reason = NULL;
	if (!output) {
		(void)snprintf(suffix, sizeof suffix, ".%s.ir", name);
		output = named;
		if (!cli_output_name(named, sizeof named, input, true, suffix)) {
			reason = "cannot name the output";
		}
	}
	if (!reason && !report) {
		report = reported;
		if (!report_name(reported, sizeof reported, output)) {
			reason = "cannot name the report";
		}
	}
	if (!reason && (same_file(report, input) || same_file(report, output))) {
		reason = "the report has the name of the input or the output";
	}
	Ir* ir = NULL;
	if (!reason) {
		ir = ir_read(is_standard_stream(input) ? "/dev/stdin" : input, error,
					 sizeof error);
		reason = ir ? NULL : error;
	}
	status = reason ? cli_fail(&cli, input, reason)
					: run(&cli, tier, ir, input, output, report, base, verbose);
	ir_free(ir);
	tier_free(tier);
	return status;
}

int main(int argc, char** argv) {
	return argc == 2 && !strcmp(argv[1], "each")
			   ? cli_batch(argv[0], run_command)
			   : run_command(argc, argv);
}
