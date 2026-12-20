#include <stdio.h>
#include "aot_gen.h"

#define F(fn, lo, hi)
#define E(key, fn, label) {key, aot_f##fn, label},
static const struct { u32 key; AotFn *call; u32 label; } routes[] = {
#include "aot_tab.inc"
};

static bool dispatch(AotState *s, int budget, unsigned si, unsigned next, int remaining)
{
    unsigned ip = s->eip, hits = 0;
    for (unsigned i = 0; i < sizeof routes / sizeof *routes; i++) {
        if (routes[i].key != ((u32)s->sel[1] << 16 | ip)) continue;
        if (++hits > 1) break;
        s->steps = budget;
        unsigned exit = routes[i].call(s, routes[i].label);
        if (exit != AOT_LEAVE || s->r[6] != si || s->eip != next || s->steps != remaining) {
            fprintf(stderr, "driver IP=%x exit=%u SI=%x/%x next=%x/%x steps=%d/%d\n",
                    ip, exit, s->r[6], si, s->eip, next, s->steps, remaining);
            return false;
        }
    }
    if (hits != 1) fprintf(stderr, "driver IP=%x expected one dispatch route, found %u\n", ip, hits);
    return hits == 1;
}

int main(void)
{
    AotState s = {.r = {[2] = 0x1234}, .sel = {[1] = 0x2000}, .base = {[1] = 0x20000}, .df = 1};
    s.eip = 0x0a;
    if (!dispatch(&s, 10, 0x81, 0x1234, 8)) return 1;
    s.eip = 0x10f;
    if (!dispatch(&s, 10, 0x82, 0x1234, 8)) return 1;
    s.eip = 0x114;
    return !dispatch(&s, 3, 0x82, 0x116, 0) || !dispatch(&s, 2, 0x82, 0x116, 0);
}
