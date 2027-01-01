#include <criterion/criterion.h>
#include <criterion/new/assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tier.h"

#define PASS(symbol) extern const PassInfo symbol;
#include "passes.def"
#undef PASS

static char* read_file(const char* path) {
	FILE* file = fopen(path, "rb");
	cr_expect(file, "cannot open %s", path);
	if (!file) {
		return NULL;
	}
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

static void fixture_path(char* path, size_t size, const PassInfo* pass,
						 const char* kind) {
	(void)snprintf(path, size, "%s/%s.%s.ir", LISA_FIXTURES, pass->name, kind);
}

static void expect_same_files(const char* actual, const char* expected) {
	char *got = read_file(actual), *want = read_file(expected);
	cr_expect(got && want && !strcmp(got, want), "%s differs from %s", actual,
			  expected);
	free(got);
	free(want);
}

static int apply(const PassInfo* pass, const char* source, const char* target) {
	char error[512] = "failed";
	unsigned matches = 0;
	Ir* ir = ir_read(source, error, sizeof error);
	bool done =
		ir && pass_run_if_supported(pass, ir, &matches, error, sizeof error) &&
		ir_validate(ir, error, sizeof error) &&
		ir_write(ir, target, error, sizeof error);
	cr_expect(done, "%s: %s: %s", pass->name, source, error);
	ir_free(ir);
	return done ? (int)matches : -1;
}

static void output(const PassInfo* pass) {
	char in[512], expected[512], actual[512];
	fixture_path(in, sizeof in, pass, "in");
	fixture_path(expected, sizeof expected, pass,
				 pass->kind == PASS_CHANGE ? "out" : "in");
	(void)snprintf(actual, sizeof actual, "%s.output.ir", pass->name);
	int matches = apply(pass, in, actual);
	cr_expect(gt(int, matches, 0), "%s", pass->name);
	if (matches >= 0) {
		expect_same_files(actual, expected);
	}
}

static void idempotent(const PassInfo* pass) {
	char in[512], first[512], second[512];
	fixture_path(in, sizeof in, pass, "in");
	(void)snprintf(first, sizeof first, "%s.first.ir", pass->name);
	(void)snprintf(second, sizeof second, "%s.second.ir", pass->name);
	if (apply(pass, in, first) >= 0) {
		cr_expect(eq(int, apply(pass, first, second), 0), "%s", pass->name);
	}
}

static void unchanged(const PassInfo* pass, const char* kind) {
	char in[512], actual[512];
	fixture_path(in, sizeof in, pass, kind);
	(void)snprintf(actual, sizeof actual, "%s.%s.output.ir", pass->name, kind);
	int matches = apply(pass, in, actual);
	cr_expect(eq(int, matches, 0), "%s", pass->name);
	if (matches >= 0) {
		expect_same_files(actual, in);
	}
}

static void negative(const PassInfo* pass) { unchanged(pass, "miss"); }

Test(tier, loops_leaves_segments_alone) {
	Tier* tier = tier_find("loops");
	cr_assert(tier);
	for (const PassInfo* const* pass = tier->pass; *pass; pass++) {
		unchanged(*pass, "segments");
	}
	tier_free(tier);
}

static Ir* apply_tier(Ir* ir, const char* name) {
	char error[512] = "failed";
	Tier* tier = tier_find(name);
	cr_assert(ir && tier);
	for (const PassInfo* const* pass = tier->pass; *pass; pass++) {
		cr_assert(pass_run_checked(*pass, ir, NULL, error, sizeof error), "%s",
				  error);
	}
	tier_free(tier);
	return ir;
}

Test(tier, built_moves_survive_loops) {
	char path[512], error[512];
	fixture_path(path, sizeof path, &pass_idiom_built_moves, "in");
	Ir* late = ir_read(path, error, sizeof error);
	Ir* early = ir_read(path, error, sizeof error);
	(void)apply_tier(apply_tier(late, "loops"), "built");
	(void)apply_tier(apply_tier(early, "built"), "loops");
	cr_expect(not(block_has_op(&late->block[0], IR_OP_BUILT)));
	cr_expect(eq(int, early->block[0].op[0].code, IR_OP_BUILT));
	cr_expect(eq(int, early->block[0].op[1].code, IR_OP_BUILT));
	ir_free(late);
	ir_free(early);
}

static Ir* parse(const char* path, const char* source, char* error,
				 size_t size) {
	FILE* file = fopen(path, "wb");
	cr_assert(file);
	cr_assert(ge(int, fputs(source, file), 0));
	cr_assert(eq(int, fclose(file), 0));
	return ir_read(path, error, size);
}

static void round_trip(IrOpcode code, const char* want) {
	const char* name = ir_forms[code].name;
	char error[512] = "failed", in[64], out[64];
	(void)snprintf(in, sizeof in, "%s.in.ir", name);
	(void)snprintf(out, sizeof out, "%s.output.ir", name);
	Ir* ir = parse(in, want, error, sizeof error);
	cr_assert(ir, "%s", error);
	cr_assert(block_has_op(&ir->block[0], code));
	cr_assert(ir_write(ir, out, error, sizeof error), "%s", error);
	ir_free(ir);
	char* got = read_file(out);
	cr_assert(eq(str, got, (char*)want));
	free(got);
}

Test(ir, count) {
	round_trip(IR_OP_COUNT,
			   "bart-ir 1\nrange 10000 20000\nreloc_exits 0\n"
			   "block 10000100 code 10000110 0 0 0\n  count 12\n"
			   "  insn 100 0\n  jump 10000110\nend\nblocks 1\n");
}

#define BUILT(move)                                     \
	"bart-ir 1\nrange 10000 20000\nreloc_exits 0\n"     \
	"block 10000100 code 10000110 0 0 0\n  built " move \
	"\n"                                                \
	"  insn 100 0\n  jump 10000110\nend\nblocks 1\n"

Test(ir, built) {
	round_trip(IR_OP_BUILT, BUILT("1 3 16 448a0000 2 8s %eax %esi %ds_base"));
}

Test(ir, built_rejects_a_bad_move) {
	static const char* const bad[] = {
		BUILT("2 3 16 448a0000 2 8s %eax %esi %ds_base"),
		BUILT("1 9 16 448a0000 2 8s %eax %esi %ds_base"),
		BUILT("1 3 32 448a0000 2 8s %eax %esi %ds_base"),
		BUILT("1 3 16 448a0000 2 8u %eax %esi %ds_base"),
		BUILT("1 3 16 448a0000 2 8s %esi %esi %ds_base"),
		BUILT("1 3 16 448a0000 2 8s %eax %eax %ds_base"),
		BUILT("1 3 16 448a0000 2 8s %eax $5 %ds_base"),
		BUILT("1 3 16 448a0000 2 8s %eax %esi %edi")};
	for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
		char error[512] = "failed";
		cr_assert(not(parse("built.bad.ir", bad[i], error, sizeof error)));
	}
}

