#include <stdio.h>
#include <string.h>
#include "tier.h"

static const Pass none[] = { NULL };

static const Tier tiers[] = {
    { none },
};

const Tier *tier_find(const char *number)
{
    for (size_t i = 0; i < sizeof tiers / sizeof *tiers; i++) {
        char name[24];
        snprintf(name, sizeof name, "%zu", i);
        if (!strcmp(number, name)) return &tiers[i];
    }
    return NULL;
}

bool tier_apply(const Tier *tier, Ir *ir, char *error, size_t size)
{
    for (const Pass *pass = tier->passes; *pass; pass++)
        if (!(*pass)(ir, error, size) || !ir_validate(ir, error, size)) return false;
    return true;
}
