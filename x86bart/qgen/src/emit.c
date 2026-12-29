#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include "../../runtime/aot_system.h"
#include "ir.h"
#include "qgen.h"

typedef struct {
    const IrBlock *ir;
    uint32_t key, insn;
    int entry, fn, label, left;
} Blk;

static Blk *blk; static int nblk;
static char tmark[IR_MAX_TEMPS]; static char ttype[IR_MAX_TEMPS];
static IrAddressing addressing;
static const uint8_t *const *code;
static const Ir *whole;
static char owner[IR_MAX_TEMPS], kept[IR_MAX_TEMPS];

static uint32_t offset(uint32_t key) { return key & (addressing == IR_FLAT32 ? IR_FLAT32_OFFSET : 0xffff); }

static const char *at(const Blk *b, uint32_t ip)
{
    static char r[16];
    snprintf(r, sizeof r, "0x%x", ip);
    return b->key >= IR_BUILT && !whole->segments ? "eip" : r;
}

static Blk *find(uint32_t k)
{
    int a = 0, b = nblk - 1;
    while (a <= b) { int m = (a + b) / 2; if (blk[m].key == k) return &blk[m]; if (blk[m].key < k) a = m + 1; else b = m - 1; }
    return NULL;
}

static const char *use_arg(const IrArg *a)
{
    static char b[16][64]; static int k;
    char *r = b[k++ & 15];
    unsigned long long v = a->value;
    switch (a->kind) {
    case IR_ARG_REG: ir_arg_text(a, r, 64); return r + 1;
    case IR_ARG_TEMP: tmark[v] = 1; ttype[v] = a->wide ? 'q' : 't'; sprintf(r, "t%llu", v); return r;
    case IR_ARG_WIDE: sprintf(r, "0x%llxull", v); return r;
    case IR_ARG_SELECTOR: sprintf(r, "((u16)(0x%llxu + RS))", v); return r;
    case IR_ARG_PARAGRAPH: sprintf(r, "((u32)(u16)(0x%llxu + RS) * 16u)", v >> 4); return r;
    case IR_ARG_CONST: sprintf(r, "0x%llxu", v); return r;
    default: abort();
    }
}

static const char *cond(const IrArg *c, int w, const char *a, const char *b)
{
    static char r[4][120]; static int k;
    char *o = r[k++ & 3];
    const char *st = w == 64 ? "s64" : "s32";
    static const char *const op[IR_CONDS] = { [IR_EQ] = "==", [IR_NE] = "!=", [IR_LT] = "<", [IR_GE] = ">=", [IR_LE] = "<=", [IR_GT] = ">",
                                              [IR_LTU] = "<", [IR_GEU] = ">=", [IR_LEU] = "<=", [IR_GTU] = ">" };
    if (c->value == IR_NEVER) return "0";
    if (c->value == IR_ALWAYS) return "1";
    if (c->value == IR_EQ || c->value == IR_NE || (c->value >= IR_LTU && c->value <= IR_GTU)) { snprintf(o, 120, "%s %s %s", a, op[c->value], b); return o; }
    if (c->value >= IR_LT && c->value <= IR_GT) { snprintf(o, 120, "(%s)%s %s (%s)%s", st, a, op[c->value], st, b); return o; }
    return "0";
}

static const char *env(const IrArg *f)
{
    static char r[24];
    if (f->value <= IR_SEL5) { sprintf(r, "s->sel[%d]", (int)f->value); return r; }
    strcpy(r, "s->");
    ir_arg_text(f, r + 3, sizeof r - 3);
    return r;
}

static void jumpto(FILE *o, Blk *b, uint32_t k, bool moves)
{
    Blk *t = addressing == IR_MARKED && !moves ? NULL : find(k);
    if (!t) fprintf(o, "JUMP_OUT(0x%x);", offset(k));
    else if (t->fn != b->fn) fprintf(o, "CHAIN(0x%x, %d, %d);", offset(k), t->fn, t->label);
    else if (k == IR_BUILT && t->key == b->key) fprintf(o, "if (steps <= 0) LEAVE(); goto L%08x;", k);
    else if (k <= b->key) fprintf(o, "BACK(0x%x, L%08x);", offset(k), k);
    else fprintf(o, "goto L%08x;", k);
}

