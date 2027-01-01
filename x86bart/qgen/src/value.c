#include "../../runtime/aot_system.h"
#include "value.h"

static int join(int a, int b)
{
    if (a == b || b == FREE) return a;
    if (a == FREE) return b;
    return a != MIXED && b != MIXED && SOURCE(a) == SOURCE(b) ? a | b : MIXED;
}

int value_origin(const Value *v, int bytes)
{
    int from = FREE;
    for (int i = 0; i < bytes; i++) from = join(from, v->from[i]);
    return from;
}

static Value number(uint32_t n) { return (Value){ .number = n }; }

Value value_mixed(void) { return (Value){ .from = { MIXED, MIXED, MIXED, MIXED } }; }

Value value_new_source(State *s, int bytes)
{
    Value v = number(0);
    int id = ++s->sources;
    if (id == s->source) v.number = bytes == 1 ? s->value & 0xff : s->value;
    for (int i = 0; i < bytes; i++) v.from[i] = id << 4 | 1 << i, v.copy[i] = i + 1;
    return v;
}

Value value_new_base(State *s) { return (Value){ .kind = BASE, .base = ++s->bases }; }

Value state_get(const State *s, const IrArg *a)
{
    if (a->kind == IR_ARG_REG) return s->reg[a->value];
    if (a->kind == IR_ARG_TEMP && a->value < IR_MAX_TEMPS) return s->temp[a->value];
    if (a->kind == IR_ARG_CONST || a->kind == IR_ARG_SELECTOR) return number((uint32_t)a->value);
    return value_mixed();
}

static void write_arg(State *s, const IrArg *a, Value v)
{
    if (a->kind == IR_ARG_REG) {
        s->code_segment_changed |= a->value == IR_CS_BASE;
        bool segment = a->value >= IR_ES_BASE && a->value <= IR_GS_BASE && a->value != IR_CS_BASE;
        s->reg[a->value] = segment && (v.kind || value_origin(&v, 4)) ? value_new_base(s) : v;
    } else if (a->kind == IR_ARG_TEMP && a->value < IR_MAX_TEMPS) s->temp[a->value] = v;
}

static bool same(const Value *a, const Value *b)
{
    if (a->kind != b->kind) return false;
    for (int i = 0; i < 4; i++) {
        if (a->from[i] != b->from[i] || a->from[i] == MIXED) return false;
        if (a->from[i] ? !a->copy[i] || a->copy[i] != b->copy[i] : ((a->number ^ b->number) >> 8 * i & 0xff) != 0) return false;
    }
    return true;
}

bool value_is_word(const Value *v, uint16_t *plus)
{
    bool word = v->copy[0] == 1 && v->copy[1] == 2 && v->from[0] && v->from[1] && SOURCE(v->from[0]) == SOURCE(v->from[1]);
    *plus = v->sum ? v->plus : 0;
    return v->sum || word;
}

bool ir_condition_holds(uint64_t condition, uint32_t a, uint32_t b)
{
    switch (condition) {
    case IR_EQ: return a == b;
    case IR_NE: return a != b;
    case IR_LTU: return a < b;
    case IR_GEU: return a >= b;
    case IR_LEU: return a <= b;
    case IR_GTU: return a > b;
    case IR_LT: return (int32_t)a < (int32_t)b;
    case IR_GE: return (int32_t)a >= (int32_t)b;
    case IR_LE: return (int32_t)a <= (int32_t)b;
    case IR_GT: return (int32_t)a > (int32_t)b;
    default: return condition == IR_ALWAYS;
    }
}

Value value_sum(Value a, Value b, bool minus)
{
    if (a.kind > BASE || b.kind > BASE || (a.kind && b.kind) || (minus && (a.kind || b.kind))) return value_mixed();
    if (minus && same(&a, &b)) return number(0);
    Value v = { .number = minus ? a.number - b.number : a.number + b.number, .kind = a.kind ? a.kind : b.kind,
                .base = a.kind ? a.base : b.base };
    for (int i = 0; i < 4; i++) v.from[i] = join(value_origin(&a, i + 1), value_origin(&b, i + 1));
    if (!a.kind && !b.kind && value_origin(&b, 4) == FREE && value_is_word(&a, &v.plus)) {
        v.sum = 1;
        v.plus = (uint16_t)(minus ? v.plus - b.number : v.plus + b.number);
    }
    return v;
}

static Value bits(IrOpcode code, Value a, Value b)
{
    if (a.kind || b.kind) return value_mixed();
    if (code == IR_OP_XOR && same(&a, &b)) return number(0);
    Value v = number(code == IR_OP_AND ? a.number & b.number : code == IR_OP_OR ? a.number | b.number : a.number ^ b.number);
    for (int i = 0; i < 4; i++) {
        bool clear = code == IR_OP_AND && ((!a.from[i] && !(a.number >> 8 * i & 0xff)) || (!b.from[i] && !(b.number >> 8 * i & 0xff)));
        if (code == IR_OP_AND && !b.from[i] && (b.number >> 8 * i & 0xff) == 0xff) v.copy[i] = a.copy[i];
        v.from[i] = clear ? FREE : join(a.from[i], b.from[i]);
    }
    return v;
}

