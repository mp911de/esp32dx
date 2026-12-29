#include <string.h>
#include "direct-internal.h"

typedef struct {
    uint32_t bytes, up, value, hole, value_reg, index_reg, base_reg;
    bool wide, load;
} Move;

static const Move *store_move, *load_move;
static Move moves[2];

static bool is_op(const IrOp *o, IrOpcode code, uint64_t size) { return o->code == code && o->args[0].value == size; }
static bool is_temp(const IrArg *a, uint64_t v) { return a->kind == IR_ARG_TEMP && a->value == v; }
static bool is_value(const IrArg *a, uint64_t v) { return a->kind == IR_ARG_CONST && a->value == v; }
static bool is_register(const IrArg *a, uint32_t from, uint32_t to) { return a->kind == IR_ARG_REG && a->value >= from && a->value <= to; }

static int read_test(const IrOp *o, int left, Move *m)
{
    const int shifts = left > 3 && is_op(&o[1], IR_OP_SHL, 32) && is_temp(&o[1].args[1], 2) && is_temp(&o[1].args[2], 2);
    if (left < 3 + shifts || !is_op(o, IR_OP_PEEK, 32) || !is_temp(&o->args[1], 2) || !is_temp(&o->args[2], 0) || o->args[3].value || o->args[4].value != IR_32U) return 0;
    const IrOp *other = o + 1 + shifts;
    if (!is_op(other, IR_OP_BRCOND, 32) || other->args[1].value != IR_NE || !is_temp(&other->args[2], 2) || other->args[3].kind != IR_ARG_CONST) return 0;
    m->up = shifts ? (uint32_t)o[1].args[3].value : 0;
    m->value = (uint32_t)other->args[3].value;
    return 2 + shifts;
}

static bool read_move(const IrOp *o, int left, Move *m)
{
    if (left < 10 || o[0].code != IR_OP_COUNT || o[0].args[0].value != 1 || o[1].code != IR_OP_INSN || o[1].args[1].value) return false;
    const IrOp *const hole = o + 2, *const sum = o + 3, *const low = o + 4, *const at = o + 5, *const move = o + 6;
    m->load = move->code == IR_OP_LOAD;
    const IrOp *const past = o + 7 + m->load;
    const uint64_t t = hole->args[1].value, a = sum->args[1].value;
    if (left < 11 + m->load || !is_op(hole, IR_OP_PEEK, 32) || hole->args[1].kind != IR_ARG_TEMP || !is_temp(&hole->args[2], 0) || (hole->args[4].value != IR_8S && hole->args[4].value != IR_16S)) return false;
    if (!is_op(sum, IR_OP_ADD, 32) || sum->args[1].kind != IR_ARG_TEMP || !is_register(&sum->args[2], IR_EAX, IR_EDI) || !is_temp(&sum->args[3], t)) return false;
    if (!is_op(low, IR_OP_ZEXT16, 32) || !is_temp(&low->args[1], a) || !is_temp(&low->args[2], a)) return false;
    if (!is_op(at, IR_OP_ADD, 32) || !is_temp(&at->args[1], a) || !is_temp(&at->args[2], a) || !is_register(&at->args[3], IR_ES_BASE, IR_GS_BASE)) return false;
    if (m->load) {
        const IrOp *const part = o + 7;
        if (!is_op(move, IR_OP_LOAD, 32) || move->n != 4 || !is_temp(&move->args[2], a) || move->args[1].kind != IR_ARG_TEMP || move->args[3].value != IR_8U) return false;
        if (!is_op(part, IR_OP_DEPOSIT, 32) || !is_register(&part->args[1], IR_EAX, IR_EBX) || !is_register(&part->args[2], IR_EAX, IR_EBX) || part->args[1].value != part->args[2].value ||
            !is_temp(&part->args[3], move->args[1].value) || part->args[4].value || part->args[5].value != 8) return false;
        m->value_reg = (uint32_t)part->args[1].value;
    } else {
        if (!is_op(move, IR_OP_STORE, 32) || !is_register(&move->args[1], IR_EAX, IR_EBX) || !is_temp(&move->args[2], a) || move->args[3].value != 8) return false;
        m->value_reg = (uint32_t)move->args[1].value;
    }
    if (!is_op(past, IR_OP_ADD, 32) || !is_temp(&past->args[1], 1) || !is_temp(&past->args[2], 1) || past->args[3].kind != IR_ARG_CONST) return false;
    m->bytes = (uint32_t)past->args[3].value;
    if (!is_op(past + 1, IR_OP_MOV, 32) || !is_register(&past[1].args[1], IR_EIP, IR_EIP) || !is_temp(&past[1].args[2], 1)) return false;
    if (!is_op(past + 2, IR_OP_ADD, 32) || !is_temp(&past[2].args[1], 0) || !is_temp(&past[2].args[2], 0) || !is_value(&past[2].args[3], m->bytes) || past[3].code != IR_OP_BR) return false;
    m->hole = (uint32_t)hole->args[3].value;
    m->wide = hole->args[4].value == IR_16S;
    m->index_reg = (uint32_t)sum->args[2].value;
    m->base_reg = (uint32_t)at->args[3].value;
    return m->index_reg != m->value_reg && m->bytes <= 8;
}