#define O(...) fprintf(o, "    " __VA_ARGS__)
static bool eip(const IrArg *a) { return a->kind == IR_ARG_REG && a->value == IR_EIP; }

enum { NEAR_CALL = 0xe8 };

static int most_steps(const IrBlock *b)
{
    int steps = b->kind == IR_CODE ? (int)b->icount : 1;
    for (int i = 0; i < b->nop; i++)
        if (b->op[i].code == IR_OP_COUNT) steps += (int)b->op[i].args[0].value;
    return steps;
}

bool qgen_pushes_return(const Ir *ir, int block, int op, const uint8_t *const *segment)
{
    const IrBlock *b = &ir->block[block];
    const IrOp *p = &b->op[op], *end = &b->op[b->nop - 1];
    if (ir->addressing != IR_FLAT32 || p->code != IR_OP_STORE || p->args[1].kind != IR_ARG_CONST || p->args[1].value != ir_offset(ir, b->next) || p->args[3].value != 32) return false;
    for (int i = op + 1; i < b->nop; i++) if (b->op[i].code == IR_OP_INSN) return false;
    while (op && b->op[op].code != IR_OP_INSN) op--;
    bool onward = end->code == IR_OP_JUMP && end->args[0].value == b->next;
    return !onward || segment[ir_segment(ir, b->key) - 1][b->op[op].args[0].value] == NEAR_CALL;
}

static int base_of(const IrArg *a)
{
    static const char *const name[] = { "%es_base", "%cs_base", "%ss_base", "%ds_base", "%fs_base", "%gs_base" };
    char text[32];
    if (a->kind != IR_ARG_REG) return -1;
    ir_arg_text(a, text, sizeof text);
    for (int i = 0; i < 6; i++) if (!strcmp(text, name[i])) return i;
    return -1;
}

static void emit_segment_tracking(FILE *o, const IrOp *p)
{
    IrOpcode c = p->code;
    int dest = ir_forms[c].dest;
    if (c == IR_OP_LABEL) memset(owner, 0, sizeof owner);
    if (c == IR_OP_LOAD || c == IR_OP_STORE) {
        const IrArg *at = &p->args[2];
        int bytes = c == IR_OP_STORE ? (int)p->args[3].value / 8 : 1 << p->args[3].value / 2;
        int write = c == IR_OP_STORE || (p->n > 4 && p->args[4].kind == IR_ARG_RMW);
        if (at->kind == IR_ARG_TEMP && owner[at->value] && bytes <= 4) O("SEG(%d, so%llu, %d, %d);\n", owner[at->value] - 1, (unsigned long long)at->value, bytes >> 1, write);
        else O("SEG_NONE();\n");
    }
    if (dest < 0 || p->args[dest].kind != IR_ARG_TEMP) return;
    unsigned long long d = p->args[dest].value;
    int g = -1, other = 0;
    if (c == IR_OP_ADD && (g = base_of(&p->args[3])) >= 0) other = 2;
    else if (c == IR_OP_ADD && (g = base_of(&p->args[2])) >= 0) other = 3;
    if (g >= 0) { O("so%llu = %s;\n", d, use_arg(&p->args[other])); owner[d] = (char)(g + 1); kept[d] = 1; return; }
    const IrArg *from = &p->args[2];
    if (c == IR_OP_MOV && from->kind == IR_ARG_TEMP && owner[from->value]) {
        O("so%llu = so%llu;\n", d, (unsigned long long)from->value);
        owner[d] = owner[from->value];
        kept[d] = 1;
        return;
    }
    if (c == IR_OP_ADD && from->kind == IR_ARG_TEMP && owner[from->value] && p->args[3].kind == IR_ARG_CONST) {
        O("so%llu = so%llu + %s;\n", d, (unsigned long long)from->value, use_arg(&p->args[3]));
        owner[d] = owner[from->value];
        kept[d] = 1;
        return;
    }
    owner[d] = 0;
}

