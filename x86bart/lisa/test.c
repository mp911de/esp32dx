#include <criterion/criterion.h>
#include <criterion/new/assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "tier.h"

#define PASS(symbol) extern const PassInfo symbol;
#include "passes.def"
#undef PASS

static char* text(const char* path) {
	FILE* file = fopen(path, "rb");
	cr_assert(file, "cannot open %s", path);
	cr_assert(eq(int, fseek(file, 0, SEEK_END), 0));
	long length = ftell(file);
	cr_assert(length >= 0);
	cr_assert(eq(int, fseek(file, 0, SEEK_SET), 0));
	char* bytes = calloc((size_t)length + 1, 1);
	cr_assert(bytes);
	cr_assert(fread(bytes, 1, (size_t)length, file) == (size_t)length);
	(void)fclose(file);
	return bytes;
}

static void fixture(char* path, size_t size, const PassInfo* pass,
					const char* kind) {
	(void)snprintf(path, size, "%s/%s.%s.ir", LISA_FIXTURES, pass->name, kind);
}

static unsigned apply(const PassInfo* pass, const char* source,
					  const char* target) {
	char error[512] = "failed";
	Ir* ir = ir_read(source, error, sizeof error);
	cr_assert(ir, "%s", error);
	unsigned matches = 0;
	cr_assert(pass->run(ir, &matches, error, sizeof error), "%s: %s",
			  pass->name, error);
	cr_assert(ir_validate(ir, error, sizeof error), "%s: %s", pass->name,
			  error);
	cr_assert(ir_write(ir, target, error, sizeof error), "%s", error);
	ir_free(ir);
	return matches;
}

static void output(const PassInfo* pass) {
	char in[512], expected[512], actual[512];
	fixture(in, sizeof in, pass, "in");
	fixture(expected, sizeof expected, pass,
			pass->kind == PASS_CHANGE ? "out" : "in");
	(void)snprintf(actual, sizeof actual, "%s.output.ir", pass->name);
	cr_assert(gt(uint, apply(pass, in, actual), 0));
	char *got = text(actual), *want = text(expected);
	cr_assert(eq(str, got, want));
	free(got);
	free(want);
}

static void idempotent(const PassInfo* pass) {
	char in[512], first[512], second[512];
	cr_assert(eq(int, pass->kind, PASS_CHANGE));
	fixture(in, sizeof in, pass, "in");
	(void)snprintf(first, sizeof first, "%s.first.ir", pass->name);
	(void)snprintf(second, sizeof second, "%s.second.ir", pass->name);
	apply(pass, in, first);
	cr_assert(eq(uint, apply(pass, first, second), 0));
}

static void negative(const PassInfo* pass) {
	char miss[512], actual[512];
	fixture(miss, sizeof miss, pass, "miss");
	(void)snprintf(actual, sizeof actual, "%s.negative.ir", pass->name);
	cr_assert(eq(uint, apply(pass, miss, actual), 0));
	char *got = text(actual), *want = text(miss);
	cr_assert(eq(str, got, want));
	free(got);
	free(want);
}

#define PASS(symbol)                            \
	Test(symbol, output) { output(&(symbol)); } \
	Test(symbol, negative) { negative(&(symbol)); }
#include "passes.def"
#undef PASS

#define CHANGE(symbol) \
	Test(symbol, idempotent) { idempotent(&(symbol)); }
#include "changes.def"
#undef CHANGE

static Ir* parsed(const char* bytes, char* error, size_t size) {
	const char* path = "cle.in.ir";
	FILE* file = fopen(path, "wb");
	cr_assert(file);
	cr_assert(ge(int, fputs(bytes, file), 0));
	cr_assert(eq(int, fclose(file), 0));
	return ir_read(path, error, size);
}

#define CLE_TAIL "range 20000 20010\nreloc_exits 0\nblocks 0\n"

Test(ir, cle) {
	const char* const good[] = {
		"bart-ir 1\ncle 0000beef\n" CLE_TAIL,
		"bart-ir 2\nbase 2000\ncle 0000beef\n" CLE_TAIL,
	};
	char error[512];
	for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
		Ir* ir = parsed(good[i], error, sizeof error);
		cr_assert(ir, "%s", error);
		cr_assert(ir->has_cle);
		cr_assert(eq(u32, ir->cle_crc, 0xbeef));
		cr_assert(ir_write(ir, "cle.out.ir", error, sizeof error), "%s", error);
		char* got = text("cle.out.ir");
		cr_assert(eq(str, got, (char*)good[i]));
		free(got);
		ir_free(ir);
	}
	const char* const bad[] = {
		"bart-ir 1\ncle beef\n" CLE_TAIL,
		"bart-ir 1\ncle 0000beefs\n" CLE_TAIL,
		"bart-ir 1\ncle 0000beef\ncle 0000beef\n" CLE_TAIL,
		"bart-ir 2\ncle 0000beef\nbase 2000\n" CLE_TAIL,
	};
	for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
		cr_assert(not(parsed(bad[i], error, sizeof error)));
	}
}