static bool apart(const Move *a, const Move *b)
{
    const uint32_t up = a->up > b->up ? a->up : b->up;
    return a->value << (up - a->up) != b->value << (up - b->up);
}

bool find_built(const IrBlock *b)
{
    enum { SHAPES = 32 };
    static Move shape[SHAPES];
    int n = 0, at = 0;
    store_move = load_move = NULL;
    while (at < b->nop && b->op[at].code != IR_OP_PEEK) at++;
    while (at < b->nop && n < SHAPES) {
        Move m = { 0 };
        const int test = read_test(&b->op[at], b->nop - at, &m);
        if (!test) return false;
        const uint64_t other = b->op[at + test - 1].args[4].value;
        const IrOp *const body = &b->op[at + test];
        const bool good = read_move(body, b->nop - at - test, &m);
        bool first = good && !(m.load ? load_move : store_move);
        for (int i = 0; i < n; i++) first &= apart(&shape[i], &m);
        shape[n++] = m;
        if (first) {
            moves[m.load] = m;
            if (m.load) load_move = &moves[1];
            else store_move = &moves[0];
        }
        while (at < b->nop && (b->op[at].code != IR_OP_LABEL || b->op[at].args[0].value != other)) at++;
        if (++at >= b->nop || !other || b->op[at].code != IR_OP_PEEK || (store_move && load_move)) break;
    }
    if (load_move && store_move && load_move->value_reg != store_move->value_reg) load_move = NULL;
    return store_move;
}

static void print_test(FILE *out, const Move *m, const char *to, const char *want, bool equal, const char *label)
{
    if (m->up) fprintf(out, "slli %s,a5,%u\n", to, (unsigned)m->up);
    fprintf(out, "%s %s,%s,%s\n", equal ? "beq" : "bne", m->up ? to : "a5", want, label);
}

enum { AT_LINK = AT_SAVE, AT_COUNT = AT_SAVE + 4, AT_VALUE = AT_SAVE + 8, AT_LEFT = AT_SAVE + 12, ROW = 4, REACH = 128 };

static void print_source(FILE *out, const Move *l)
{
    fprintf(out, "addi a0,x%d,%d\nli a6,%d\nbgtu a0,a6,28f\nlw a5,%d(s0)\nadd a0,a0,a5\naddi a6,a0,%d\nlw a5,%d(s0)\nmv t2,s11\nbltu a6,a5,1f\n",
            fixed_register(l->index_reg), -REACH, 0x10000 - 2 * REACH, state_offset(l->base_reg), 2 * REACH - 1, BARTFILE_RAM_END);
    fprintf(out, "srli a5,a0,17\naddi a5,a5,-5\nbeqz a5,28f\nsrli a5,a6,17\naddi a5,a5,-5\nbeqz a5,28f\n");
    fprintf(out, "lw s10,%d(s0)\nsrli a5,a0,12\nslli t2,a5,22\nsrli t2,t2,18\nadd t2,t2,s10\nlw t3,0(t2)\nbne t3,a5,27f\nlw t2,8(t2)\n", BARTFILE_PAGES);
    fprintf(out, "srli a5,a6,12\nslli a6,a5,22\nsrli a6,a6,18\nadd a6,a6,s10\nlw t3,0(a6)\nbne t3,a5,27f\nlw a6,8(a6)\nbne a6,t2,27f\nlw s10,%d(s0)\n1:\nadd t2,t2,a0\naddi t2,t2,%d\n", AT_LEFT, REACH);
}