#define COVERS(first, last)                                        \
	"bart-ir 2\nbase 2000\nrange 20000 30000\nreloc_exits 0\n"     \
	"block 20000100 code 20000110 1 0 0\n  covers " first " " last \
	"\n"                                                           \
	"  insn 100 0\n  jump 20000110!\nend\nblocks 1\n"

Test(ir, covers) { round_trip(IR_OP_COVERS, COVERS("20000200!", "20000210!")); }

Test(ir, covers_moves_with_the_program) {
	char error[512] = "failed";
	Ir* ir = parse("covers.move.ir", COVERS("20000200!", "20000210!"), error,
				   sizeof error);
	cr_assert(ir, "%s", error);
	cr_assert(ir_bind_base(ir, 0x3000, error, sizeof error), "%s", error);
	cr_assert(eq(u64, ir->block[0].op[0].args[0].value, 0x30000200));
	cr_assert(eq(u64, ir->block[0].op[0].args[1].value, 0x30000210));
	ir_free(ir);
}

Test(ir, built_code_stays_where_it_is) {
	char error[512] = "failed";
	Ir* ir = parse("built.move.ir",
				   "bart-ir 2\nbase 2000\nrange 20000 30000\nreloc_exits 0\n"
				   "block 20000100 code 20000110 1 0 0\n"
				   "  insn 100 0\n  jump ffff0000!\nend\n"
				   "block ffff0000 code ffff0001 1 0 0\n"
				   "  insn 0 0\n  jump ffff0000!\nend\nblocks 2\n",
				   error, sizeof error);
	cr_assert(ir, "%s", error);
	cr_assert(ir_bind_base(ir, 0x3000, error, sizeof error), "%s", error);
	cr_assert(eq(u32, ir->block[0].key, 0x30000100));
	cr_assert(eq(u32, ir->block[1].key, IR_BUILT));
	cr_assert(eq(u32, ir->block[1].next, IR_BUILT + 1));
	for (int i = 0; i < 2; i++) {
		cr_assert(eq(u64, ir->block[i].op[1].args[0].value, IR_BUILT));
	}
	ir_free(ir);
}

