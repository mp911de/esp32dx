#include "tier.h"

#include <stdlib.h>
#include <string.h>

enum {
#define PASS(symbol) symbol,
#include "passes.def"
#undef PASS
	tier_none,
#define TIER(name, ...) tier_##name,
#include "tiers.def"
#undef TIER
};

static const int steps_none[] = {-1};
#define TIER(name, ...) static const int steps_##name[] = {__VA_ARGS__, -1};
#include "tiers.def"
#undef TIER

static const struct {
	const char* name;
	const int* steps;
} tiers[] = {
	{"none", steps_none},
#define TIER(name, ...) {#name, steps_##name},
#include "tiers.def"
#undef TIER
};

static Tier* tier_new(const char* name, size_t count) {
	const PassInfo** list = (const PassInfo**)calloc(count + 1, sizeof *list);
	Tier* tier = malloc(sizeof *tier);
	if (!list || !tier) {
		abort();
	}
	tier->name = name;
	tier->pass = list;
	return tier;
}

static size_t expand(size_t index, const PassInfo** list) {
	size_t count = 0;
	for (const int* step = tiers[index].steps; *step >= 0; step++) {
		if (*step < tier_none) {
			if (list) {
				list[count] = pass_list()[*step];
			}
			count++;
		} else {
			count +=
				expand((size_t)(*step - tier_none), list ? list + count : NULL);
		}
	}
	return count;
}

Tier* tier_find(const char* name) {
	for (size_t i = 0; i < sizeof tiers / sizeof *tiers; i++) {
		if (!strcmp(name, tiers[i].name)) {
			Tier* tier = tier_new(tiers[i].name, expand(i, NULL));
			expand(i, (const PassInfo**)tier->pass);
			return tier;
		}
	}
	return NULL;
}

Tier* tier_build(const char* names, char* error, size_t size) {
	size_t count = 1;
	for (const char* s = names; *s; s++) {
		count += *s == ',';
	}
	Tier* tier = tier_new(names, count);
	const PassInfo** list = (const PassInfo**)tier->pass;
	for (size_t i = 0; i < count; i++) {
		size_t length = strcspn(names, ",");
		list[i] = pass_find(names, length);
		if (!list[i]) {
			(void)snprintf(error, size, "unknown pass %.*s", (int)length,
						   names);
			tier_free(tier);
			return NULL;
		}
		names += length + 1;
	}
	return tier;
}

typedef struct {
	IrBlock* block;
	IrOp* op;
	int nblock;
} Snapshot;

static Snapshot snapshot(const Ir* ir) {
	size_t count = 0;
	for (int i = 0; i < ir->nblock; i++) {
		count += (size_t)ir->block[i].nop;
	}
	Snapshot copy = {malloc((size_t)ir->nblock * sizeof *copy.block + 1),
					 malloc(count * sizeof *copy.op + 1), ir->nblock};
	if (!copy.block || !copy.op) {
		abort();
	}
	IrOp* op = copy.op;
	for (int i = 0; i < ir->nblock; i++) {
		copy.block[i] = ir->block[i];
		memcpy(op, ir->block[i].op, (size_t)ir->block[i].nop * sizeof *op);
		op += ir->block[i].nop;
	}
	return copy;
}

static bool snapshot_matches_and_free(const Ir* ir, Snapshot copy) {
	bool same = copy.nblock == ir->nblock;
	const IrOp* op = copy.op;
	for (int i = 0; same && i < ir->nblock; i++) {
		const IrBlock *a = &copy.block[i], *b = &ir->block[i];
		same = a->key == b->key && a->next == b->next && a->kind == b->kind &&
			   a->icount == b->icount && a->proc == b->proc &&
			   a->seed == b->seed && a->nop == b->nop &&
			   !memcmp(op, b->op, (size_t)b->nop * sizeof *op);
		op += a->nop;
	}
	free(copy.block);
	free(copy.op);
	return same;
}

static bool needs_real_mode(const PassInfo* pass) {
	for (const int* step = steps_loops; *step >= 0; step++) {
		if (pass_list()[*step] == pass) {
			return true;
		}
	}
	return false;
}

bool pass_run_if_supported(const PassInfo* pass, Ir* ir, unsigned* matches,
						   char* error, size_t size) {
	return (ir_has_segments(ir->addressing) && needs_real_mode(pass)) ||
		   pass->run(ir, matches, error, size);
}

bool pass_run_checked(const PassInfo* pass, Ir* ir, FILE* report, char* error,
					  size_t size) {
	char detail[400] = "failed";
	unsigned matches = 0, before = count_real_ops(ir);
	bool reports = pass->kind == PASS_REPORT;
	Snapshot copy = reports ? snapshot(ir) : (Snapshot){0};
	bool succeeded =
		pass_run_if_supported(pass, ir, &matches, detail, sizeof detail);
	bool kept = !reports || snapshot_matches_and_free(ir, copy);
	if (!succeeded || !ir_validate(ir, detail, sizeof detail)) {
		(void)snprintf(error, size, "pass %s: %s", pass->name, detail);
		return false;
	}
	if (!kept) {
		(void)snprintf(error, size, "pass %s: a reporting pass changed the IR",
					   pass->name);
		return false;
	}
	if (report) {
		(void)fprintf(report, "pass %s matches %u ops %u %u\n", pass->name,
					  matches, before, count_real_ops(ir));
	}
	return true;
}

void tier_free(Tier* tier) {
	if (!tier) {
		return;
	}
	free((void*)tier->pass);
	free(tier);
}