static void print_row(FILE *out, const Move *s, const Move *l)
{
    const int value = fixed_register(s->value_reg);
    fprintf(out, "sw s10,%d(s0)\n", AT_LEFT);
    if (l) print_source(out, l);
    fprintf(out, "lw a5,0(a2)\naddi a3,a3,%d\nbltz a3,26f\n20:\n", -ROW - 1);
    for (int i = 0; i < ROW; i++) {
        const unsigned at = (unsigned)i * s->bytes;
        fprintf(out, "slli a6,a5,%u\nbne a6,t0,%df\n%s a0,%u(a2)\nlw a5,%u(a2)\nadd a0,a0,x%d\nslli a0,a0,16\nsrli a0,a0,14\nadd a6,a0,t5\nlw s10,0(a6)\nsrli a0,a0,%d\nadd a0,a0,t6\n", (unsigned)s->up, 21 + i,
                s->wide ? "lh" : "lb", at + (unsigned)s->hole, at + (unsigned)s->bytes, fixed_register(s->index_reg), BARTFILE_WINDOW_PIECE + 2);
        fprintf(out, "and s10,s10,t4\nor s10,s10,a1\nsw s10,0(a6)\nsb ra,0(a0)\n");
    }
    fprintf(out, "addi a2,a2,%u\naddi a3,a3,%d\nbgez a3,20b\nj 26f\n", ROW * (unsigned)s->bytes, -ROW);
    for (int i = 0; i < ROW; i++) {
        const unsigned at = (unsigned)i * s->bytes;
        fprintf(out, "%d:\n", 21 + i);
        if (l) {
            fprintf(out, "slli a0,a5,%u\nbne a0,t1,%df\nlb a0,%u(a2)\nlw a5,%u(a2)\nadd a0,a0,t2\nlbu x%d,0(a0)\naddi a2,a2,%u\naddi a3,a3,%d\n", (unsigned)l->up, 31 + i, at + (unsigned)l->hole,
                    at + (unsigned)l->bytes, value, at + (unsigned)l->bytes, -1 - i);
            fprintf(out, "mul a1,x%d,s9\nand a1,a1,a7\nbgez a3,20b\nj 26f\n%d:\n", value, 31 + i);
        }
        fprintf(out, "addi a2,a2,%u\naddi a3,a3,%d\nlw s10,%d(s0)\nj 7f\n", at, ROW + 1 - i, AT_LEFT);
    }
    fprintf(out, "26:\naddi a3,a3,%d\n27:\nlw s10,%d(s0)\nbeqz a3,7f\n28:\n", ROW + 1, AT_LEFT);
    if (l) fprintf(out, "lui t3,0x80000\n");
}

