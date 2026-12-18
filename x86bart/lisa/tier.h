#ifndef BART_TIER_H
#define BART_TIER_H

#include "ir.h"

typedef bool (*Pass)(Ir *ir, char *error, size_t size);

typedef struct {
    const Pass *passes;
} Tier;

const Tier *tier_find(const char *number);
bool tier_apply(const Tier *tier, Ir *ir, char *error, size_t size);

#endif
