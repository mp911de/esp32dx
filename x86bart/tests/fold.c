#include "../frinc/direct-trace.c"
#include <stdio.h>
#include <stdlib.h>

enum { INPUTS = 3, VALUES = 8, SEED = 1 };

static uint32_t input[INPUTS], state = SEED;

static uint32_t next(void)
{
    state ^= state << 13;
    state ^= state >> 17;
    return state ^= state << 5;
}

static uint32_t result(int n)
{
    if (n < 0) return 0;
    const Node *o = &node[n];
    if (o->code == X_REG) return input[o->aux];
    uint32_t s[2] = { 0 };
    for (int i = 0; i < o->n && i < 2; i++) s[i] = o->s[i].n < 0 ? o->s[i].c : result(o->s[i].n);
    switch (o->code) {
    case O_ADD: return s[0] + s[1];
    case O_AND: return s[0] & s[1];
    case O_OR: return s[0] | s[1];
    case O_XOR: return s[0] ^ s[1];
    case O_SHL: return s[0] << (s[1] & 31);
    case O_SHR: return s[0] >> (s[1] & 31);
    case O_ZEXT8: return s[0] & 0xff;
    case O_ZEXT16: return s[0] & 0xffff;
    default: give_up("fold: operation %d has no direct result", o->code);
    }
}

static void check(const char *name, Lin v, uint32_t want)
{
    const uint32_t got = result(v.base) + result(v.seg) + v.c;
    if (got == want) return;
    printf("%s: wrong, %08x instead of %08x from %08x %08x %08x, %d-bit registers\n", name, got, want, input[0], input[1], input[2], full_registers ? 32 : 16);
    exit(1);
}

static Lin begin(int i)
{
    input[i] = full_registers ? next() : next() & 0xffff;
    return of(make_node(X_REG, 0, (uint32_t)i, 0, 0, NULL, false));
}

static void check_gap(void)
{
    enum { GAP = 0xfbf3 };
    nnode = nitem = 0;
    const Lin low = begin(0), high = begin(1);
    input[0] = 0xffff;
    check("a mask with a gap", calc(O_AND, calc(O_OR, low, calc(O_SHL, high, fixed(16))), fixed(GAP)), input[0] & GAP);
}

static uint32_t some_mask(void)
{
    if (next() & 1) return (2u << next() % 31) - 1;
    const uint32_t bits = next() >> next() % 32;
    return bits << next() % 32;
}

static void check_random(void)
{
    Lin v[VALUES];
    uint32_t want[VALUES];
    nnode = nitem = 0;
    for (int i = 0; i < INPUTS; i++) {
        v[i] = begin(i);
        want[i] = input[i];
    }
    for (int i = INPUTS; i < VALUES; i++) {
        const uint32_t a = next() % (uint32_t)i, b = next() % (uint32_t)i, by = next() % 32, mask = some_mask();
        switch (next() % 6) {
        case 0:
            v[i] = calc(O_SHL, v[a], fixed(by));
            want[i] = want[a] << by;
            break;
        case 1:
            v[i] = calc(O_SHR, v[a], fixed(by));
            want[i] = want[a] >> by;
            break;
        case 2:
        case 3:
            v[i] = calc(O_OR, v[a], v[b]);
            want[i] = want[a] | want[b];
            break;
        default:
            v[i] = calc(O_AND, v[a], fixed(mask));
            want[i] = want[a] & mask;
        }
        check("a random value", v[i], want[i]);
    }
}

int main(void)
{
    enum { ROUNDS = 2000000 };
    int fields = 0;
    if (_setjmp(stop)) give_up("fold: a value was refused");
    for (int bits = 0; bits < 2; bits++) {
        full_registers = bits;
        check_gap();
    }
    for (int i = 0; i < ROUNDS; i++) {
        full_registers = i & 1;
        vanishes = false;
        check_random();
        fields += vanishes;
    }
    printf("fold: ok, seed %d, %d rounds, %d end with a field, 0 wrong\n", SEED, ROUNDS, fields);
    return fields ? 0 : 1;
}