static Value shift(IrOpcode code, Value a, Value b)
{
    if (a.kind || b.kind || value_origin(&b, 4) || b.number > 31) return value_mixed();
    int n = (int)b.number;
    Value v = number(code == IR_OP_SHL ? a.number << n : a.number >> n);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            int low = code == IR_OP_SHL ? 8 * j + n : 8 * j - n;
            if (low < 8 * i + 8 && low + 8 > 8 * i) v.from[i] = join(v.from[i], a.from[j]);
            if (low == 8 * i) v.copy[i] = a.copy[j];
        }
    return v;
}

static Value narrow(Value a, int bytes, bool sign)
{
    if ((a.kind && a.kind <= BASE) || (a.kind && (bytes != 2 || sign))) return value_mixed();
    if (sign) a.number = bytes == 1 ? (uint32_t)(int8_t)a.number : (uint32_t)(int16_t)a.number;
    else a.number &= bytes == 1 ? 0xff : 0xffff;
    if (bytes == 1) a.sum = 0;
    for (int i = bytes; i < 4; i++) a.from[i] = sign ? a.from[bytes - 1] : FREE, a.copy[i] = 0;
    return a;
}

static Value deposit(Value a, Value b, unsigned at, unsigned size)
{
    if (at % 8 || size % 8 || at + size > 32 || (a.kind && a.kind <= BASE) || (b.kind && b.kind <= BASE)) return value_mixed();
    if (b.kind) return at == 0 && size == 16 ? b : value_mixed();
    if (a.kind && (at || size < 16)) return value_mixed();
    uint32_t mask = (size == 32 ? ~0u : (1u << size) - 1) << at;
    a.number = (a.number & ~mask) | (b.number << at & mask);
    a.kind = NUMBER;
    if (at < 16) {
        a.sum = at == 0 && size >= 16 && b.sum;
        a.plus = b.plus;
    }
    for (unsigned i = 0; i < size / 8; i++) a.from[at / 8 + i] = b.from[i], a.copy[at / 8 + i] = b.copy[i];
    return a;
}

static bool same_place(const Value *a, const Value *b)
{
    return a->kind == b->kind && a->base == b->base && value_origin(a, 4) == value_origin(b, 4);
}

static bool on_stack(const State *s, const Value *at)
{
    const Value *stack = &s->reg[IR_SS_BASE];
    return at->kind == BASE && stack->kind == BASE && at->base == stack->base && value_origin(at, 4) != FREE;
}

void state_drop_cells(State *s, bool stack)
{
    int kept = 0;
    for (int i = 0; i < s->cells; i++)
        if (!stack && on_stack(s, &s->cell[i].at)) s->cell[kept++] = s->cell[i];
    s->cells = kept;
}

static bool addressed(const Value *at) { return (at->kind == CODE || at->kind == BASE) && value_origin(at, 4) != MIXED; }

static void remember_cell(State *s, const Value *at, Value v)
{
    if (addressed(at) && s->cells < CELLS) s->cell[s->cells++] = (Cell){ *at, v };
}

static void mark_indexed(State *s, const Value *at)
{
    int from = value_origin(at, 4);
    if (s->test.state == TEST_OPEN && from != MIXED && from != FREE && SOURCE(from) == s->source) s->test.state = TEST_CLOSED;
}

static void store(State *s, Value at, Value v, unsigned bits)
{
    mark_indexed(s, &at);
    if (!addressed(&at)) state_drop_cells(s, at.kind == BASE && at.base == s->reg[IR_SS_BASE].base);
    else {
        int kept = 0;
        for (int i = 0; i < s->cells; i++) {
            const Value *c = &s->cell[i].at;
            bool apart = same_place(c, &at) ? ((c->number - at.number) & 0xffff) >= bits / 8 && ((at.number - c->number) & 0xffff) >= 2
                                            : (c->kind != at.kind || c->base != at.base) && on_stack(s, c);
            if (apart) s->cell[kept++] = s->cell[i];
        }
        s->cells = kept;
    }
    if (bits == 16) remember_cell(s, &at, narrow(v, 2, false));
}

static Value load(State *s, Value at, uint64_t kind)
{
    mark_indexed(s, &at);
    for (int i = 0; kind == IR_16U && addressed(&at) && i < s->cells; i++)
        if (same_place(&s->cell[i].at, &at) && s->cell[i].at.number == at.number) return s->cell[i].value;
    if (at.kind == CODE && kind == IR_16U) {
        at.kind = ENTRY;
        return at;
    }
    if (kind == IR_16U) {
        Value v = value_new_source(s, 2);
        remember_cell(s, &at, v);
        return v;
    }
    return kind == IR_8U ? value_new_source(s, 1) : value_mixed();
}