Test(ir, covers_rejects_a_bad_range) {
	static const char* const bad[] = {
		COVERS("20000210!", "20000200!"), COVERS("20000200!", "20000200!"),
		COVERS("20000200!", "20010210!"), COVERS("20000200", "20000210"),
		COVERS("1fff0000!", "1fff0010!")};
	for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
		char error[512] = "failed";
		cr_assert(not(parse("covers.bad.ir", bad[i], error, sizeof error)));
	}
}

#define SEGMENTS(op)                                       \
	"bart-ir 1\nsegments 1\nrange 0 1000\nreloc_exits 0\n" \
	"block 00010100 code 00010110 1 0 0\n" op              \
	"  insn 100 0\n  jump 00010110\nend\nblocks 1\n"

Test(ir, covers_rejects_segments) {
	char error[512] = "failed";
	Ir* ir = parse("covers.segments.ir", SEGMENTS(""), error, sizeof error);
	cr_assert(ir, "%s", error);
	ir_free(ir);
	cr_assert(not(parse("covers.segments.ir",
						SEGMENTS("  covers 00010200 00010210\n"), error,
						sizeof error)));
}

static void each(void (*check)(const PassInfo*), bool changes_only) {
	static const PassInfo* const all[] = {
#define PASS(symbol) &(symbol),
#include "passes.def"
#undef PASS
	};
	const char* only = getenv("LISA_PASS");
	unsigned checked = 0;
	for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
		if ((only && strcmp(only, all[i]->name) != 0) ||
			(changes_only && all[i]->kind != PASS_CHANGE)) {
			continue;
		}
		check(all[i]);
		checked++;
	}
	cr_assert(gt(uint, checked, 0));
}

Test(passes, output) { each(output, false); }
Test(passes, negative) { each(negative, false); }
Test(passes, idempotent) { each(idempotent, true); }

#define CLE_TAIL "range 20000 20010\nreloc_exits 0\nblocks 0\n"

Test(ir, cle) {
	const char* const good[] = {
		"bart-ir 1\ncle 0000beef\n" CLE_TAIL,
		"bart-ir 2\nbase 2000\ncle 0000beef\n" CLE_TAIL,
	};
	char error[512];
	for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
		Ir* ir = parse("cle.in.ir", good[i], error, sizeof error);
		cr_assert(ir, "%s", error);
		cr_assert(ir->has_cle);
		cr_assert(eq(u32, ir->cle_crc, 0xbeef));
		cr_assert(ir_write(ir, "cle.out.ir", error, sizeof error), "%s", error);
		char* got = read_file("cle.out.ir");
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
		cr_assert(not(parse("cle.in.ir", bad[i], error, sizeof error)));
	}
}
