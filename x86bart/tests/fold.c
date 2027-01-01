#include "../frinc/direct-trace.c"
#include <stdio.h>
#include <stdlib.h>

enum { INPUTS = 3, VALUES = 8, SEED = 1 };

static uint32_t fold_input[INPUTS], fold_random_state = SEED;

static uint32_t fold_random(void)
{
    fold_random_state ^= fold_random_state << 13;
    fold_random_state ^= fold_random_state >> 17;
    return fold_random_state ^= fold_random_state << 5;
}

static uint32_t fold_evaluate(int n)
{
    if (n < 0) return 0;
    const Node *o = &node[n];
    if (o->code == X_REG) return fold_input[o->aux];
    uint32_t s[2] = { 0 };
    for (int i = 0; i < o->n && i < 2; i++) s[i] = o->s[i].n < 0 ? o->s[i].c : fold_evaluate(o->s[i].n);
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

static void fold_check(const char *name, Lin v, uint32_t want)
{
    const uint32_t got = fold_evaluate(v.base) + fold_evaluate(v.seg) + v.c;
    if (got == want) return;
    printf("%s: wrong, %08x instead of %08x from %08x %08x %08x, %d-bit registers\n", name, got, want, fold_input[0], fold_input[1], fold_input[2], full_registers ? 32 : 16);
    exit(1);
}

static Lin fold_add_input(int i)
{
    fold_input[i] = full_registers ? fold_random() : fold_random() & 0xffff;
    return of(make_node(X_REG, 0, (uint32_t)i, 0, 0, NULL, false));
}

static void check_gap(void)
{
    enum { GAP = 0xfbf3 };
    nnode = nitem = 0;
    const Lin low = fold_add_input(0), high = fold_add_input(1);
    fold_input[0] = 0xffff;
    fold_check("a mask with a gap", calc(O_AND, calc(O_OR, low, calc(O_SHL, high, fixed(16))), fixed(GAP)), fold_input[0] & GAP);
}

static uint32_t some_mask(void)
{
    if (fold_random() & 1) return (2u << fold_random() % 31) - 1;
    const uint32_t bits = fold_random() >> fold_random() % 32;
    return bits << fold_random() % 32;
}

static void check_random(void)
{
    Lin v[VALUES];
    uint32_t want[VALUES];
    nnode = nitem = 0;
    for (int i = 0; i < INPUTS; i++) {
        v[i] = fold_add_input(i);
        want[i] = fold_input[i];
    }
    for (int i = INPUTS; i < VALUES; i++) {
        const uint32_t a = fold_random() % (uint32_t)i, b = fold_random() % (uint32_t)i, by = fold_random() % 32, mask = some_mask();
        switch (fold_random() % 6) {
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
        fold_check("a random value", v[i], want[i]);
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
        mask_folded_to_zero = false;
        check_random();
        fields += mask_folded_to_zero;
    }
    printf("fold: ok, seed %d, %d rounds, %d end with a field, 0 wrong\n", SEED, ROUNDS, fields);
    return fields ? 0 : 1;
}
