#ifndef BART_TIER_H
#define BART_TIER_H

#include <stdio.h>

#include "pass.h"

typedef struct {
	const char* name;
	const PassInfo* const* pass;
} Tier;

const PassInfo* const* pass_list(void);
const PassInfo* pass_find(const char* name, size_t length);

Tier* tier_find(const char* name);
Tier* tier_build(const char* names, char* error, size_t size);
bool pass_run_if_supported(const PassInfo* pass, Ir* ir, unsigned* matches,
						   char* error, size_t size);
bool pass_run_checked(const PassInfo* pass, Ir* ir, FILE* report, char* error,
					  size_t size);
void tier_free(Tier* tier);

#endif
