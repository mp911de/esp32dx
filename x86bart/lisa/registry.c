#include <string.h>

#include "tier.h"

#define PASS(symbol) extern const PassInfo symbol;
#include "passes.def"
#undef PASS

const PassInfo* const* pass_list(void) {
#define PASS(symbol) &(symbol),
	static const PassInfo* const passes[] = {
#include "passes.def"
		NULL};
#undef PASS
	return passes;
}

const PassInfo* pass_find(const char* name, size_t length) {
	for (const PassInfo* const* pass = pass_list(); *pass; pass++) {
		if (strlen((*pass)->name) == length &&
			!strncmp((*pass)->name, name, length)) {
			return *pass;
		}
	}
	return NULL;
}
