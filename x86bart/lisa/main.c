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

static bool standard(const char* path) { return !strcmp(path, "-"); }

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

static int run(const Cli* cli, const Tier* tier, Ir* ir, const char* input,
			   const char* output, const char* report, long base,
			   bool verbose) {
	char error[512];
	Publish p = {0};
	if (!publish_open(&p, report)) {
		return cli_fail(cli, report, strerror(errno));
	}
	const char* file = input;
	bool done = true;
	for (const PassInfo* const* at = tier->pass; done && *at; at++) {
		double since = cli_clock();
		done = pass_apply(*at, ir, p.file, error, sizeof error);
		if (done) {
			char what[128];
			(void)snprintf(what, sizeof what, "pass %s", (*at)->name);
			cli_step(cli, verbose, what, since);
		}
	}
	done =
		done && (base < 0 || ir_fill(ir, (unsigned)base, error, sizeof error));
	if (done && fflush(p.file)) {
		(void)snprintf(error, sizeof error, "%s", strerror(errno));
		file = report;
		done = false;
	}
	if (done) {
		double since = cli_clock();
		file = output;
		(void)snprintf(error, sizeof error, "cannot write");
		done = standard(output) ? ir_print(ir, stdout)
								: ir_write(ir, output, error, sizeof error);
		if (done) {
			cli_step(cli, verbose, output, since);
		}
	}
	double since = cli_clock();
	bool closed = publish_close(&p, done);
	if (!done) {
		return cli_fail(cli, file, error);
	}
	if (!closed) {
		return cli_fail(cli, report, "cannot write");
	}
	cli_step(cli, verbose, report, since);
	return 0;
}

static int improve(int argc, char** argv) {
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
	if (status >= 0) {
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
	if (!output && (!name || standard(input))) {
		return cli_fail(&cli, input, "-o is required");
	}
	if (!report && output && standard(output)) {
		return cli_fail(&cli, input, "standard output needs --report");
	}
	if (report && standard(report)) {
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
		if (!cli_name(named, sizeof named, input, true, suffix)) {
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
		ir = ir_read(standard(input) ? "/dev/stdin" : input, error,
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
	return argc == 2 && !strcmp(argv[1], "each") ? cli_batch(argv[0], improve)
												 : improve(argc, argv);
}