static void op(FILE *o, Blk *b, const IrOp *p)
{
    IrOpcode c = p->code;
    const char *m = ir_forms[c].name;
    int w = ir_forms[c].flags & IR_SIZED ? (int)p->args[0].value : 32;
    const char *T = w == 64 ? "u64" : "u32", *S = w == 64 ? "s64" : "s32";
    int bits = w;
    if (ir_has_segments(addressing)) emit_segment_tracking(o, p);
    static const struct { IrOpcode c; const char *s; } bin[] = { {IR_OP_ADD,"+"},{IR_OP_SUB,"-"},{IR_OP_MUL,"*"},{IR_OP_AND,"&"},{IR_OP_OR,"|"},{IR_OP_XOR,"^"} };
    for (int i = 0; i < 6; i++) if (c == bin[i].c) { O("%s = %s %s %s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]), bin[i].s, use_arg(&p->args[3])); return; }
    if (c == IR_OP_INSN) {
        b->insn = (uint32_t)p->args[0].value;
        O("FIP(%s, %llu);\n", at(b, b->insn), (unsigned long long)p->args[1].value);
        O("LEFT(%d);\n", b->left);
        b->left -= b->left > 0;
    }
    else if (c == IR_OP_LABEL) O("X%08x_%llu: ;\n", b->key, (unsigned long long)p->args[0].value);
    else if (c == IR_OP_BR) O("goto X%08x_%llu;\n", b->key, (unsigned long long)p->args[0].value);
    else if (c == IR_OP_BRCOND) { const char *x = use_arg(&p->args[2]), *y = use_arg(&p->args[3]); O("if (%s) goto X%08x_%llu;\n", cond(&p->args[1], w, x, y), b->key, (unsigned long long)p->args[4].value); }
    else if (c == IR_OP_MOV && addressing == IR_FLAT32 && eip(&p->args[1]) && p->args[2].kind == IR_ARG_CONST) O("eip = AOT_EIP(%s);\n", use_arg(&p->args[2]));
    else if (c == IR_OP_MOV) O("%s = %s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_SETCOND) { const char *d = use_arg(&p->args[2]), *x = use_arg(&p->args[3]), *y = use_arg(&p->args[4]); O("%s = %s;\n", d, cond(&p->args[1], w, x, y)); }
    else if (c == IR_OP_MOVCOND) { const char *d = use_arg(&p->args[2]), *x = use_arg(&p->args[3]), *y = use_arg(&p->args[4]); O("%s = (%s) ? %s : %s;\n", d, cond(&p->args[1], w, x, y), use_arg(&p->args[5]), use_arg(&p->args[6])); }
    else if (c == IR_OP_SHL) O("%s = %s << (%s & %d);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]), bits - 1);
    else if (c == IR_OP_SHR) O("%s = %s >> (%s & %d);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]), bits - 1);
    else if (c == IR_OP_SAR) O("%s = (%s)((%s)%s >> (%s & %d));\n", use_arg(&p->args[1]), T, S, use_arg(&p->args[2]), use_arg(&p->args[3]), bits - 1);
    else if (c == IR_OP_ROTL) O("%s = rol32(%s, %s);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]));
    else if (c == IR_OP_ROTR) O("%s = ror32(%s, %s);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]));
    else if (c == IR_OP_NOT) O("%s = ~%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_NEG) O("%s = -%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_ANDC) O("%s = %s & ~%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]));
    else if (c == IR_OP_ORC) O("%s = %s | ~%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]));
    else if (c == IR_OP_EQV) O("%s = ~(%s ^ %s);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]));
    else if (c == IR_OP_SEXT8) O("%s = (%s)(%s)(s8)%s;\n", use_arg(&p->args[1]), T, S, use_arg(&p->args[2]));
    else if (c == IR_OP_SEXT16) O("%s = (%s)(%s)(s16)%s;\n", use_arg(&p->args[1]), T, S, use_arg(&p->args[2]));
    else if (c == IR_OP_SEXT32) O("%s = (u64)(s64)(s32)%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_ZEXT8) O("%s = (u8)%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_ZEXT16) O("%s = (u16)%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_ZEXT32 || c == IR_OP_LO32) O("%s = (u32)%s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_HI32) O("%s = (u32)(%s >> 32);\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_BSWAP32) O("%s = __builtin_bswap32(%s);\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_DEPOSIT) {
        int pos = (int)p->args[4].value, len = (int)p->args[5].value;
        uint64_t mk = (len == 64 ? ~0ull : (1ull << len) - 1) << pos;
        O("%s = (%s & ~(%s)0x%" PRIx64 "ull) | (((%s)%s << %d) & (%s)0x%" PRIx64 "ull);\n", use_arg(&p->args[1]), use_arg(&p->args[2]), T, mk, T, use_arg(&p->args[3]), pos, T, mk);
    }
    else if (c == IR_OP_EXTRACT) O("%s = (%s >> %d) & (%s)0x%" PRIx64 "ull;\n", use_arg(&p->args[1]), use_arg(&p->args[2]), (int)p->args[3].value, T, (int)p->args[4].value == 64 ? ~0ull : (1ull << (int)p->args[4].value) - 1);
    else if (c == IR_OP_SEXTRACT) O("%s = (%s)((%s)((%s)%s << %d) >> %d);\n", use_arg(&p->args[1]), T, S, T, use_arg(&p->args[2]), bits - (int)p->args[3].value - (int)p->args[4].value, bits - (int)p->args[4].value);
    else if (c == IR_OP_EXTRACT2) O("%s = (u32)((((u64)%s << 32) | %s) >> %d);\n", use_arg(&p->args[1]), use_arg(&p->args[3]), use_arg(&p->args[2]), (int)p->args[4].value);
    else if (c == IR_OP_CLZ) { const char *d = use_arg(&p->args[1]), *x = use_arg(&p->args[2]); O("%s = %s ? (u32)__builtin_clz(%s) : %s;\n", d, x, x, use_arg(&p->args[3])); }
    else if (c == IR_OP_CTZ) { const char *d = use_arg(&p->args[1]), *x = use_arg(&p->args[2]); O("%s = %s ? (u32)__builtin_ctz(%s) : %s;\n", d, x, x, use_arg(&p->args[3])); }
    else if (c == IR_OP_GETENV && p->args[1].value == IR_IGNORED) O("%s = AOT_IGNORED;\n", use_arg(&p->args[0]));
    else if (c == IR_OP_SETENV && p->args[0].value == IR_IGNORED) O("AOT_IGNORE(%s);\n", use_arg(&p->args[1]));
    else if (c == IR_OP_GETENV) O("%s = %s%s;\n", use_arg(&p->args[0]), (int)p->args[2].value == 16 ? "(u16)" : "", env(&p->args[1]));
    else if (c == IR_OP_SETENV) O("%s = %s;\n", env(&p->args[0]), use_arg(&p->args[1]));
    else if (c == IR_OP_LOAD) {
        int sz = 8 << p->args[3].value / 2; const char *rw = p->n > 4 && p->args[4].kind == IR_ARG_RMW ? "_FOR_UPDATE" : "";
        if (p->args[3].value & 1) O("%s = (%s)(%s)(s%d)LD%s%d(%s);\n", use_arg(&p->args[1]), T, S, sz, rw, sz, use_arg(&p->args[2]));
        else O("%s = LD%s%d(%s);\n", use_arg(&p->args[1]), rw, sz, use_arg(&p->args[2]));
    }
    else if (c == IR_OP_PLACE) O("%s = %s;\n", use_arg(&p->args[1]), use_arg(&p->args[2]));
    else if (c == IR_OP_PEEK) {
        const int sz = 8 << p->args[4].value / 2;
        O("%s = (u32)(%c%d)LD%d(%s + 0x%llx);\n", use_arg(&p->args[1]), p->args[4].value & 1 ? 's' : 'u', sz, sz, use_arg(&p->args[2]), (unsigned long long)p->args[3].value);
    }
    else if (c == IR_OP_FETCH_TO) {
        const int sz = 8 << p->args[3].value / 2;
        const unsigned long long at = p->args[2].value, next = at + sz / 8;
        if (ir_has_segments(addressing)) O("SEG_NONE();\n");
        if (addressing == IR_FLAT32) O("%s = s->rs + 0x%llx + (u32)(s%d)LD%d(s->rs + 0x%llx);\n", use_arg(&p->args[1]), next, sz, sz, at);
        else O("%s = (u16)(0x%llx + (u32)(s%d)LD%d(cs_base + 0x%llx));\n", use_arg(&p->args[1]), next, sz, sz, at);
    }
    else if (c == IR_OP_FETCH) {
        const int sz = 8 << p->args[3].value / 2;
        if (ir_has_segments(addressing)) O("SEG_NONE();\n");
        O("%s = (u32)(%c%d)LD%d(%s + 0x%llx);\n", use_arg(&p->args[1]), p->args[3].value & 1 ? 's' : 'u', sz, sz, addressing == IR_FLAT32 ? "s->rs" : "cs_base", (unsigned long long)p->args[2].value);
    }
    else if (c == IR_OP_STORE && qgen_pushes_return(whole, (int)(b - blk), (int)(p - b->ir->op), code)) O("ST32(%s, AOT_EIP(%s));\n", use_arg(&p->args[2]), use_arg(&p->args[1]));
    else if (c == IR_OP_STORE) O("ST%d(%s, %s);\n", (int)p->args[3].value, use_arg(&p->args[2]), use_arg(&p->args[1]));
    else if (c == IR_OP_FLAGS_ALL) O("%s = cc_all(%s, %s, %s, %s);\n", use_arg(&p->args[0]), use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]), use_arg(&p->args[4]));
    else if (c == IR_OP_FLAGS_C) O("%s = cc_c(%s, %s, %s, %s);\n", use_arg(&p->args[0]), use_arg(&p->args[1]), use_arg(&p->args[2]), use_arg(&p->args[3]), use_arg(&p->args[4]));
    else if (c == IR_OP_READ_EFLAGS) O("%s = cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | (s->eflags & ~0x30000u);\n", use_arg(&p->args[0]));
    else if (c == IR_OP_DIV || c == IR_OP_IDIV) {
        const char *sg = m[0] == 'i' ? "i" : ""; char sz = "bwl"[p->args[0].value];
        if (ir_has_segments(addressing)) O("if (rt_%sdiv%c_bad(eax, edx, %s)) goto interp;\n", sg, sz, use_arg(&p->args[1]));
        else O("if (rt_%sdiv%c_bad(eax, edx, %s)) INTERP(%s);\n", sg, sz, use_arg(&p->args[1]), at(b, b->insn));
        O("{ u64 r = rt_%sdiv%c(eax, edx, %s); eax = (u32)r; edx = (u32)(r >> 32); }\n", sg, sz, use_arg(&p->args[1]));
    }
    else if (c == IR_OP_AAM || c == IR_OP_AAD) O("eax = rt_%s(eax, %s); cc_dst = eax & 0xff;\n", m, use_arg(&p->args[0]));
    else if (c == IR_OP_AAA || c == IR_OP_AAS || c == IR_OP_DAA || c == IR_OP_DAS)
        O("{ u64 r = rt_%s(eax, cc_all(cc_dst, cc_src, cc_src2, cc_op)); eax = (u32)r; cc_src = (u32)(r >> 32); }\n", m);
    else if (c == IR_OP_RCL || c == IR_OP_RCR) O("{ u64 r = rt_%s%c(%s, %s, cc_src); %s = (u32)r; cc_src = (u32)(r >> 32); }\n", m, "bwl"[p->args[0].value], use_arg(&p->args[2]), use_arg(&p->args[3]), use_arg(&p->args[1]));
    else if (c == IR_OP_LCALL16) {
        O("{ u32 ns = %s, no = %s, sp = esp;\n", use_arg(&p->args[0]), use_arg(&p->args[1]));
        O("  sp -= 2; ST16(ss_base + (sp & 0xffff), s->sel[1]); sp -= 2; ST16(ss_base + (sp & 0xffff), %s);\n", use_arg(&p->args[2]));
        O("  esp = (esp & ~0xffffu) | (sp & 0xffff); eip = no; s->sel[1] = ns & 0xffff; cs_base = (ns & 0xffff) << 4; }\n");
    }
    else if (c == IR_OP_LEAVE) O("LEAVE();\n");
    else if (c == IR_OP_JUMP) { fprintf(o, "    "); jumpto(o, b, (uint32_t)p->args[0].value, p->args[0].kind == IR_ARG_MOVING_KEY); fprintf(o, "\n"); }
    else if (c == IR_OP_REP) { char sg[8]; ir_arg_text(&p->args[2], sg, sizeof sg); O("REP_SLOT(AOT_REPEAT(0x%02X, %u, %u, %u)%s, %s_base, 0x%llx);\n", (unsigned)p->args[0].value, (unsigned)p->args[1].value, (unsigned)p->args[2].value, (unsigned)p->args[3].value, ir_has_segments(addressing) ? " | AOT_REPEAT_CHECKED" : "", sg, (unsigned long long)p->args[4].value); }
    else if (c == IR_OP_NATIVE_IRET) O("NATIVE_IRET(0x%llx);\n", (unsigned long long)p->args[0].value);
    else if (c == IR_OP_NATIVE_INT) O("NATIVE_INT(0x%llx, 0x%llx, 0x%llx);\n", (unsigned long long)p->args[0].value, (unsigned long long)p->args[1].value, (unsigned long long)p->args[2].value);
    else if (c == IR_OP_NATIVE_POPF) O("NATIVE_POPF(0x%llx);\n", (unsigned long long)p->args[0].value);
    else if (c == IR_OP_SYSTEM && p->args[0].value == AOT_SYSTEM_CLI) O("SYSTEM_CLI();\n");
    else if (c == IR_OP_SYSTEM) O("SYSTEM(0x%x, %s, %s, 0x%x);\n", (unsigned)p->args[0].value, use_arg(&p->args[1]), use_arg(&p->args[2]), (unsigned)p->args[3].value);
    else if (c == IR_OP_NATIVE_STI) O("NATIVE_STI(0x%llx);\n", (unsigned long long)p->args[0].value);
    else if (c == IR_OP_PORT_READ || c == IR_OP_PORT_WRITE) O("PORT_%s(%u, %s, 0x%llx);\n", c == IR_OP_PORT_READ ? "READ" : "WRITE", (unsigned)p->args[0].value, use_arg(&p->args[1]), (unsigned long long)p->args[2].value);
    else if (c == IR_OP_COUNT) { b->left = (int)p->args[0].value; O("COUNT(%d);\n", b->left); }
    else if (c == IR_OP_COVERS || c == IR_OP_BUILT) return;
    else if (c == IR_OP_INTERP) {
        if (p->args[0].value != b->insn) O("LEFT(%d);\n", b->left);
        O("INTERP(%s);\n", at(b, (uint32_t)p->args[0].value));
    }
    else abort();
}

static void body(FILE *o, Blk *b)
{
    char *buf = NULL; size_t cap = 0;
    FILE *ops = open_memstream(&buf, &cap);
    memset(tmark, 0, sizeof tmark);
    memset(owner, 0, sizeof owner);
    memset(kept, 0, sizeof kept);
    for (int i = 0; i < b->ir->nop; i++) op(ops, b, &b->ir->op[i]);
    fclose(ops);
    if (b->ir->kind == IR_CODE)
        for (int i = 0; i < IR_MAX_TEMPS; i++) {
            if (tmark[i]) fprintf(o, "    %s t%d;\n", ttype[i] == 'q' ? "u64" : "u32", i);
            if (kept[i]) fprintf(o, "    u32 so%d;\n", i);
        }
    fputs(buf, o);
    free(buf);
}

static FILE *out_open(const char *outdir, const char *name)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", outdir, name);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    return f;
}

static void out_close(FILE *f, const char *outdir)
{
    int failed = ferror(f);
    if (fclose(f) || failed) { fprintf(stderr, "%s: write failed\n", outdir); exit(1); }
}

static int position(const Ir *ir, uint32_t key)
{
    int a = 0, b = ir->nblock - 1;
    while (a <= b) {
        int m = (a + b) / 2;
        if (ir->block[m].key == key) return m;
        if (ir->block[m].key < key) a = m + 1;
        else b = m - 1;
    }
    return -1;
}

typedef struct { uint32_t lo, hi; } Span;

static int by_start(const void *a, const void *b)
{
    uint32_t x = ((const Span *)a)->lo, y = ((const Span *)b)->lo;
    return (x > y) - (x < y);
}

static uint32_t linear(const Ir *ir, uint32_t key) { return ir_segment(ir, key) * (ir->addressing == IR_FLAT32 ? IR_FLAT32_OFFSET + 1 : 16) + ir_offset(ir, key); }

static int spans(const Ir *ir, int from, int to, Span **out)
{
    int n = to - from, k = 0, last = 0;
    for (int i = from; i < to; i++)
        for (int j = 0; j < ir->block[i].nop; j++) n += ir->block[i].op[j].code == IR_OP_COVERS;
    Span *s = malloc(n * sizeof *s);
    if (!s) abort();
    for (int i = from; i < to; i++) {
        const IrBlock *b = &ir->block[i];
        s[k++] = (Span){linear(ir, b->key), linear(ir, b->next)};
        for (int j = 0; j < b->nop; j++)
            if (b->op[j].code == IR_OP_COVERS) s[k++] = (Span){linear(ir, (uint32_t)b->op[j].args[0].value), linear(ir, (uint32_t)b->op[j].args[1].value)};
    }
    qsort(s, n, sizeof *s, by_start);
    for (int i = 1; i < n; i++) {
        if (s[i].lo > s[last].hi) s[++last] = s[i];
        else if (s[i].hi > s[last].hi) s[last].hi = s[i].hi;
    }
    *out = s;
    return last + 1;
}

int qgen_layout(const Ir *ir, int *fn, uint8_t *entry, int *first)
{
    int nf = 0, in_fn = 0; uint32_t pcs = ~0u;
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *c = &ir->block[i];
        entry[i] = c->seed != 0;
        if (ir_segment(ir, c->key) != pcs || c->proc || in_fn > 400) { first[nf++] = i; in_fn = 0; pcs = ir_segment(ir, c->key); entry[i] = 1; }
        fn[i] = nf - 1; in_fn++;
    }
    first[nf] = ir->nblock;
    for (int i = 0; i < ir->nblock; i++)
        for (int j = 0; j < ir->block[i].nop; j++) {
            const IrOp *o = &ir->block[i].op[j];
            if (o->code != IR_OP_JUMP) continue;
            int t = position(ir, (uint32_t)o->args[0].value);
            if (t >= 0 && (fn[t] != fn[i] || ir->block[t].key <= ir->block[i].key)) entry[t] = 1;
        }
    return nf;
}

int qgen_emit(const char *path, const char *outdir, long base, bool quiet, const uint8_t *const *segment)
{
    char error[512];
    Ir *ir = ir_read(path, error, sizeof error);
    if (!ir || (base >= 0 && !ir_bind_base(ir, (unsigned)base, error, sizeof error))) {
        fprintf(stderr, "%s: %s\n", path, error);
        ir_free(ir);
        return 1;
    }
    if (ir->addressing == IR_FLAT32 && !segment) {
        fprintf(stderr, "%s: a flat 32-bit program needs its CLE file\n", path);
        ir_free(ir);
        return 1;
    }
    const int bad = qgen_emit_ir(ir, outdir, quiet, segment);
    ir_free(ir);
    return bad;
}

int qgen_emit_ir(Ir *ir, const char *outdir, bool quiet, const uint8_t *const *segment)
{
    code = segment;
    whole = ir;
    nblk = ir->nblock;
    addressing = ir->addressing;
    blk = calloc(nblk + 1, sizeof *blk);
    for (int i = 0; i < nblk; i++) { blk[i].ir = &ir->block[i]; blk[i].key = ir->block[i].key; }
    int *first = malloc((nblk + 1) * sizeof *first), *fn = malloc((nblk + 1) * sizeof *fn);
    uint8_t *entry = malloc(nblk + 1);
    int nf = qgen_layout(ir, fn, entry, first);
    if (nf > 65535) {
        fprintf(stderr, "qgen-emit: %d functions, the limit is 65535\n", nf);
        free(fn);
        free(entry);
        free(first);
        free(blk);
        return 1;
    }
    for (int i = 0; i < nblk; i++) { blk[i].fn = fn[i]; blk[i].entry = entry[i]; }
    free(fn);
    free(entry);
    int entries = 0, insns = 0, interp = 0;
    FILE *tab = out_open(outdir, "aot_tab.inc");
    for (int i = 0; i < nf; i++) {
        int lab = 0;
        for (int j = first[i]; j < first[i + 1]; j++) {
            Blk *c = &blk[j];
            insns += c->ir->icount; interp += c->ir->kind == IR_INTERP;
            if (c->entry) { c->label = lab++; entries++; fprintf(tab, "E(0x%08x, %d, %d)\n", c->key, i, c->label); }
        }
        Span *span;
        int nspan = spans(ir, first[i], first[i + 1], &span);
        for (int j = 0; j < nspan; j++) fprintf(tab, "F(%d, 0x%x, 0x%x)\n", i, span[j].lo, span[j].hi);
        free(span);
    }
    out_close(tab, outdir);
    FILE *out[16];
    for (int i = 0; i < 16; i++) { char name[16]; snprintf(name, sizeof name, "aot_gen%d.c", i); out[i] = out_open(outdir, name); fprintf(out[i], "#include \"aot_gen.h\"\n"); }
    for (int i = 0; i < nf; i++) {
        FILE *o = out[i % 16];
        fprintf(o, "\nu32 aot_f%d(AotState *s, u32 entry)\n{\n    LOAD();\n    switch (entry) {\n", i);
        for (int j = first[i]; j < first[i + 1]; j++) if (blk[j].entry) fprintf(o, "    case %d: goto L%08x;\n", blk[j].label, blk[j].key);
        fprintf(o, "    default: __builtin_unreachable();\n    }\n");
        for (int j = first[i]; j < first[i + 1]; j++) {
            Blk *c = &blk[j];
            fprintf(o, "L%08x: {\n    \n", c->key);
            c->left = c->ir->kind == IR_CODE ? (int)c->ir->icount : 0;
            c->insn = ~0u;
            if (c->left) fprintf(o, "    COUNT(%d);\n", c->left);
            fprintf(o, "    LEFT(%d);\n", c->left);
            if (c->ir->kind == IR_CODE || !ir_has_segments(addressing)) fprintf(o, "    TAIL(0x%x, %u, %d);\n", offset(c->key), c->ir->next - c->key, most_steps(c->ir));
            body(o, c);
            fprintf(o, "}\n");
        }
        fprintf(o, "WRITE_BACK_AND_RETURN();\n}\n");
    }
    for (int i = 0; i < 16; i++) out_close(out[i], outdir);
    FILE *f = out_open(outdir, "aot_cfg.h");
    fprintf(f, "#define AOT_RELOC_EXITS %u\n", ir->reloc_exits);
    fputs("#define AOT_SEGMENTED_EXITS 1\n", f);
    if (addressing == IR_FLAT32) fputs("#define AOT_FLAT32 1\n", f);
    fprintf(f, "#define AOT_LO 0x%x\n#define AOT_HI 0x%x\n#define AOT_FUNCS %d\n#define AOT_ENTRIES %d\n", ir->lo, ir->hi, nf, entries);
    for (int i = 0; i < nf; i++) fprintf(f, "u32 aot_f%d(AotState *, u32);\n", i);
    out_close(f, outdir);
    if (!quiet) printf("functions %d blocks %d instructions %d interpreted blocks %d entries %d\n", nf, nblk, insns, interp, entries);
    free(first);
    free(blk);
    return 0;
}