void state_step(State *s, const IrOp *op)
{
    const IrArg *a = op->args;
    switch (op->code) {
    case IR_OP_INSN: case IR_OP_LABEL: return;
    case IR_OP_STORE: store(s, state_get(s, &a[2]), state_get(s, &a[1]), (unsigned)a[3].value); return;
    case IR_OP_LCALL16: s->code_segment_changed = true; return;
    case IR_OP_SETENV:
        s->code_segment_changed |= a[0].value == IR_SEL1;
        s->env[a[0].value] = state_get(s, &a[1]);
        return;
    case IR_OP_GETENV: write_arg(s, &a[0], a[2].value == 8 ? value_mixed() : s->env[a[1].value]); return;
    case IR_OP_NATIVE_STI: case IR_OP_NATIVE_INT: case IR_OP_PORT_WRITE: return;
    case IR_OP_PORT_READ: s->reg[IR_EAX] = value_mixed(); return;
    case IR_OP_SYSTEM:
        if (a[0].value <= IR_SEL5) {
            s->env[a[0].value] = state_get(s, &a[1]);
            s->reg[IR_ES_BASE + a[0].value] = value_new_base(s);
        } else if (a[0].value == AOT_SYSTEM_CLI || a[0].value == AOT_SYSTEM_STI || a[0].value == AOT_SYSTEM_ROOM) return;
        else if ((a[0].value & 0xf) == (AOT_SYSTEM_POPF & 0xf)) {
            s->reg[IR_ESP] = value_sum(s->reg[IR_ESP], (Value){ .number = a[0].value & AOT_SYSTEM_WIDE ? 4 : 2 }, false);
            s->env[IR_DF] = value_mixed();
        } else s->code_segment_changed = true;
        return;
    case IR_OP_NATIVE_POPF:
        s->reg[IR_ESP] = value_sum(s->reg[IR_ESP], (Value){ .number = 2 }, false);
        s->env[IR_DF] = value_mixed();
        return;
    case IR_OP_REP:
        s->reg[IR_ECX] = s->reg[IR_ESI] = s->reg[IR_EDI] = value_mixed();
        if ((a[0].value & 0xff) == 0xa4 || (a[0].value & 0xff) == 0xaa || (a[0].value & 0xff) == 0x6c) state_drop_cells(s, true);
        if ((a[0].value & 0xff) == 0xac) s->reg[IR_EAX] = value_mixed();
        return;
    case IR_OP_MOV: write_arg(s, &a[1], state_get(s, &a[2])); return;
    case IR_OP_ADD: case IR_OP_SUB: write_arg(s, &a[1], value_sum(state_get(s, &a[2]), state_get(s, &a[3]), op->code == IR_OP_SUB)); return;
    case IR_OP_AND: case IR_OP_OR: case IR_OP_XOR: {
        Value left = state_get(s, &a[2]);
        const Value right = state_get(s, &a[3]);
        if (op->code == IR_OP_AND && !left.kind && !right.kind && !value_origin(&right, 4) && right.number < 0x80) {
            if (left.from[0] == MIXED) left = value_new_source(s, 1);
            s->masked |= left.from[0] != FREE && SOURCE(left.from[0]) == s->source;
        }
        write_arg(s, &a[1], bits(op->code, left, right));
        return; }
    case IR_OP_SHL: case IR_OP_SHR: write_arg(s, &a[1], shift(op->code, state_get(s, &a[2]), state_get(s, &a[3]))); return;
    case IR_OP_SEXT8: case IR_OP_SEXT16: case IR_OP_ZEXT8: case IR_OP_ZEXT16:
        write_arg(s, &a[1], narrow(state_get(s, &a[2]), op->code == IR_OP_SEXT8 || op->code == IR_OP_ZEXT8 ? 1 : 2,
                             op->code == IR_OP_SEXT8 || op->code == IR_OP_SEXT16));
        return;
    case IR_OP_EXTRACT:
        write_arg(s, &a[1], bits(IR_OP_AND, shift(IR_OP_SHR, state_get(s, &a[2]), number((uint32_t)a[3].value)), number(a[4].value < 32 ? (1u << a[4].value) - 1 : ~0u)));
        return;
    case IR_OP_DEPOSIT: write_arg(s, &a[1], deposit(state_get(s, &a[2]), state_get(s, &a[3]), (unsigned)a[4].value, (unsigned)a[5].value)); return;
    case IR_OP_LOAD: write_arg(s, &a[1], load(s, state_get(s, &a[2]), a[3].value)); return;
    default: break;
    }
    int to = ir_forms[op->code].dest;
    if (to >= 0) write_arg(s, &a[to], value_mixed());
    else
        for (int i = 0; i < IR_REGS; i++) s->reg[i] = value_mixed();
    if (to < 0) state_drop_cells(s, true);
}