void print_built(FILE *out)
{
    const Move *const s = store_move, *const l = load_move;
    const int value = fixed_register(s->value_reg);
    fprintf(out, "built:\nsw a7,%d(s0)\nsw s9,%d(s0)\nsw t3,%d(s0)\n", state_offset(IR_ES_BASE), state_offset(IR_SS_BASE), state_offset(IR_DS_BASE));
    fprintf(out, "lw a0,%d(s0)\nlui a1,0xa0\nbne a0,a1,9f\nlw a6,%d(s0)\nlw a0,%d(a6)\nbgeu a4,a0,8f\n", state_offset(s->base_reg), BARTFILE_VIDEO, BARTFILE_WINDOW_WRITE);
    fprintf(out, "lw a1,%d(s0)\nlw a5,%d(s0)\nadd a2,a1,a5\nli a0,0xfff0\nsub a1,a0,a1\nli a0,0x9fff0\nsub a0,a0,a2\nblt a0,a1,1f\nmv a0,a1\n1:\nsrai a3,a0,3\n",
            state_offset(IR_EIP), state_offset(IR_ES_BASE + 1));
    fprintf(out, "addi a0,s10,7\nandi a0,a0,-8\nblt a3,a0,1f\nmv a3,a0\n1:\nblez a3,8f\nadd a2,a2,s11\nsw t0,%d(s0)\nsw a3,%d(s0)\nsw x%d,%d(s0)\nsw t6,%d(s0)\nsw t5,%d(s0)\nsw t4,%d(s0)\n",
            AT_LINK, AT_COUNT, value, AT_VALUE, state_offset(IR_CC_DST), state_offset(IR_CC_SRC), state_offset(IR_CC_OP));
    fprintf(out, "lw a7,%d(a6)\nlw t5,%d(a6)\naddi t6,a6,%d\nnot t4,a7\nli s9,0x01010101\nli ra,1\nli t0,%d\n", BARTFILE_WINDOW_MASK, BARTFILE_WINDOW_CELLS, BARTFILE_WINDOW_MARKS, (int)s->value);
    if (l) fprintf(out, "li t1,%d\nlui t3,0x80000\n", (int)l->value);
    fprintf(out, "andi x%d,x%d,0xff\nmul a1,x%d,s9\nand a1,a1,a7\n", value, value, value);
    if (s->bytes * ROW < 2048 && (!l || !l->wide)) print_row(out, s, l);
    fprintf(out, "lw a5,0(a2)\nj 3f\n2:\n%s a0,%u(a2)\nlw a5,%u(a2)\naddi a2,a2,%u\nadd a0,a0,x%d\nslli a0,a0,16\nsrli a0,a0,14\naddi a3,a3,-1\nsrli a6,a0,%d\nadd a0,a0,t5\nadd a6,a6,t6\nsb ra,0(a6)\n",
            s->wide ? "lh" : "lb", (unsigned)s->hole, (unsigned)s->bytes, (unsigned)s->bytes, fixed_register(s->index_reg), BARTFILE_WINDOW_PIECE + 2);
    fprintf(out, "lw a6,0(a0)\nand a6,a6,t4\nor a6,a6,a1\nsw a6,0(a0)\nbeqz a3,7f\n3:\n");
    print_test(out, s, "a6", "t0", true, "2b");
    if (l) {
        const char *const read = l->wide ? "lh" : "lb";
        const unsigned hole = l->hole, bytes = l->bytes;
        const int index = fixed_register(l->index_reg), base = state_offset(l->base_reg);
        print_test(out, l, "a0", "t1", false, "7f");
        fprintf(out, "4:\n%s a0,%u(a2)\nadd a0,a0,x%d\nand a0,a0,a4\nadd a0,a0,t3\nsrli a6,a0,12\nbnez a6,6f\n", read, hole, index);
        fprintf(out, "5:\nadd a0,a0,t2\nlbu x%d,0(a0)\nlw a5,%u(a2)\naddi a2,a2,%u\naddi a3,a3,-1\nmul a1,x%d,s9\nand a1,a1,a7\nbeqz a3,7f\n", value, bytes, bytes, value);
        print_test(out, s, "a6", "t0", true, "2b");
        print_test(out, l, "a0", "t1", true, "4b");
        fprintf(out, "j 7f\n6:\n%s a0,%u(a2)\nadd a0,a0,x%d\nand a0,a0,a4\nlw a6,%d(s0)\nadd a5,a0,a6\nsrli a0,a5,17\naddi a0,a0,-5\nbeqz a0,7f\n", read, hole, index, base);
        fprintf(out, "srli a0,a5,12\nslli a6,a0,12\nlui t3,1\nadd t3,t3,a6\nlw t2,%d(s0)\nbgeu t2,t3,1f\n", BARTFILE_RAM_END);
        fprintf(out, "slli t2,a0,22\nsrli t2,t2,18\nlw t3,%d(s0)\nadd t2,t2,t3\nlw t3,0(t2)\nbne t3,a0,7f\nlw t2,8(t2)\nadd t2,t2,a6\nj 2f\n1:\nadd t2,s11,a6\n2:\n", BARTFILE_PAGES);
        fprintf(out, "lw t3,%d(s0)\nsub t3,t3,a6\nsub a0,a5,a6\nj 5b\n", base);
    }
    fprintf(out, "7:\nlw a0,%d(s0)\nsub a0,a0,a3\nsub s10,s10,a0\nlw a0,%d(s0)\nsub a2,a2,s11\nsub a2,a2,a0\nsw a2,%d(s0)\nlw a0,%d(s0)\nandi a0,a0,-256\nor x%d,x%d,a0\n",
            AT_COUNT, state_offset(IR_ES_BASE + 1), state_offset(IR_EIP), AT_VALUE, value, value);
    fprintf(out, "lw t6,%d(s0)\nlw t5,%d(s0)\nlw t4,%d(s0)\nlw a7,%d(s0)\nlw s9,%d(s0)\nlw t3,%d(s0)\nlw t0,%d(s0)\n", state_offset(IR_CC_DST), state_offset(IR_CC_SRC), state_offset(IR_CC_OP),
            state_offset(IR_ES_BASE), state_offset(IR_SS_BASE), state_offset(IR_DS_BASE), AT_LINK);
    fprintf(out, "8:\nlw t2,%d(s0)\nlw a6,%d(s0)\nbnez a3,9f\nblez s10,x_leave\n9:\njr t0\n", BARTFILE_STORE_FROM, BARTFILE_STORE_TO);
}
