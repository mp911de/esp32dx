#include "tcg.c"
#include "exec/translator.h"
#include "../../runtime/aot_system.h"
#include "cle.h"
#include "ir.h"
#include "qgen.h"

static const uint8_t *aot_mem;

enum { B_CODE, B_NATIVE, B_INTERP };
enum { FPEMU_SEGMENT = 0x3c, FPEMU_WAIT, FPEMU_SHORTCUT };
enum { VMM_SERVICE = 0x20, VMM_SERVICE_NUMBER = 4, VMM_JUMPS = 0x80 };
typedef struct Blk {
    uint32_t key;
    int kind;
    uint32_t next;
    GString *c;
    GArray *jumps;
    int icount;
    const struct Blk *text;
    IrBlock *parsed;
} Blk;

static GHashTable *aot_blk, *aot_proc, *aot_entry, *aot_open, *aot_endings;
static GQueue *aot_work;
enum { PATCH_VALUES = 4, PATCH_RUN = 4, FETCHED = 40, FETCHED_TO = 35 };
typedef struct {
    uint32_t at;
    int size, count;
    uint8_t value[PATCH_VALUES];
} Patch;
static GHashTable *aot_patches, *aot_unfollowed_shadows, *aot_illegal_insns;
static int aot_first_label;
typedef struct {
    uint32_t start, next, place;
    int insn;
} Built;
static Built *aot_built;

static uint8_t aot_split[0x110000 + 16], aot_insn_state[0x110000 + 16];

enum { INSNS = 400, RESERVE_TEMPS = 2 };
enum { NO_SHADOW = ~0 };
enum { INSN_PLAIN, INSN_REP, INSN_INTERP_OR_NATIVE, INSN_STARTS_BLOCK };
enum { INSN_UNTRIED, INSN_INTERPRETED, INSN_HOLE, INSN_EMPTY };
enum { EMPTY_BYTES = 16 };
enum { FIXUP_NONE, FIXUP_FIRST_BYTE, FIXUP_SECOND_BYTE };
enum { COLLECTION_SETTLED, COLLECTION_RESTART };
typedef struct {
    enum { SEGMENT_OWN, SEGMENT_CONSTANT, SEGMENT_UNKNOWN } segment_state;
    enum { OFFSET_UNKNOWN, OFFSET_OF_JUMP, OFFSET_OF_FAR_CALL } offset_state;
    uint32_t segment, offset;
    bool relative;
} Target;
typedef struct {
    GArray *pc;
    int count;
} Run;
typedef struct {
    uint64_t id;
    const uint32_t *pc;
    int count, failed;
    uint32_t unmarked;
    Blk block;
    IrBlock parsed;
} Part;
static GHashTable *aot_runs, *aot_parts, *aot_parsed, *aot_length;
static uint32_t aot_cs, aot_start_pc, aot_lo, aot_hi;
static int aot_fail_insn, aot_collection;
static char aot_error[1024];

static const uint32_t *aot_fixups;
static size_t aot_nfixup;
static bool aot_resident, aot_guesses, aot_functions = true;
static enum QgenMode aot_mode;
static uint32_t aot_segment(uint32_t key) { return key >> (aot_mode == QGEN_FLAT32 ? IR_FLAT32_SHIFT : 16); }
static uint32_t aot_offset(uint32_t at) { return at & (aot_mode == QGEN_FLAT32 ? IR_FLAT32_OFFSET : 0xffff); }
static uint32_t aot_key(uint32_t segment, uint32_t offset) { return segment << (aot_mode == QGEN_FLAT32 ? IR_FLAT32_SHIFT : 16) | aot_offset(offset); }
static uint32_t aot_origin(uint32_t segment) { return aot_mode == QGEN_FLAT32 ? aot_lo : segment * 16; }

#define LIN(k) (aot_origin(aot_segment(k)) + aot_offset(k))
#define P(k) GUINT_TO_POINTER(k)
static bool has(GHashTable *h, uint32_t k) { return g_hash_table_contains(h, P(k)); }
static uint8_t aot_live[0x110000 + 16], aot_word[0x110000 + 16];

static bool aot_is_hole(uint32_t at) { return aot_insn_state[at] >= INSN_HOLE || aot_word[at]; }
static Patch *aot_patch(uint32_t pc) { return g_hash_table_lookup(aot_patches, P(pc)); }

static int aot_prefix(uint32_t pc, int *rep, int *seg, int *os32)
{
    int n = 0;
    *rep = 0; *seg = -1; *os32 = 0;
    for (;; n++) {
        switch (aot_mem[pc + n]) {
        case 0x26: *seg = R_ES; break;
        case 0x2e: *seg = R_CS; break;
        case 0x36: *seg = R_SS; break;
        case 0x3e: *seg = R_DS; break;
        case 0x64: *seg = R_FS; break;
        case 0x65: *seg = R_GS; break;
        case 0x66: *os32 |= 1; break;
        case 0x67: *os32 |= 2; break;
        case 0xf2: case 0xf3: *rep = aot_mem[pc + n]; break;
        default: return n;
        }
        if (n > 8) return n;
    }
}


static bool aot_leaves_segment(uint32_t pc, int prefixes, int os)
{
    const uint8_t *at = aot_mem + pc + prefixes;
    const bool wide = at[0] == 0x0f && at[1] >= 0x80 && at[1] <= 0x8f;
    if (aot_mode != QGEN_REAL_MODE || !(os & 1) || !(wide || at[0] == 0xe8 || at[0] == 0xe9)) return false;
    return pc + prefixes + wide + 5 - aot_origin(aot_cs) + ldl_le_p(at + 1 + wide) > 0xffff;
}

static int aot_stop_class(uint32_t pc)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    uint8_t op = aot_mem[pc + n], m = aot_mem[pc + n + 1];
    if (aot_insn_state[pc] != INSN_UNTRIED || aot_leaves_segment(pc, n, os)) return INSN_INTERP_OR_NATIVE;
    if (rep && ((op >= 0xa4 && op <= 0xa7) || (op >= 0xaa && op <= 0xaf))) return INSN_REP;
    if (rep == 0xf3 && op >= 0x6c && op <= 0x6f) return INSN_REP;
    if (aot_mode == QGEN_FLAT32 && os & 1 && ((op >= 0x70 && op <= 0x7f) || (op >= 0xe0 && op <= 0xe3) || op == 0xe8 || op == 0xe9 || op == 0xeb ||
        (op == 0x0f && m >= 0x80 && m <= 0x8f) || (op == 0xff && ((m >> 3) & 7) == 2))) return INSN_INTERP_OR_NATIVE;
    switch (op) {
    case 0x9d: case 0xcc: case 0xcd: case 0xce: case 0xcf: case 0xe4 ... 0xe7: case 0xec ... 0xef:
    case 0x6c ... 0x6f: case 0xf4: case 0xfb: case 0x62: case 0x63: case 0xf0: case 0xf1: case 0xd8 ... 0xdf: case 0x9b:
        return INSN_INTERP_OR_NATIVE;
    case 0xfa:
        return aot_mode != QGEN_REAL_MODE ? INSN_INTERP_OR_NATIVE : INSN_PLAIN;
    case 0x0f:
        if (m >= 0xc8 && m <= 0xcf && !(os & 1) == (aot_mode == QGEN_FLAT32)) return INSN_PLAIN;
        return m <= 0x3f || m == 0xa2 || m == 0xaa || m >= 0xc0 ? INSN_INTERP_OR_NATIVE : INSN_PLAIN;
    case 0xf6: case 0xf7:
        return ((m >> 3) & 7) >= 6 ? INSN_STARTS_BLOCK : INSN_PLAIN;
    }
    return INSN_PLAIN;
}

static bool aot_fpemu(uint32_t pc) { return aot_mem[pc] == 0xcd && aot_mem[pc + 1] >= 0x34 && aot_mem[pc + 1] <= 0x3e; }

static uint32_t aot_after_operand(uint32_t pc, uint32_t end)
{
    if (aot_mode == QGEN_FLAT32 || !aot_fpemu(pc) || aot_mem[pc + 1] == FPEMU_WAIT) return end;
    if (aot_mem[pc + 1] == FPEMU_SHORTCUT) return end + 1;
    end += aot_mem[pc + 1] == FPEMU_SEGMENT;
    const uint8_t mode = aot_mem[end] >> 6, base = aot_mem[end] & 7;
    return end + 1 + (mode == 1 ? 1 : mode == 2 || (!mode && base == 6) ? 2 : 0);
}

static int aot_is_stop(uint32_t pc)
{
    return aot_stop_class(pc) != INSN_PLAIN || aot_patch(pc) || aot_split[pc] || has(aot_blk, aot_key(aot_cs, pc - aot_origin(aot_cs)));
}

static const char *const aot_seg[6] = { "es", "cs", "ss", "ds", "fs", "gs" };
#define OFF(f) offsetof(CPUX86State, f)

static const char *ir_cond(TCGCond c)
{
    switch (c) {
    case TCG_COND_NEVER: return "never"; case TCG_COND_ALWAYS: return "always";
    case TCG_COND_EQ: return "eq"; case TCG_COND_NE: return "ne";
    case TCG_COND_LT: return "lt"; case TCG_COND_GE: return "ge"; case TCG_COND_LE: return "le"; case TCG_COND_GT: return "gt";
    case TCG_COND_LTU: return "ltu"; case TCG_COND_GEU: return "geu"; case TCG_COND_LEU: return "leu"; case TCG_COND_GTU: return "gtu";
    default: return "bad";
    }
}

static GHashTable *aot_marked;
static unsigned aot_base;

static int aot_mark_of(TCGTemp *t)
{
    return GPOINTER_TO_INT(g_hash_table_lookup(aot_marked, t));
}

static char *aot_digits(char *end, uint64_t v, unsigned base)
{
    do *--end = "0123456789abcdef"[v % base]; while (v /= base);
    return end;
}

static void G_GNUC_PRINTF(2, 3) aot_out(GString *to, const char *format, ...)
{
    char number[24], *end = number + sizeof number - 1;
    va_list list;
    va_start(list, format);
    *end = 0;
    for (const char *at = format; *at; at++) {
        size_t plain = strcspn(at, "%");
        g_string_append_len(to, at, (gssize)plain);
        at += plain;
        if (!*at) break;
        switch (*++at) {
        case 's': g_string_append(to, va_arg(list, const char *)); break;
        case 'c': g_string_append_c(to, (char)va_arg(list, int)); break;
        case 'u': g_string_append(to, aot_digits(end, va_arg(list, unsigned), 10)); break;
        case 'x': g_string_append(to, aot_digits(end, va_arg(list, unsigned), 16)); break;
        case 'd': {
            int v = va_arg(list, int);
            if (v < 0) g_string_append_c(to, '-');
            g_string_append(to, aot_digits(end, v < 0 ? 0u - (unsigned)v : (unsigned)v, 10));
            break; }
        default: g_assert_not_reached();
        }
    }
    va_end(list);
}

#define OUT(...) aot_out(b->c, __VA_ARGS__)

static const char *ir_arg(TCGContext *s, TCGArg a)
{
    static char b[16][40]; static int k;
    char *r = b[k++ & 15], *end = r + sizeof b[0] - 1;
    TCGTemp *t = arg_temp(a);
    if (t->kind == TEMP_GLOBAL && !aot_mark_of(t)) {
        *r = '%';
        g_strlcpy(r + 1, t->name, sizeof b[0] - 1);
        return r;
    }
    *end = 0;
    if (aot_mark_of(t)) {
        *--end = aot_mark_of(t);
        end = aot_digits(end, (uint32_t)t->val, 16);
        *--end = '$';
    } else if (t->kind == TEMP_CONST) {
        end = aot_digits(end, t->type == TCG_TYPE_I64 ? (uint64_t)t->val : (uint32_t)t->val, 16);
        *--end = '$';
        if (t->type == TCG_TYPE_I64) *--end = '$';
    } else {
        end = aot_digits(end, temp_idx(t), 10);
        *--end = t->type == TCG_TYPE_I64 ? 'q' : 't';
    }
    return end;
}

static const char *ir_env(intptr_t off)
{
    for (int i = 0; i < 6; i++) if (off == OFF(segs[i].selector)) { static char r[8]; sprintf(r, "sel%d", i); return r; }
    if (off == OFF(eflags)) return "eflags";
    if (off == OFF(df)) return "df";
    if (off == OFF(hflags)) return "ignored";
    return NULL;
}

static void aot_jump_key(Blk *b, uint32_t k, bool relative)
{
    if (relative) g_array_append_val(b->jumps, k);
    g_string_append_printf(b->c, "jump %08x%s\n", k, relative && aot_mode != QGEN_FLAT32 ? "!" : "");
}

static void aot_jump(Blk *b, uint32_t ip) { aot_jump_key(b, aot_key(aot_cs, ip), true); }

static void aot_jump_to(Blk *b, const Target *t)
{
    bool known = t->offset_state != OFFSET_UNKNOWN && t->segment_state != SEGMENT_UNKNOWN;
    uint32_t key = aot_key(t->segment, t->offset);
    if (t->offset_state == OFFSET_OF_FAR_CALL) known &= LIN(key) >= aot_lo && LIN(key) < aot_hi;
    else if (aot_mode == QGEN_FLAT32) known &= t->offset <= IR_FLAT32_OFFSET;
    if (known) aot_jump_key(b, key, t->relative);
    else g_string_append(b->c, "leave\n");
}

#define A(i) ir_arg(s, op->args[i])

static bool aot_emit_helper_call(TCGContext *s, TCGOp *op, Blk *b, Target *target)
{
    const char *n = tcg_call_info(op)->name;
    int o = TCGOP_CALLO(op);
    if (!strcmp(n, "lookup_tb_ptr")) return true;
    if (!strcmp(n, "cc_compute_all")) OUT("flags_all %s %s %s %s %s\n", A(0), A(1), A(2), A(3), A(4));
    else if (!strcmp(n, "cc_compute_c")) OUT("flags_c %s %s %s %s %s\n", A(0), A(1), A(2), A(3), A(4));
    else if (!strcmp(n, "read_eflags")) OUT("read_eflags %s\n", A(0));
    else if (!strncmp(n, "div", 3) || !strncmp(n, "idiv", 4)) {
        char sz = n[n[0] == 'i' ? 4 : 3];
        if (sz == 'q') return false;
        OUT("%s %c %s\n", n[0] == 'i' ? "idiv" : "div", sz, A(o + 1));
    }
    else if (!strcmp(n, "aam") || !strcmp(n, "aad")) OUT("%s %s\n", n, A(o + 1));
    else if (!strcmp(n, "aaa") || !strcmp(n, "aas") || !strcmp(n, "daa") || !strcmp(n, "das")) OUT("%s\n", n);
    else if (!strncmp(n, "rcl", 3) || !strncmp(n, "rcr", 3)) {
        if (n[3] == 'q') return false;
        OUT("%c%c%c %c %s %s %s\n", n[0], n[1], n[2], n[3], A(0), A(o + 1), A(o + 2));
    }
    else if (!strcmp(n, "lcall_real")) {
        TCGTemp *sh = arg_temp(op->args[o + 3]);
        if (sh->kind != TEMP_CONST || sh->val != 0) return false;
        TCGTemp *cs = arg_temp(op->args[o + 1]), *ip = arg_temp(op->args[o + 2]);
        if (cs->kind == TEMP_CONST && ip->kind == TEMP_CONST)
            *target = (Target){ SEGMENT_CONSTANT, OFFSET_OF_FAR_CALL, (uint32_t)cs->val, ip->val & 0xffff, aot_mark_of(cs) != 0 };
        else target->offset_state = OFFSET_UNKNOWN;
        OUT("lcall16 %s %s %s\n", A(o + 1), A(o + 2), A(o + 4));
    }
    else if (!strcmp(n, "load_seg")) {
        TCGTemp *segment = arg_temp(op->args[o + 1]);
        if (segment->kind != TEMP_CONST) return false;
        OUT("system %x %s $0 0\n", AOT_SYSTEM_SEGMENT + (unsigned)segment->val, A(o + 2));
    }
    else if (!strcmp(n, "lcall_protected") || !strcmp(n, "ljmp_protected")) {
        const bool call = n[1] == 'c';
        TCGTemp *shift = arg_temp(op->args[o + 3]), *next = arg_temp(op->args[o + (call ? 4 : 3)]);
        if (shift->kind != TEMP_CONST || next->kind != TEMP_CONST) return false;
        OUT("system %x %s %s %x\n", (call ? AOT_SYSTEM_CALL : AOT_SYSTEM_JUMP) | (call && shift->val ? AOT_SYSTEM_WIDE : 0), A(o + 2), A(o + 1), (uint32_t)next->val);
    }
    else if (!strcmp(n, "lret_protected")) {
        TCGTemp *shift = arg_temp(op->args[o + 1]);
        if (shift->kind != TEMP_CONST) return false;
        OUT("system %x %s $0 0\n", AOT_SYSTEM_RETURN | (shift->val ? AOT_SYSTEM_WIDE : 0), A(o + 2));
    }
    else return false;
    return true;
}

static bool aot_rmw(TCGOp *ld)
{
    TCGArg addr = ld->args[1];
    for (TCGOp *o = QTAILQ_NEXT(ld, link); o && o->opc != INDEX_op_insn_start; o = QTAILQ_NEXT(o, link)) {
        if ((o->opc == INDEX_op_qemu_st_i32 || o->opc == INDEX_op_qemu_st_i64) && o->args[1] == addr) return true;
        if (o->opc == INDEX_op_call || o->opc == INDEX_op_set_label || o->opc == INDEX_op_br) continue;
        const TCGOpDef *d = &tcg_op_defs[o->opc];
        for (int i = 0; i < d->nb_oargs; i++) if (o->args[i] == addr) return false;
    }
    return false;
}

static bool aot_pushes_selector(uint32_t pc)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    uint8_t op = aot_mem[pc + n], m = aot_mem[pc + n + 1];
    return aot_mode == QGEN_FLAT32 && !(os & 1) && (op == 0x06 || op == 0x0e || op == 0x16 || op == 0x1e || (op == 0x0f && (m == 0xa0 || m == 0xa8)));
}

static void aot_reserve(TCGContext *s, Blk *b, uint32_t pc)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    const uint8_t *const at = aot_mem + pc + n;
    const uint32_t ip = aot_offset(pc - aot_origin(aot_cs)), size = !(os & 1) == (aot_mode == QGEN_FLAT32) ? 4 : 2, level = at[0] == 0xc8 ? at[3] & 31 : 0;
    if (at[0] == 0x60 || level) OUT("system %x $%x $%x %x\n", AOT_SYSTEM_ROOM, AOT_ROOM(level ? level + 1 : 8, size, level ? level - 1 : 0), level ? lduw_le_p(at + 1) : 0, ip);
    else if (at[0] == 0xc8 && lduw_le_p(at + 1)) {
        const int last = s->nb_temps;
        OUT("sub 32 t%d %s $%x\n", last, "%esp", size + lduw_le_p(at + 1));
        if (aot_mode != QGEN_FLAT32) OUT("zext16 32 t%d t%d\n", last, last);
        OUT("add 32 t%d t%d %s\nload 32 t%d t%d 8u\nstore 32 t%d t%d 8\n", last, last, "%ss_base", last + 1, last, last + 1, last);
    }
}

static bool aot_emit(TCGContext *s, Blk *b)
{
    TCGOp *op;
    int insn = 0;
    uint32_t pc = 0;
    Target target = { SEGMENT_OWN, OFFSET_UNKNOWN, aot_cs, 0, true };
    QTAILQ_FOREACH(op, &s->ops, link) {
        const TCGOpDef *d = &tcg_op_defs[op->opc];
        TCGArg *a = op->args;
        int no = d->nb_oargs;
        int w = d->flags & TCG_OPF_64BIT ? 64 : 32;
        if (op->opc != INDEX_op_call && op->opc != INDEX_op_insn_start)
            for (int i = 0; i < no; i++)
                if (arg_temp(a[i])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[i])->name, "eip")) target.offset_state = OFFSET_UNKNOWN;
#define G1(OPC, N) case glue(glue(INDEX_op_, OPC), _i32): case glue(glue(INDEX_op_, OPC), _i64): OUT(N " %d %s %s\n", w, A(0), A(1)); break;
#define G2(OPC, N) case glue(glue(INDEX_op_, OPC), _i32): case glue(glue(INDEX_op_, OPC), _i64): OUT(N " %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        switch (op->opc) {
        case INDEX_op_insn_start: insn++; pc = a[0]; if (aot_built) { OUT("insn %x %u\n", (unsigned)aot_built->insn++, (unsigned)a[1]); break; } OUT("insn %x %u\n", (unsigned)aot_offset(a[0] - aot_origin(aot_cs)), (unsigned)a[1]); aot_reserve(s, b, pc); break;
        case INDEX_op_discard: case INDEX_op_mb: break;
        case INDEX_op_set_label:
            OUT("label %d\n", aot_first_label + arg_label(a[0])->id);
            target.offset_state = OFFSET_UNKNOWN;
            if (target.segment_state == SEGMENT_CONSTANT) target.segment_state = SEGMENT_UNKNOWN;
            break;
        case INDEX_op_br: OUT("br %d\n", aot_first_label + arg_label(a[0])->id); break;
        case INDEX_op_brcond_i32: case INDEX_op_brcond_i64:
            OUT("brcond %d %s %s %s %d\n", w, ir_cond(a[2]), A(0), A(1), aot_first_label + arg_label(a[3])->id); break;
        case INDEX_op_mov_i32:
            if (arg_temp(a[0])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[0])->name, "eip") && arg_temp(a[1])->kind == TEMP_CONST) {
                target.offset_state = OFFSET_OF_JUMP; target.offset = arg_temp(a[1])->val;
                if (aot_built) {
                    if (target.offset != aot_built->next) { aot_fail_insn = insn; return false; }
                    OUT("add 32 t1 t1 $%x\nmov 32 %s t1\n", aot_built->next - aot_built->place, "%eip");
                    break;
                }
            }

        case INDEX_op_mov_i64: OUT("mov %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_setcond_i32: case INDEX_op_setcond_i64: OUT("setcond %d %s %s %s %s\n", w, ir_cond(a[3]), A(0), A(1), A(2)); break;
        case INDEX_op_movcond_i32: case INDEX_op_movcond_i64:
            OUT("movcond %d %s %s %s %s %s %s\n", w, ir_cond(a[5]), A(0), A(1), A(2), A(3), A(4)); break;
        G2(add, "add") G2(sub, "sub") G2(mul, "mul") G2(and, "and") G2(or, "or") G2(xor, "xor")
        G2(shl, "shl") G2(shr, "shr") G2(sar, "sar")
        case INDEX_op_rotl_i32: OUT("rotl %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        case INDEX_op_rotr_i32: OUT("rotr %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        G1(not, "not") G1(neg, "neg") G2(andc, "andc") G2(orc, "orc") G2(eqv, "eqv")
        G1(ext8s, "sext8") G1(ext16s, "sext16") G1(ext8u, "zext8") G1(ext16u, "zext16")
        case INDEX_op_ext32s_i64: case INDEX_op_ext_i32_i64: OUT("sext32 %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_ext32u_i64: case INDEX_op_extu_i32_i64: OUT("zext32 %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_extrl_i64_i32: OUT("lo32 %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_extrh_i64_i32: OUT("hi32 %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_bswap32_i32: OUT("bswap32 %d %s %s\n", w, A(0), A(1)); break;
        case INDEX_op_deposit_i32: case INDEX_op_deposit_i64: OUT("deposit %d %s %s %s %d %d\n", w, A(0), A(1), A(2), (int)a[3], (int)a[4]); break;
        case INDEX_op_extract_i32: case INDEX_op_extract_i64: OUT("extract %d %s %s %d %d\n", w, A(0), A(1), (int)a[2], (int)a[3]); break;
        case INDEX_op_sextract_i32: case INDEX_op_sextract_i64: OUT("sextract %d %s %s %d %d\n", w, A(0), A(1), (int)a[2], (int)a[3]); break;
        case INDEX_op_extract2_i32: OUT("extract2 %d %s %s %s %d\n", w, A(0), A(1), A(2), (int)a[3]); break;
        case INDEX_op_clz_i32: OUT("clz %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        case INDEX_op_ctz_i32: OUT("ctz %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        case INDEX_op_ld_i32: case INDEX_op_ld16u_i32: case INDEX_op_ld8u_i32: {
            const char *n = ir_env(a[2]);
            if (!n) { aot_fail_insn = insn; return false; }
            OUT("getenv %s %s %d\n", A(0), n, op->opc == INDEX_op_ld16u_i32 ? 16 : op->opc == INDEX_op_ld8u_i32 ? 8 : 32); break; }
        case INDEX_op_st_i32: case INDEX_op_st16_i32: {
            const char *n = ir_env(a[2]);
            if (!n) { aot_fail_insn = insn; return false; }
            if (a[2] == offsetof(CPUX86State, segs[R_CS].selector)) {
                target.segment_state = arg_temp(a[0])->kind == TEMP_CONST ? SEGMENT_CONSTANT : SEGMENT_UNKNOWN;
                target.segment = (uint16_t)arg_temp(a[0])->val;
                target.relative = aot_mark_of(arg_temp(a[0])) != 0;
            }
            OUT("setenv %s %s\n", n, A(0)); break; }
        case INDEX_op_qemu_ld_i32: case INDEX_op_qemu_ld_i64: {
            if (a[2] >> FETCHED == 1) {
                static const char *const width[] = { [IR_8U] = "8u", [IR_8S] = "8s", [IR_16U] = "16u", [IR_16S] = "16s", [IR_32U] = "32u" };
                const bool to = a[2] >> FETCHED_TO & 1;
                if (aot_built && to) { aot_fail_insn = insn; return false; }
                if (aot_built) OUT("peek 32 %s t0 %x %s\n", A(0), (unsigned)(uint32_t)arg_temp(a[1])->val - aot_built->start, width[a[2] >> 32 & 7]);
                else if (to) OUT("fetch_to 32 %s %x %s\n", A(0), (unsigned)(uint32_t)arg_temp(a[1])->val, width[a[2] >> 32 & 7]);
                else OUT("fetch 32 %s %x %s\n", A(0), (unsigned)(uint32_t)arg_temp(a[1])->val, width[a[2] >> 32 & 7]);
                break;
            }
            MemOp m = get_memop(a[2]);
            int sz = 8 << (m & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return false; }
            OUT("load %d %s %s %d%c%s\n", w, A(0), A(1), sz, m & MO_SIGN ? 's' : 'u', aot_rmw(op) ? " rmw" : "");
            break; }
        case INDEX_op_qemu_st_i32: case INDEX_op_qemu_st_i64: {
            int sz = 8 << (get_memop(a[2]) & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return false; }
            if (aot_pushes_selector(pc)) sz = 16;
            OUT("store %d %s %s %d\n", w, A(0), A(1), sz); break; }
        case INDEX_op_call:
            if (!aot_emit_helper_call(s, op, b, &target)) { aot_fail_insn = insn; return false; }
            if (strstr(tcg_call_info(op)->name, "_protected") || (strstr(tcg_call_info(op)->name, "call_") && strcmp(tcg_call_info(op)->name, "lcall_real"))) target.offset_state = OFFSET_UNKNOWN;
            break;
        case INDEX_op_goto_tb: break;
        case INDEX_op_exit_tb: case INDEX_op_goto_ptr:
            if (!aot_built || target.offset_state != OFFSET_OF_JUMP) aot_jump_to(b, &target);
            break;
        default: aot_fail_insn = insn; return false;
        }
    }
    return true;
}

static void aot_queue_block(uint32_t key, bool entry)
{
    uint32_t l = LIN(key);
    if (l < aot_lo || l >= aot_hi || aot_is_hole(l) || aot_live[l]) return;
    if (entry) g_hash_table_add(aot_entry, P(key));
    if (has(aot_blk, key)) return;
    g_queue_push_tail(aot_work, P(key));
}

static uint8_t *aot_reloc;
static unsigned aot_reloc_exits;

static int aot_fixup_in(uint32_t pc, uint32_t end)
{
    for (uint32_t at = pc; at < end; at++) if (aot_reloc[at] == FIXUP_FIRST_BYTE && !aot_live[at]) return at;
    return -1;
}

static void aot_mark_operand(TCGContext *s, TCGOp *op, int i, char mark)
{
    TCGTemp *old = arg_temp(op->args[i]), *t = tcg_temp_alloc(s);
    t->base_type = old->base_type;
    t->type = old->type;
    t->kind = TEMP_CONST;
    t->temp_allocated = 1;
    t->val = old->val;
    op->args[i] = temp_arg(t);
    g_hash_table_insert(aot_marked, t, GINT_TO_POINTER(mark));
}

static bool aot_const(TCGArg a, uint32_t value)
{
    TCGTemp *t = arg_temp(a);
    return t->kind == TEMP_CONST && (uint32_t)t->val == value;
}

static TCGOp *aot_insn_end(TCGOp *start)
{
    TCGOp *op = QTAILQ_NEXT(start, link);
    while (op && op->opc != INDEX_op_insn_start) op = QTAILQ_NEXT(op, link);
    return op;
}

static void aot_mark_sources(TCGContext *s, uint32_t endpc)
{
    TCGOp *start;
    g_hash_table_remove_all(aot_marked);
    QTAILQ_FOREACH(start, &s->ops, link) {
        if (start->opc != INDEX_op_insn_start) continue;
        TCGOp *end = aot_insn_end(start), *hit = NULL;
        uint32_t pc = start->args[0];
        int at = aot_fixup_in(pc, end ? end->args[0] : endpc);
        if (at < 0) continue;
        bool far = aot_mem[pc] == 0x9a || aot_mem[pc] == 0xea;
        for (TCGOp *op = QTAILQ_NEXT(start, link); op != end; op = QTAILQ_NEXT(op, link)) {
            if (op->opc != INDEX_op_mov_i32 || !aot_const(op->args[1], lduw_le_p(aot_mem + at))) continue;
            TCGOp *next = QTAILQ_NEXT(op, link);
            if (far && !(next && next->opc == INDEX_op_mov_i32 && arg_temp(next->args[1])->kind == TEMP_CONST)) continue;
            hit = op;
        }
        if (hit) aot_mark_operand(s, hit, 1, '!');
    }
}

static bool aot_is_cs_base(TCGArg a)
{
    return arg_temp(a)->kind == TEMP_GLOBAL && !strcmp(arg_temp(a)->name, "cs_base");
}

static void aot_mark_ljmp(TCGContext *s, uint32_t endpc)
{
    TCGOp *start;
    QTAILQ_FOREACH(start, &s->ops, link) {
        if (start->opc != INDEX_op_insn_start || aot_mem[start->args[0]] != 0xea) continue;
        TCGOp *end = aot_insn_end(start);
        int at = aot_fixup_in(start->args[0], end ? end->args[0] : endpc);
        if (at < 0) continue;
        uint32_t word = lduw_le_p(aot_mem + at);
        for (TCGOp *op = QTAILQ_NEXT(start, link); op != end; op = QTAILQ_NEXT(op, link)) {
            if (op->opc == INDEX_op_st_i32 && op->args[2] == offsetof(CPUX86State, segs[R_CS].selector) && aot_const(op->args[0], word))
                aot_mark_operand(s, op, 0, '!');
            else if (op->opc == INDEX_op_mov_i32 && aot_is_cs_base(op->args[0]) && aot_const(op->args[1], word * 16))
                aot_mark_operand(s, op, 1, '^');
        }
    }
}

static bool aot_insn_marked(TCGOp *start, TCGOp *end)
{
    uint32_t pc = start->args[0];
    int rep, seg, os;
    uint8_t op = aot_mem[pc + aot_prefix(pc, &rep, &seg, &os)];
    bool value = false, selector = false, base = false;
    for (TCGOp *o = QTAILQ_NEXT(start, link); o != end; o = QTAILQ_NEXT(o, link)) {
        if (o->opc == INDEX_op_deposit_i32) value |= aot_mark_of(arg_temp(o->args[2])) != 0;
        else if (o->opc == INDEX_op_qemu_st_i32) value |= aot_mark_of(arg_temp(o->args[0])) != 0;
        else if (o->opc == INDEX_op_st_i32) selector |= aot_mark_of(arg_temp(o->args[0])) != 0;
        else if (o->opc == INDEX_op_mov_i32 && aot_is_cs_base(o->args[0])) base |= aot_mark_of(arg_temp(o->args[1])) != 0;
        else if (o->opc == INDEX_op_call && !strcmp(tcg_call_info(o)->name, "lcall_real"))
            selector |= aot_mark_of(arg_temp(o->args[TCGOP_CALLO(o) + 1])) != 0, base = true;
    }
    return op == 0x9a || op == 0xea ? selector && base : value;
}

static uint32_t aot_unmarked_pc(TCGContext *s, uint32_t endpc)
{
    TCGOp *start;
    if (!aot_reloc) return 0;
    QTAILQ_FOREACH(start, &s->ops, link) {
        if (start->opc != INDEX_op_insn_start) continue;
        TCGOp *end = aot_insn_end(start);
        if (aot_fixup_in(start->args[0], end ? end->args[0] : endpc) >= 0 && !aot_insn_marked(start, end)) return start->args[0];
    }
    return 0;
}

static bool aot_assume_protected_mode;

static int aot_translate(CPUState *cpu, TCGContext *s, uint32_t key, int max, uint32_t *end)
{
    static TranslationBlock tb;
    memset(&tb, 0, sizeof tb);
    uint32_t pc = LIN(key);
    uint32_t off = pc & 0xfff;
    tb.pc = pc - off; tb.cs_base = aot_origin(aot_segment(key)) - off;
    tb.flags = HF_ADDSEG_MASK | HF_MP_MASK | HF_OSFXSR_MASK | (aot_mode == QGEN_FLAT32 ? HF_PE_MASK | HF_CS32_MASK | HF_SS32_MASK
               : aot_mode != QGEN_REAL_MODE || aot_assume_protected_mode ? HF_PE_MASK | 3 << HF_CPL_SHIFT : 0);
    tb.cflags = CF_NOIRQ;
    tb_set_page_addr0(&tb, tb.pc); tb_set_page_addr1(&tb, -1);
    aot_start_pc = pc;
    s->gen_tb = &tb;
    if (sigsetjmp(s->jmp_trans, 0)) return -1;
    tcg_func_start(s);
    s->cpu = cpu;
    gen_intermediate_code(cpu, &tb, &max, tb.pc, (void *)(aot_mem + pc));
    s->cpu = NULL;
    { TCGOp *o; QTAILQ_FOREACH(o, &s->ops, link) if (o->opc == INDEX_op_insn_start) o->args[0] += off; }
    *end = pc + tb.size;
    return 0;
}

enum { SITE = 4 };
static uint8_t *aot_object;
static uint8_t aot_unfit[0x110000 + 16], aot_referred[0x110000 + 16], aot_foreign[IR_OBJECTS];
static TCGv_i32 aot_base_of[IR_OBJECTS];
static const uint32_t aot_away = 0x51300000, aot_apart[IR_OBJECTS] = { 0x01100000, 0x02300000, 0x04700000, 0x08900000 };

static void aot_object_globals(TCGContext *s)
{
    static const char *const name[IR_OBJECTS] = { "object0", "object1", "object2", "object3" };
    if (aot_base_of[0]) return;
    tcg_func_start(s);
    for (int i = 0; i < IR_OBJECTS; i++) aot_base_of[i] = tcg_global_mem_new_i32(cpu_env, OFF(dr[0]) + 4 * i, name[i]);
}

static bool aot_has_site(uint32_t pc, uint32_t end)
{
    for (uint32_t at = pc; aot_object && at < end; at++) if (aot_object[at]) return true;
    return false;
}

static void aot_find_foreign(uint32_t segment)
{
    memset(aot_foreign, 0, sizeof aot_foreign);
    memset(aot_referred, 0, sizeof aot_referred);
    for (uint32_t at = aot_lo; aot_object && at + SITE <= aot_hi; at++) {
        if (!aot_object[at]) continue;
        const uint32_t to = ldl_le_p(aot_mem + at);
        if (to < aot_hi - aot_lo && !has(aot_open, aot_key(segment, to))) aot_foreign[aot_object[at] - 1] = 1;
        at += SITE - 1;
    }
    for (uint32_t at = aot_lo; aot_object && at + SITE <= aot_hi; at++) {
        if (!aot_object[at]) continue;
        const uint32_t to = ldl_le_p(aot_mem + at);
        if (to < aot_hi - aot_lo && !aot_foreign[aot_object[at] - 1]) aot_referred[aot_lo + to] = 1;
        at += SITE - 1;
    }
}

static void aot_move_sites(uint32_t pc, uint32_t end, bool apart, bool back)
{
    for (uint32_t at = pc; at + SITE <= end; at++) {
        if (!aot_object[at]) continue;
        uint8_t *site = (uint8_t *)aot_mem + at;
        const uint32_t by = aot_away + (apart ? aot_apart[aot_object[at] - 1] : 0);
        stl_le_p(site, ldl_le_p(site) + (back ? 0u - by : by));
        at += SITE - 1;
    }
}

typedef struct {
    TCGOpcode opc;
    int first;
} Shown;
typedef struct {
    bool constant;
    uint32_t value;
} ShownArg;

static int aot_temps_of(const TCGOp *op)
{
    if (op->opc == INDEX_op_insn_start) return 0;
    if (op->opc == INDEX_op_call) return TCGOP_CALLO(op) + TCGOP_CALLI(op);
    return tcg_op_defs[op->opc].nb_oargs + tcg_op_defs[op->opc].nb_iargs;
}

static void aot_show(TCGContext *s, GArray *shown, GArray *args)
{
    TCGOp *op;
    QTAILQ_FOREACH(op, &s->ops, link) {
        const Shown one = { op->opc, (int)args->len };
        g_array_append_val(shown, one);
        for (int i = 0, n = aot_temps_of(op); i < n; i++) {
            const TCGTemp *t = arg_temp(op->args[i]);
            const ShownArg a = { t && t->kind == TEMP_CONST, t && t->kind == TEMP_CONST ? (uint32_t)t->val : 0 };
            g_array_append_val(args, a);
        }
    }
}

static bool aot_rebase(TCGContext *s, TCGOp *op, int i, uint32_t by)
{
    TCGTemp *t = arg_temp(op->args[i]);
    int k = 0;
    while (k < IR_OBJECTS && aot_apart[k] != by) k++;
    if (k == IR_OBJECTS || t->type != TCG_TYPE_I32) return false;
    const TCGv_i32 sum = tcg_temp_ebb_new_i32();
    TCGOp *add = tcg_op_insert_before(s, op, INDEX_op_add_i32, 3);
    add->args[0] = tcgv_i32_arg(sum);
    add->args[1] = tcgv_i32_arg(aot_base_of[k]);
    add->args[2] = tcgv_i32_arg(tcg_constant_i32((int32_t)((uint32_t)t->val - aot_away)));
    op->args[i] = tcgv_i32_arg(sum);
    return true;
}

static void aot_rebase_all(TCGContext *s, const GArray *shown, const GArray *args)
{
    TCGOp *op, *next;
    guint at = 0;
    uint32_t pc = 0;
    QTAILQ_FOREACH_SAFE(op, &s->ops, link, next) {
        const Shown *was = &g_array_index(shown, Shown, at);
        if (op->opc == INDEX_op_insn_start) pc = op->args[0];
        const int n = aot_temps_of(op), end = at + 1 < shown->len ? was[1].first : (int)args->len;
        if (at++ >= shown->len || was->opc != op->opc || end - was->first != n) {
            aot_unfit[pc] = 1;
            return;
        }
        for (int i = 0; i < n; i++) {
            const TCGTemp *t = arg_temp(op->args[i]);
            const ShownArg *a = &g_array_index(args, ShownArg, was->first + i);
            const bool constant = t && t->kind == TEMP_CONST;
            if (constant != a->constant) aot_unfit[pc] = 1;
            else if (constant && a->value != (uint32_t)t->val && !aot_rebase(s, op, i, a->value - (uint32_t)t->val)) aot_unfit[pc] = 1;
        }
    }
}

static int aot_generate(CPUState *cpu, TCGContext *s, uint32_t key, int max, uint32_t *end)
{
    int status = aot_translate(cpu, s, key, max, end);
    const uint32_t pc = LIN(key), last = *end;
    if (status || !aot_has_site(pc, last)) return status;
    g_autoptr(GArray) shown = g_array_new(false, false, sizeof(Shown)), args = g_array_new(false, false, sizeof(ShownArg));
    aot_move_sites(pc, last, true, false);
    status = aot_translate(cpu, s, key, max, end);
    if (!status) aot_show(s, shown, args);
    aot_move_sites(pc, last, true, true);
    if (status) return status;
    aot_move_sites(pc, last, false, false);
    status = aot_translate(cpu, s, key, max, end);
    aot_move_sites(pc, last, false, true);
    if (status || sigsetjmp(s->jmp_trans, 0)) return -1;
    aot_rebase_all(s, shown, args);
    return 0;
}

static bool aot_any_live(uint32_t from, uint32_t to)
{
    while (from < to && !aot_live[from]) from++;
    return from < to;
}

static bool aot_is_label(const TCGOp *op, int i)
{
    const TCGOpcode c = op->opc;
    return (c == INDEX_op_set_label && !i) || (c == INDEX_op_br && !i) || ((c == INDEX_op_brcond_i32 || c == INDEX_op_brcond_i64) && i == 3);
}

static void aot_print_op(GString *to, const TCGOp *op)
{
    const TCGOpDef *d = &tcg_op_defs[op->opc];
    const int temps = op->opc == INDEX_op_call ? TCGOP_CALLO(op) + TCGOP_CALLI(op) : d->nb_oargs + d->nb_iargs;
    const int all = op->opc == INDEX_op_call ? temps + 2 : d->nb_args;
    g_string_append_printf(to, "%d", op->opc);
    for (int i = 0; i < all; i++) {
        const TCGTemp *t = i < temps ? arg_temp(op->args[i]) : NULL;
        if (t && t->kind == TEMP_CONST) g_string_append_printf(to, " $%llx", (unsigned long long)t->val);
        else if (t) g_string_append_printf(to, " %d", (int)temp_idx((TCGTemp *)t));
        else g_string_append_printf(to, " %llx", (unsigned long long)(aot_is_label(op, i) ? (TCGArg)arg_label(op->args[i])->id : op->args[i]));
    }
    g_string_append_c(to, '\n');
}

static bool aot_follows;

static bool aot_operand(TCGContext *s, TCGOp *start, TCGOp *end, uint32_t at, uint32_t bytes, uint32_t value, bool last, GString *to)
{
    enum { PLAIN, WIDE, TARGET, KINDS };
    TCGTemp *is[KINDS] = { NULL };
    const TCGv_i32 temp[KINDS] = { tcg_temp_new_i32(), tcg_temp_new_i32(), tcg_temp_new_i32() };
    const uint32_t sign = bytes == 4 ? value : bytes == 2 ? (uint32_t)(int16_t)value : (uint32_t)(int8_t)value;
    const uint32_t target = (aot_offset(at - aot_origin(aot_cs)) + bytes + sign) & (aot_mode == QGEN_FLAT32 ? 0xffffffff : 0xffff);
    for (TCGOp *op = QTAILQ_NEXT(start, link); op != end; op = QTAILQ_NEXT(op, link)) {
        const TCGOpDef *d = &tcg_op_defs[op->opc];
        const int from = op->opc == INDEX_op_call ? TCGOP_CALLO(op) : d->nb_oargs, temps = from + (op->opc == INDEX_op_call ? TCGOP_CALLI(op) : d->nb_iargs);
        for (int i = from; i < temps; i++) {
            const TCGTemp *t = arg_temp(op->args[i]);
            if (t->kind != TEMP_CONST || t->type != TCG_TYPE_I32) continue;
            const int k = (uint32_t)t->val == value ? PLAIN : (uint32_t)t->val == sign ? WIDE : last && (uint32_t)t->val == target ? TARGET : KINDS;
            if (k == KINDS) continue;
            is[k] = tcgv_i32_temp(temp[k]);
            op->args[i] = temp_arg(is[k]);
        }
        aot_print_op(to, op);
    }
    for (int k = 0; k < KINDS; k++) {
        if (!is[k]) continue;
        TCGOp *load = tcg_op_insert_after(s, start, INDEX_op_qemu_ld_i32, 3);
        load->args[0] = temp_arg(is[k]);
        load->args[1] = temp_arg(tcg_constant_internal(TCG_TYPE_I32, aot_offset(at - aot_origin(aot_cs))));
        load->args[2] = (TCGArg)1 << FETCHED | (TCGArg)(k == TARGET) << FETCHED_TO | (TCGArg)(bytes == 4 ? IR_32U : (bytes == 2 ? IR_16U : IR_8U) + (k != PLAIN)) << 32 | make_memop_idx(MO_32, 0);
    }
    aot_follows |= is[TARGET] != NULL;
    return is[PLAIN] || is[WIDE] || is[TARGET];
}

static bool aot_open_operands(TCGContext *s, uint32_t last, GString *to, int *insn)
{
    if (sigsetjmp(s->jmp_trans, 0)) return false;
    for (TCGOp *start = QTAILQ_FIRST(&s->ops), *next; start; start = next) {
        if (start->opc != INDEX_op_insn_start) {
            next = QTAILQ_NEXT(start, link);
            continue;
        }
        next = aot_insn_end(start);
        ++*insn;
        const uint32_t from = start->args[0], end = next ? next->args[0] : last;
        g_string_append_printf(to, "@%x\n", from);
        for (uint32_t at = from; at < end; at++) {
            if (!aot_live[at]) continue;
            uint32_t n = 1, value = 0;
            while (at + n < end && aot_live[at + n] == n + 1) n++;
            memcpy(&value, aot_mem + at, n);
            if (aot_live[at] != 1 || n == 3 || n > 4 || (at + n == end && aot_live[end] > 1) || !aot_operand(s, start, next, at, n, value, at + n == end, to)) return false;
            at += n - 1;
        }
    }
    return true;
}

static int aot_operands(CPUState *cpu, TCGContext *s, uint32_t key, int count, uint32_t *end)
{
    static const uint32_t probe[2] = { 0x9bd3a5e9, 0xacb7c6d5 };
    const uint32_t pc = LIN(key), was = *end;
    if (!aot_any_live(pc, was)) return 0;
    uint8_t *mem = (uint8_t *)aot_mem;
    g_autofree uint8_t *kept = g_memdup2(mem + pc, was - pc);
    g_autoptr(GString) one = g_string_new(""), two = g_string_new("");
    GString *text[2] = { one, two };
    int failed = 0;
    for (int k = 0; k < 2 && !failed; k++) {
        for (uint32_t at = pc; at < was; at++)
            if (aot_live[at]) mem[at] = (uint8_t)(probe[k] >> 8 * (aot_live[at] - 1));
        if (aot_generate(cpu, s, key, count, end) < 0 || *end != was) failed = 1;
        int insn = 0;
        if (!failed && !aot_open_operands(s, was, text[k], &insn)) failed = insn;
    }
    memcpy(mem + pc, kept, was - pc);
    if (failed || !strcmp(one->str, two->str)) return failed;
    int insn = 0;
    for (const char *a = one->str, *b = two->str; *a && *a == *b; a++, b++) insn += *a == '@';
    return MAX(insn, 1);
}

static TCGTemp *aot_global(TCGContext *s, const char *name)
{
    int i = 0;
    while (i < s->nb_globals && (s->temps[i].kind != TEMP_GLOBAL || strcmp(s->temps[i].name, name))) i++;
    return i < s->nb_globals ? &s->temps[i] : NULL;
}

static bool aot_touches(const TCGOp *op)
{
    return op->opc == INDEX_op_qemu_st_i32 || op->opc == INDEX_op_qemu_st_i64 || ((op->opc == INDEX_op_qemu_ld_i32 || op->opc == INDEX_op_qemu_ld_i64) && op->args[2] >> FETCHED != 1);
}

static bool aot_rotates(const TCGOp *op)
{
    return op->opc == INDEX_op_call && (!strncmp(tcg_call_info(op)->name, "rcl", 3) || !strncmp(tcg_call_info(op)->name, "rcr", 3));
}

static bool aot_sets(const TCGOp *op, int i, uint32_t lazy)
{
    const TCGTemp *t = arg_temp(op->args[i]);
    if (t->kind != TEMP_GLOBAL || !strcmp(t->name, "eip")) return false;
    return strcmp(t->name, "cc_op") || op->opc != INDEX_op_mov_i32 || !aot_const(op->args[1], lazy);
}

static TCGOp *aot_copy(TCGContext *s, TCGOp *op, bool after, TCGTemp *to, TCGTemp *from)
{
    TCGOp *mov = after ? tcg_op_insert_after(s, op, INDEX_op_mov_i32, 2) : tcg_op_insert_before(s, op, INDEX_op_mov_i32, 2);
    mov->args[0] = temp_arg(to);
    mov->args[1] = temp_arg(from);
    return mov;
}

static void aot_settle(TCGContext *s, TCGOp *start, TCGOp *end)
{
    enum { HELD = 16 };
    TCGTemp *home[HELD], *now[HELD], *const carry = aot_global(s, "cc_src");
    TCGOp *last = NULL, *next;
    int held = 0;
    bool early = false, sets = false;
    for (TCGOp *op = QTAILQ_NEXT(start, link); op != end; op = QTAILQ_NEXT(op, link)) {
        if (aot_touches(op)) last = op, early |= sets;
        if (op->opc == INDEX_op_set_label || op->opc == INDEX_op_br || op->opc == INDEX_op_brcond_i32 || op->opc == INDEX_op_brcond_i64) break;
        sets |= aot_rotates(op);
        for (int i = 0; op->opc != INDEX_op_call && op->opc != INDEX_op_discard && i < tcg_op_defs[op->opc].nb_oargs; i++) sets |= aot_sets(op, i, start->args[1]);
        for (int i = 0; op->opc == INDEX_op_call && i < TCGOP_CALLO(op); i++) sets |= aot_sets(op, i, start->args[1]);
    }
    if (!early) return;
    TCGOp *tail = last;
    for (TCGOp *op = QTAILQ_NEXT(start, link); op != last; op = next) {
        next = QTAILQ_NEXT(op, link);
        if (op->opc == INDEX_op_insn_start) continue;
        if (op->opc == INDEX_op_discard) {
            TCGOp *moved = tcg_op_insert_after(s, tail, INDEX_op_discard, 1);
            moved->args[0] = op->args[0];
            tail = moved;
            tcg_op_remove(s, op);
            continue;
        }
        const bool call = op->opc == INDEX_op_call;
        const int outs = call ? TCGOP_CALLO(op) : tcg_op_defs[op->opc].nb_oargs, all = aot_temps_of(op);
        for (int i = outs; i < all; i++)
            for (int k = 0; k < held; k++) if (arg_temp(op->args[i]) == home[k]) op->args[i] = temp_arg(now[k]);
        if (aot_rotates(op)) {
            TCGTemp *const was = tcgv_i32_temp(tcg_temp_new_i32());
            int k = 0;
            while (k < held && home[k] != carry) k++;
            aot_copy(s, op, false, was, carry);
            if (k < held) aot_copy(s, op, false, carry, now[k]);
            else home[held] = carry, now[held++] = tcgv_i32_temp(tcg_temp_new_i32());
            aot_copy(s, aot_copy(s, op, true, now[k], carry), true, carry, was);
            continue;
        }
        for (int i = 0; i < outs; i++) {
            if (!aot_sets(op, i, start->args[1])) continue;
            int k = 0;
            while (k < held && home[k] != arg_temp(op->args[i])) k++;
            if (k == held) {
                tcg_debug_assert(held < HELD);
                home[held] = arg_temp(op->args[i]);
                now[held++] = tcgv_i32_temp(tcg_temp_new_i32());
            }
            op->args[i] = temp_arg(now[k]);
        }
    }
    for (int i = 0, all = aot_temps_of(last); i < all; i++)
        for (int k = 0; k < held; k++) if (arg_temp(last->args[i]) == home[k]) {
            if (i < tcg_op_defs[last->opc].nb_oargs) home[k] = home[--held], now[k] = now[held], k--;
            else last->args[i] = temp_arg(now[k]);
        }
    for (int k = 0; k < held; k++) tail = aot_copy(s, tail, true, home[k], now[k]);
}

static void aot_settle_all(TCGContext *s)
{
    for (TCGOp *op = QTAILQ_FIRST(&s->ops); op; op = QTAILQ_NEXT(op, link))
        if (op->opc == INDEX_op_insn_start) aot_settle(s, op, aot_insn_end(op));
}

static bool aot_optimize_and_mark(TCGContext *s, uint32_t end)
{
    if (sigsetjmp(s->jmp_trans, 0)) return false;
    aot_settle_all(s);
    if (aot_reloc && aot_mode == QGEN_REAL_MODE) aot_mark_sources(s, end);
    tcg_optimize(s);
    reachable_code_pass(s);
    liveness_pass_0(s);
    liveness_pass_1(s);
    if (s->nb_indirects > 0 && liveness_pass_2(s)) liveness_pass_1(s);
    if (aot_reloc && aot_mode == QGEN_REAL_MODE) aot_mark_ljmp(s, end);
    return s->nb_temps + RESERVE_TEMPS <= TCG_MAX_TEMPS;
}

static bool aot_illegal(TCGContext *s)
{
    TCGOp *op;
    QTAILQ_FOREACH(op, &s->ops, link)
        if (op->opc == INDEX_op_call && !strncmp(tcg_call_info(op)->name, "raise_exception", 15) && aot_const(op->args[TCGOP_CALLO(op) + 1], EXCP06_ILLOP)) return true;
    return false;
}

static bool aot_legal_when_protected(CPUState *cpu, TCGContext *s, uint32_t key, uint32_t *end)
{
    aot_assume_protected_mode = true;
    const bool legal = !aot_translate(cpu, s, key, 1, end) && !aot_illegal(s);
    aot_assume_protected_mode = false;
    return legal;
}

static bool aot_insn_falls_through(uint32_t pc)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    const uint8_t *const at = aot_mem + pc + n, group = at[1] >> 3 & 7;
    if (aot_mode == QGEN_FLAT32 && at[0] == 0xcd && at[1] == VMM_SERVICE) return !(at[3] & VMM_JUMPS);
    return at[0] != 0xc2 && at[0] != 0xc3 && at[0] != 0xca && at[0] != 0xcb && at[0] != 0xcf && at[0] != 0xe9 && at[0] != 0xea && at[0] != 0xeb && (at[0] != 0xff || (group != 4 && group != 5));
}

static uint32_t aot_insn_after(CPUState *cpu, TCGContext *s, uint32_t key)
{
    uint32_t end = GPOINTER_TO_UINT(g_hash_table_lookup(aot_length, P(key)));
    if (end) return end;
    if (aot_generate(cpu, s, key, 1, &end) < 0) end = LIN(key) + 1;
    else if (aot_illegal(s) && !aot_legal_when_protected(cpu, s, key, &end)) g_hash_table_add(aot_illegal_insns, P(LIN(key)));
    g_hash_table_insert(aot_length, P(key), P(end));
    return end;
}

static Run *aot_decode_run(CPUState *cpu, TCGContext *s, uint32_t key)
{
    uint32_t end;
    int max = INSNS;
    while (aot_generate(cpu, s, key, max, &end) < 0) if (!(max /= 2)) return NULL;
    Run *run = g_new0(Run, 1);
    run->pc = g_array_new(false, false, 4);
    TCGOp *op;
    QTAILQ_FOREACH(op, &s->ops, link) if (op->opc == INDEX_op_insn_start) {
        uint32_t pc = op->args[0];
        g_array_append_val(run->pc, pc);
    }
    run->count = run->pc->len;
    g_array_append_val(run->pc, end);
    g_hash_table_insert(aot_runs, P(key), run);
    return run;
}

static bool aot_parse(const Blk *b, IrBlock *into)
{
    for (const char *at = b->c->str; (at = strchr(at, '\n')); at++) into->room++;
    into->op = g_new(IrOp, into->room);
    for (char *line = b->c->str, *end; (end = strchr(line, '\n')); line = end + 1) {
        *end = 0;
        bool good = ir_add_op(into, line);
        if (!good) snprintf(aot_error, sizeof aot_error, "block %08x: bad operation %s", b->key, line);
        *end = '\n';
        if (!good) return false;
    }
    return true;
}

static void aot_free_run(gpointer data)
{
    Run *run = data;
    g_array_free(run->pc, true);
    g_free(run);
}

static void aot_free_part(gpointer data)
{
    Part *part = data;
    g_string_free(part->block.c, true);
    g_array_free(part->block.jumps, true);
    g_free(part->parsed.op);
    g_free(part);
}

static void aot_free_parsed(gpointer data)
{
    IrBlock *b = data;
    g_free(b->op);
    g_free(b);
}

static void aot_free_block(gpointer data)
{
    Blk *b = data;
    g_string_free(b->c, true);
    g_array_free(b->jumps, true);
    g_free(b);
}

static void aot_forget_parts(void)
{
    g_hash_table_remove_all(aot_parts);
    g_hash_table_remove_all(aot_parsed);
    qgen_forget();
}

static Part *aot_part(CPUState *cpu, TCGContext *s, uint32_t key, int max)
{
    Run *run = g_hash_table_lookup(aot_runs, P(key));
    bool fresh = !run;
    if (fresh && !(run = aot_decode_run(cpu, s, key))) return NULL;
    const uint32_t *pc = (const uint32_t *)run->pc->data;
    int n = 1;
    while (n < MIN(run->count, max) && !aot_is_stop(pc[n])) n++;
    uint64_t id = (uint64_t)key << 32 | n;
    Part *part = g_hash_table_lookup(aot_parts, &id);
    if (part) return part;
    uint32_t end = pc[n];
    if (!(fresh && n == run->count) && aot_generate(cpu, s, key, n, &end) < 0) return NULL;
    part = g_new0(Part, 1);
    *part = (Part){ .id = id, .pc = pc, .count = n, .block = { .key = key, .c = g_string_new(""), .jumps = g_array_new(false, false, 4) } };
    if (!(part->failed = aot_operands(cpu, s, key, n, &end)) && !aot_optimize_and_mark(s, end)) part->failed = n / 2 + 1;
    g_hash_table_insert(aot_parts, &part->id, part);
    if (part->failed) return part;
    if (!aot_emit(s, &part->block)) part->failed = aot_fail_insn;
    else if (aot_mode == QGEN_REAL_MODE) part->unmarked = aot_unmarked_pc(s, end);
    return part;
}

static bool aot_dynamic_site(uint32_t pc, uint32_t end)
{
    if (aot_unfit[pc]) return true;
    for (uint32_t at = pc - SITE + 1; at < end; at++) if (aot_object[at] && (at < pc || at + SITE > end)) return true;
    return false;
}

static bool aot_dynamic_insn(uint32_t pc, uint32_t end)
{
    if (aot_object && end - pc <= 15 && aot_dynamic_site(pc, end)) return true;
    if (end < pc || end - pc > 15 || aot_reloc[pc] == FIXUP_SECOND_BYTE) return true;
    for (uint32_t at = pc; at < end; at++) {
        if (aot_reloc[at] != FIXUP_FIRST_BYTE || aot_live[at]) continue;
        if (aot_mode != QGEN_REAL_MODE) return true;
        int rep, seg, os;
        uint32_t opcode = pc + aot_prefix(pc, &rep, &seg, &os);
        if (opcode >= end || rep || (os & 1)) return true;
        uint8_t op = aot_mem[opcode];
        if (((op >= 0xb8 && op <= 0xbf) || op == 0x68) && end == opcode + 3 && at == opcode + 1) continue;
        if ((op == 0x9a || op == 0xea) && end == opcode + 5 && at == opcode + 3) continue;
        if (op == 0xc7 && end >= opcode + 4 && !(aot_mem[opcode + 1] & 0x38) && at == end - 2) continue;
        return true;
    }
    return false;
}

static uint32_t aot_over_word(const uint32_t *pc, int count, uint32_t end)
{
    for (int i = 0; i < count; i++) {
        const uint32_t next = i + 1 < count ? pc[i + 1] : end;
        for (uint32_t at = pc[i]; at < next; at++) {
            const uint32_t word = at + 1 - aot_word[at];
            if (aot_word[at] && (word <= pc[i] || word + 2 != next)) return pc[i];
        }
    }
    return 0;
}

static uint32_t aot_dynamic_pc(const uint32_t *pc, int count, uint32_t end)
{
    if (!aot_reloc) return 0;
    for (int i = 0; i < count; i++) if (aot_dynamic_insn(pc[i], i + 1 < count ? pc[i + 1] : end)) return pc[i];
    return 0;
}

static uint32_t aot_wrapping_pc(const uint32_t *pc, int count, uint32_t end)
{
    uint32_t top = aot_mode == QGEN_FLAT32 ? aot_hi : MIN(aot_hi, aot_cs * 16 + 0xffff);
    if (end <= top) return 0;
    int i = 0;
    while (i + 1 < count && pc[i + 1] <= top) i++;
    return pc[i];
}

static uint32_t aot_port(Blk *b, uint32_t key)
{
    int rep, seg, os, n = aot_prefix(LIN(key), &rep, &seg, &os);
    const uint32_t pc = LIN(key) + n;
    const uint8_t op = aot_mem[pc];
    char port[8];
    if (rep || aot_insn_state[LIN(key)] != INSN_UNTRIED || (op & 0xf4) != 0xe4) return 0;
    const uint32_t next = pc + (op & 8 ? 1 : 2) - aot_origin(aot_cs);
    if (op & 8) strcpy(port, "%edx");
    else sprintf(port, "$%x", aot_mem[pc + 1]);
    OUT("insn %x 0\nport_%s %d %s %x\n", aot_offset(key), op & 2 ? "write" : "read", op & 1 ? ((os & 1) != (aot_mode == QGEN_FLAT32) ? 4 : 2) : 1, port, aot_offset(next));
    aot_jump(b, next);
    return next + aot_origin(aot_cs);
}

static uint32_t aot_system(Blk *b, uint32_t key)
{
    int rep, seg, os, n = aot_prefix(LIN(key), &rep, &seg, &os);
    const uint32_t pc = LIN(key) + n;
    const uint8_t op = aot_mem[pc];
    const bool wide = !(os & 1) == (aot_mode == QGEN_FLAT32), service = aot_mode == QGEN_FLAT32 && op == 0xcd && aot_mem[pc + 1] == VMM_SERVICE;
    if (aot_mode == QGEN_REAL_MODE || rep || aot_insn_state[LIN(key)] != INSN_UNTRIED || service) return 0;
    const int what = op == 0xcc || op == 0xcd ? AOT_SYSTEM_INT : op == 0xcf ? AOT_SYSTEM_IRET : op == 0x9d ? AOT_SYSTEM_POPF :
                     op == 0xfa ? AOT_SYSTEM_CLI : op == 0xfb ? AOT_SYSTEM_STI : 0;
    if (!what) return 0;
    const uint32_t next = pc + (op == 0xcd ? 2 : 1) - aot_origin(aot_cs);
    const bool sized = op == 0xcf || op == 0x9d;
    OUT("insn %x 0\nsystem %x $%x $0 %x\n", aot_offset(key), what | (sized && wide ? AOT_SYSTEM_WIDE : 0), op == 0xcd ? aot_mem[pc + 1] : op == 0xcc ? 3 : 0, aot_offset(next));
    if (what == AOT_SYSTEM_INT || what == AOT_SYSTEM_IRET) OUT("leave\n");
    else aot_jump(b, next);
    return aot_after_operand(pc, next + aot_origin(aot_cs));
}

static bool aot_variants(CPUState *cpu, TCGContext *s, Blk *b, const Part *part)
{
    const uint32_t pc = part->pc[part->count], origin = aot_origin(aot_cs);
    const Patch *patch = aot_patch(pc);
    if (!patch || part->count > PATCH_RUN || strstr(part->block.c->str, "store ") || aot_wrapping_pc(&pc, 1, pc + patch->size)) return false;
    uint8_t *byte = (uint8_t *)aot_mem + patch->at;
    const uint8_t was = *byte;
    bool any = false;
    for (int i = 0; i < patch->count; i++) {
        const int other = aot_first_label++;
        uint32_t end, word = 0;
        *byte = patch->value[i];
        if (aot_stop_class(pc) == INSN_PLAIN && !aot_generate(cpu, s, b->key, part->count + 1, &end) && end == pc + patch->size && !aot_operands(cpu, s, b->key, part->count + 1, &end)) {
            Blk one = { .key = b->key, .c = g_string_new(""), .jumps = g_array_new(false, false, 4) };
            if (aot_optimize_and_mark(s, end) && aot_emit(s, &one)) {
                any = true;
                memcpy(&word, aot_mem + pc, patch->size);
                OUT("insn %x 0\nadd 32 t0 %s $%x\nload 32 t1 t0 %du\nbrcond 32 ne t1 $%x %d\ncount %d\n%slabel %d\n",
                    aot_offset(b->key), "%cs_base", pc - origin, 8 * patch->size, word, other, part->count + 1, one.c->str, other);
                g_array_append_vals(b->jumps, one.jumps->data, one.jumps->len);
            }
            g_string_free(one.c, true);
            g_array_free(one.jumps, true);
            aot_first_label += s->nb_labels;
        }
        *byte = was;
    }
    aot_first_label = 0;
    OUT("count %d\n", part->count);
    return any;
}

static int aot_switch(CPUState *cpu, TCGContext *s, Blk *b, Patch *patch)
{
    const uint32_t pc = LIN(b->key);
    uint8_t *byte = (uint8_t *)aot_mem + pc;
    const uint8_t was = *byte;
    Part *part = aot_part(cpu, s, b->key, INSNS);
    while (part && part->failed > 1) part = aot_part(cpu, s, b->key, part->failed - 1);
    if (!part || part->failed) return 0;
    OUT("insn %x 0\nfetch 32 t0 %x 8u\n", aot_offset(b->key), pc - aot_origin(aot_cs));
    for (int i = 0; i < patch->count; i++) {
        const int other = aot_first_label++, count = i ? 1 : part->count;
        uint32_t end;
        *byte = patch->value[i];
        if (aot_stop_class(pc) == INSN_PLAIN && !aot_generate(cpu, s, b->key, count, &end) && !aot_operands(cpu, s, b->key, count, &end)) {
            Blk one = { .key = b->key, .c = g_string_new(""), .jumps = g_array_new(false, false, 4) };
            if (aot_optimize_and_mark(s, end) && aot_emit(s, &one)) {
                OUT("brcond 32 ne t0 $%x %d\ncount %d\n%slabel %d\n", patch->value[i], other, count, one.c->str, other);
                g_array_append_vals(b->jumps, one.jumps->data, one.jumps->len);
            }
            g_string_free(one.c, true);
            g_array_free(one.jumps, true);
            aot_first_label += s->nb_labels;
        }
        *byte = was;
    }
    aot_first_label = 0;
    g_autofree char *covers = g_strdup_printf("covers %08x %08x\n", b->key, aot_key(aot_cs, part->pc[part->count] - aot_origin(aot_cs)));
    OUT("%sinterp %x\n", covers, aot_offset(b->key));
    return part->count;
}

static bool aot_service(CPUState *cpu, TCGContext *s, Blk *b)
{
    enum { CALL = 0x15ff, JUMP = 0x25ff, BYTES = 2 + VMM_SERVICE_NUMBER };
    const uint32_t pc = LIN(b->key), own = aot_offset(b->key);
    uint8_t *at = (uint8_t *)aot_mem + pc, was[BYTES];
    if (aot_mode != QGEN_FLAT32 || pc + BYTES > aot_hi || at[0] != 0xcd || at[1] != VMM_SERVICE) return false;
    const int rewritten = at[3] & VMM_JUMPS ? JUMP : CALL;
    uint32_t end;
    memcpy(was, at, BYTES);
    stw_le_p(at, rewritten);
    for (uint32_t i = 0; i < VMM_SERVICE_NUMBER; i++) aot_live[pc + 2 + i] = (uint8_t)(i + 1);
    aot_first_label = 1;
    OUT("insn %x 0\nfetch 32 t0 %x 16u\nbrcond 32 ne t0 $%x 0\ncount 1\n", own, own, rewritten);
    bool good = !aot_generate(cpu, s, b->key, 1, &end) && end == pc + BYTES && !aot_operands(cpu, s, b->key, 1, &end);
    if (good) good = aot_optimize_and_mark(s, end) && aot_emit(s, b);
    aot_first_label = 0;
    memcpy(at, was, BYTES);
    if (good) OUT("label 0\ncount 1\ninterp %x\n", own);
    else {
        memset(aot_live + pc + 2, 0, VMM_SERVICE_NUMBER);
        g_string_truncate(b->c, 0);
    }
    return good;
}

static void aot_translate_block(CPUState *cpu, TCGContext *s, uint32_t key)
{
    if (has(aot_blk, key) || aot_is_hole(LIN(key))) return;
    Blk *b = g_new0(Blk, 1);
    b->key = key; aot_cs = aot_segment(key); b->c = g_string_new(""); b->jumps = g_array_new(false, false, 4);
    uint32_t pc = LIN(key), end = 0, unmarked = 0;
    const uint32_t *insn = &pc;
    bool variants = false;
    int ic = 1, cls = aot_stop_class(pc), rep, seg, os;
    Patch *patch = aot_patch(pc);
    if (patch && aot_mode == QGEN_FLAT32 && (ic = aot_switch(cpu, s, b, patch))) {
        Part *part = aot_part(cpu, s, key, ic);
        variants = true;
        insn = part->pc;
        end = insn[ic];
        b->kind = B_CODE;
        cls = INSN_PLAIN;
    } else if (patch) {
        ic = 1;
        goto interp;
    } else if (cls == INSN_REP) {
        int n = aot_prefix(pc, &rep, &seg, &os);
        uint8_t op = aot_mem[pc + n];
        b->kind = B_NATIVE; end = pc + n + 1;
        OUT("rep %x %d %s %d %x\n", (op & ~1) | (!(os & 2) == (aot_mode == QGEN_FLAT32)) << 8, op & 1 ? ((os & 1) != (aot_mode == QGEN_FLAT32) ? 4 : 2) : 1, aot_seg[seg < 0 ? R_DS : seg], rep == 0xf3, aot_offset(key));
        aot_jump(b, end - aot_origin(aot_cs));
    } else if (cls == INSN_INTERP_OR_NATIVE && aot_mode == QGEN_REAL_MODE && aot_insn_state[pc] == INSN_UNTRIED && (aot_mem[pc] == 0x9d || aot_mem[pc] == 0xfb || aot_mem[pc] == 0xcf || (aot_mem[pc] == 0xcd && !aot_fpemu(pc)))) {
        uint8_t op = aot_mem[pc];
        b->kind = B_NATIVE; end = pc + (op == 0xcd ? 2 : 1);
        uint32_t ip = key & 0xffff, nx = (end - aot_cs * 16) & 0xffff;
        if (op == 0xcf) OUT("native_iret %x\n", ip);
        else if (op == 0xcd) OUT("native_int %x %x %x\n", aot_mem[pc + 1], ip, nx);
        else {
            if (op == 0x9d) OUT("native_popf %x\n", nx); else OUT("native_sti %x\n", ip);
            aot_jump(b, nx);
        }
    } else if (cls == INSN_INTERP_OR_NATIVE && ((end = aot_port(b, key)) || (end = aot_system(b, key)))) {
        b->kind = B_CODE;
    } else if (cls == INSN_INTERP_OR_NATIVE && aot_service(cpu, s, b)) {
        b->kind = B_CODE;
        end = pc + 2 + VMM_SERVICE_NUMBER;
        ic = 0;
    } else if (cls == INSN_INTERP_OR_NATIVE) {
interp:
        b->kind = B_INTERP;
        end = aot_insn_after(cpu, s, key);
        int n = aot_prefix(pc, &rep, &seg, &os);
        if (aot_mode == QGEN_FLAT32 && aot_mem[pc + n] == 0xcd && aot_mem[pc + n + 1] == VMM_SERVICE) end += VMM_SERVICE_NUMBER;
        end = aot_after_operand(pc + n, end);
        OUT("interp %x\n", aot_offset(key));
    } else {
        Part *part = aot_part(cpu, s, key, INSNS);
        while (part && part->failed > 1) part = aot_part(cpu, s, key, part->failed - 1);
        if (!part) goto interp;
        if (part->failed) {
            aot_insn_state[pc] = INSN_INTERPRETED;
            goto interp;
        }
        variants = aot_variants(cpu, s, b, part);
        if (!variants) g_string_truncate(b->c, 0);
        if (variants) g_string_append_len(b->c, part->block.c->str, part->block.c->len);
        else {
            b->text = &part->block;
            b->parsed = &part->parsed;
        }
        if (part->block.jumps->len) g_array_append_vals(b->jumps, part->block.jumps->data, part->block.jumps->len);
        insn = part->pc; ic = part->count; end = insn[ic]; unmarked = part->unmarked;
    }
    uint32_t wrap = aot_wrapping_pc(insn, ic, end);
    if (wrap) {
        aot_insn_state[wrap] = INSN_HOLE;
        if (wrap != pc) aot_queue_block(key, false);
        aot_free_block(b);
        return;
    }
    uint32_t dynamic = aot_mode != QGEN_REAL_MODE && b->kind == B_INTERP ? 0 : aot_dynamic_pc(insn, ic, end);
    if (!dynamic) dynamic = unmarked;
    const uint32_t over = dynamic ? 0 : aot_over_word(insn, ic, end);
    if (dynamic || over) {
        aot_reloc_exits += !over;
        dynamic |= over;
        aot_insn_state[dynamic] = aot_mode == QGEN_REAL_MODE || over ? INSN_HOLE : INSN_INTERPRETED;
        if (dynamic != pc || (aot_mode != QGEN_REAL_MODE && !over)) aot_queue_block(key, false);
        aot_free_block(b);
        return;
    }
    b->icount = variants ? 0 : ic;
    b->next = aot_key(aot_cs, end - aot_origin(aot_cs));
    g_hash_table_insert(aot_blk, P(key), b);
    for (guint i = 0; i < b->jumps->len; i++) aot_queue_block(g_array_index(b->jumps, uint32_t, i), false);
    if (cls == INSN_INTERP_OR_NATIVE && b->kind != B_INTERP) { if (aot_insn_falls_through(pc) && !has(aot_endings, key)) aot_queue_block(b->next, true); return; }
    if (b->kind == B_INTERP) {
        int n = aot_prefix(pc, &rep, &seg, &os);
        if ((patch || (aot_insn_falls_through(pc) && !has(aot_illegal_insns, pc))) && !(aot_mode == QGEN_FLAT32 && aot_fpemu(pc + n))) aot_queue_block(b->next, true);
        return;
    }

    if (cls != INSN_REP) {
        uint32_t last = insn[ic - 1];
        int n = aot_prefix(last, &rep, &seg, &os);
        uint8_t o = aot_mem[last + n], m = aot_mem[last + n + 1];
        if (o == 0xe8 || o == 0x9a || (o == 0xff && (((m >> 3) & 7) == 2 || ((m >> 3) & 7) == 3))) {
            aot_queue_block(b->next, true);
            for (guint i = 0; i < b->jumps->len; i++) {
                uint32_t k = g_array_index(b->jumps, uint32_t, i);
                g_hash_table_add(aot_proc, P(k)); aot_queue_block(k, true);
            }
            if (o == 0x9a && aot_reloc && aot_reloc[last + n + 3] == FIXUP_FIRST_BYTE) {
                uint32_t k = (uint32_t)lduw_le_p(aot_mem + last + n + 3) << 16 | lduw_le_p(aot_mem + last + n + 1);
                if (LIN(k) >= aot_lo && LIN(k) < aot_hi) { g_hash_table_add(aot_proc, P(k)); aot_queue_block(k, true); }
            }
        }
    }
}

static int aot_cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static GArray *aot_keys(GHashTable *h)
{
    GArray *r = g_array_new(false, false, 4);
    GHashTableIter it; gpointer k, v;
    g_hash_table_iter_init(&it, h);
    while (g_hash_table_iter_next(&it, &k, &v)) { uint32_t x = GPOINTER_TO_UINT(k); g_array_append_val(r, x); }
    g_array_sort(r, aot_cmp);
    return r;
}

static void aot_drain(CPUState *cpu, TCGContext *s)
{
    while (!g_queue_is_empty(aot_work)) aot_translate_block(cpu, s, GPOINTER_TO_UINT(g_queue_pop_head(aot_work)));
}

static void aot_mark_zero_runs(void)
{
    for (uint32_t at = aot_hi, zeros = 0; at-- > aot_lo;) {
        zeros = aot_mem[at] || (aot_reloc && aot_reloc[at]) || (aot_object && aot_object[at]) ? 0 : zeros + 1;
        if (zeros >= EMPTY_BYTES) aot_insn_state[at] = INSN_EMPTY;
    }
}

static void aot_reset_pass(void)
{
    g_hash_table_remove_all(aot_blk); g_hash_table_remove_all(aot_proc);
    g_hash_table_remove_all(aot_entry); g_queue_clear(aot_work);
    memset(aot_split, 0, sizeof aot_split);
    memset(aot_insn_state, INSN_UNTRIED, sizeof aot_insn_state);
    aot_mark_zero_runs();
    g_autoptr(GArray) unpaired = aot_keys(aot_unfollowed_shadows);
    for (guint i = 0; i < unpaired->len; i++) aot_insn_state[g_array_index(unpaired, uint32_t, i)] = INSN_INTERPRETED;
    aot_reloc_exits = 0;
}

static bool aot_add_fixup(uint32_t at, size_t len)
{
    if (at + 1 >= len) return false;
    if (!aot_reloc) aot_reloc = g_malloc0(len);
    aot_reloc[at] = FIXUP_FIRST_BYTE; aot_reloc[at + 1] = FIXUP_SECOND_BYTE;
    return true;
}

enum { WRITES = 4096, RUN_BYTES = 32, SYMBOLS = 4096, WORD = 4, TURNS = 8 };

typedef struct { uint32_t name, add; } Symbol;
typedef struct { uint32_t code; Symbol a, b; } Named;
typedef struct {
    Symbol at;
    uint32_t bytes, value;
    bool constant, advances;
} Write;
typedef struct {
    uint8_t byte[RUN_BYTES], hole[RUN_BYTES];
    uint32_t bytes;
} Shape;

static Named aot_named[SYMBOLS];
static uint32_t aot_names;

static Symbol aot_name(uint32_t code, Symbol a, Symbol b)
{
    const Named want = { code, a, b };
    uint32_t i = 1;
    while (i <= aot_names && memcmp(&aot_named[i], &want, sizeof want)) i++;
    if (i == SYMBOLS) return (Symbol){ SYMBOLS, 0 };
    if (i > aot_names) aot_named[aot_names = i] = want;
    return (Symbol){ i, 0 };
}

static int aot_writes(const IrBlock *b, Write *write)
{
    static Symbol temp[IR_MAX_TEMPS], cell[WRITES][2];
    Symbol reg[IR_REGS];
    int n = 0, cells = 0;
    aot_names = 0;
    memset(temp, 0, sizeof temp);
    for (uint32_t i = 0; i < IR_REGS; i++) reg[i] = aot_name(IR_OPS, (Symbol){ 0, i }, (Symbol){ 0 });
    for (int j = 0; j < b->nop; j++) {
        const IrOp *o = &b->op[j];
        const int to = ir_forms[o->code].dest;
        Symbol v[IR_MAX_ARGS] = { { 0 } }, r;
        for (int k = 0; k < o->n; k++) {
            const IrArg *a = &o->args[k];
            v[k] = a->kind == IR_ARG_REG ? reg[a->value] : a->kind == IR_ARG_TEMP ? temp[a->value] : (Symbol){ 0, (uint32_t)a->value };
        }
        if (o->code == IR_OP_STORE) {
            int c = 0;
            while (c < cells && memcmp(&cell[c][0], &v[2], sizeof *v)) c++;
            if (c < WRITES) cell[c][0] = v[2], cell[c][1] = v[1];
            cells = MIN(MAX(cells, c + 1), WRITES);
            if (n < WRITES) write[n++] = (Write){ v[2], (uint32_t)o->args[3].value / 8, v[1].add, !v[1].name, false };
        }
        if (to < 0) continue;
        const bool mask = o->code == IR_OP_AND && !v[3].name && (v[3].add == 0xffff || v[3].add == 0xff);
        const bool low = o->code == IR_OP_DEPOSIT && !o->args[4].value;
        if (o->code == IR_OP_MOV || o->code == IR_OP_ZEXT16 || o->code == IR_OP_ZEXT8 || mask) r = v[2];
        else if (low) r = v[3];
        else if (o->code == IR_OP_ADD && (!v[2].name || !v[3].name)) r = (Symbol){ v[2].name | v[3].name, v[2].add + v[3].add };
        else if (o->code == IR_OP_ADD) {
            r = aot_name(o->code, (Symbol){ v[2].name, 0 }, (Symbol){ v[3].name, 0 });
            r.add = v[2].add + v[3].add;
        } else if (o->code == IR_OP_LOAD) {
            int c = 0;
            while (c < cells && memcmp(&cell[c][0], &v[2], sizeof *v)) c++;
            r = c < cells ? cell[c][1] : aot_name(o->code, v[2], (Symbol){ 0 });
        } else if (o->code == IR_OP_GETENV && o->args[1].value == IR_DF) r = (Symbol){ 0, 1 };
        else if (o->code == IR_OP_SHL && !v[2].name && !v[3].name) r = (Symbol){ 0, v[2].add << (v[3].add & 31) };
        else r = aot_name(o->code, o->n > 2 ? v[2] : v[1], o->n > 3 ? v[3] : (Symbol){ 0, (uint32_t)j });
        if (o->args[to].kind == IR_ARG_REG) reg[o->args[to].value] = r;
        else temp[o->args[to].value] = r;
    }
    for (int i = 0; i < n; i++) {
        const Named *sum = &aot_named[write[i].at.name];
        const uint32_t part[] = { write[i].at.name, sum->code == IR_OP_ADD ? sum->a.name : 0, sum->code == IR_OP_ADD ? sum->b.name : 0 };
        const uint32_t next = write[i].at.add + write[i].bytes;
        for (int k = 0; k < 3; k++) {
            for (int j = 0; part[k] && j < 8; j++) write[i].advances |= reg[j].name == part[k] && reg[j].add == next;
            for (int j = 0; part[k] && j < cells; j++) write[i].advances |= cell[j][1].name == part[k] && cell[j][1].add == next;
        }
    }
    return n;
}

static bool aot_ends(uint8_t op) { return op == 0xc3 || op == 0xcb || op == 0xcf; }

static void aot_hold_ip(GString *text, gsize begin)
{
    const char *const leave = g_str_has_suffix(text->str + begin, "leave\n") ? g_strrstr(text->str + begin, "leave\n") : NULL, *const set = leave ? g_strrstr(text->str + begin, "mov 32 %eip ") : NULL;
    if (!set) return;
    const gsize at = (gsize)(set - text->str) + strlen("mov 32 "), end = (gsize)(leave - text->str);
    g_string_insert(text, (gssize)end, "mov 32 %eip t1\n");
    g_string_erase(text, (gssize)at, 4);
    g_string_insert(text, (gssize)at, "t1");
}

static bool aot_shape_text(CPUState *cpu, const Shape *shape, uint32_t start, GString *text, int *insns)
{
    enum { PLACE = 0xf000 };
    uint8_t *mem = (uint8_t *)aot_mem, kept[RUN_BYTES + 16];
    const uint32_t origin = PLACE * 16;
    Blk one = { .key = PLACE << 16 | start, .c = text, .jumps = g_array_new(false, false, 4) };
    Built built = { .start = start, .insn = *insns };
    const gsize begin = text->len;
    bool good = true;
    if (aot_hi > origin) return false;
    memcpy(kept, mem + origin + start, sizeof kept);
    memcpy(mem + origin + start, shape->byte, shape->bytes);
    for (uint32_t i = 0; i < shape->bytes; i++) aot_live[origin + start + i] = shape->hole[i];
    aot_cs = PLACE;
    for (uint32_t at = 0, end; good && at < shape->bytes; at = end - origin - start) {
        const uint32_t key = PLACE << 16 | (start + at), pc = LIN(key);
        good = aot_stop_class(pc) == INSN_PLAIN && !aot_generate(cpu, tcg_ctx, key, 1, &end) && end <= origin + start + shape->bytes && !aot_operands(cpu, tcg_ctx, key, 1, &end);
        if (!good) break;
        built.place = start + at;
        built.next = end - origin;
        good = aot_optimize_and_mark(tcg_ctx, end);
        if (!good) break;
        aot_built = &built;
        good = !strstr(text->str + begin, "leave") && aot_emit(tcg_ctx, &one) && !one.jumps->len;
        aot_built = NULL;
    }
    memset(aot_live + origin + start, 0, RUN_BYTES);
    memcpy(mem + origin + start, kept, sizeof kept);
    *insns = built.insn;
    aot_hold_ip(text, begin);
    g_array_free(one.jumps, true);
    return good && !strstr(text->str + begin, "label ");
}

static void aot_add_shape(CPUState *cpu, GArray *shapes, const Shape *shape)
{
    g_autoptr(GString) one = g_string_new(""), two = g_string_new("");
    int a = 1, b = 1;
    if (!shape->hole[0] && aot_shape_text(cpu, shape, 0x100, one, &a) && aot_shape_text(cpu, shape, 0x340, two, &b) && !strcmp(one->str, two->str)) g_array_append_val(shapes, *shape);
}

static void aot_test_shape(const Shape *shape, GString *to, int other)
{
    for (uint32_t at = 0; at < shape->bytes; at += WORD) {
        uint32_t mask = 0, value = 0, up = 0;
        for (uint32_t i = at; i < MIN(shape->bytes, at + WORD); i++)
            if (!shape->hole[i]) mask |= 0xffu << 8 * (i - at), value |= (uint32_t)shape->byte[i] << 8 * (i - at);
        if (!mask) continue;
        while (!(mask << up >> 31)) up += 8;
        g_string_append_printf(to, "peek 32 t2 t0 %x 32u\n", at);
        if (mask << up == ~0u << up) g_string_append_printf(to, "shl 32 t2 t2 $%x\n", up);
        else g_string_append_printf(to, "and 32 t2 t2 $%x\n", mask), up = 0;
        g_string_append_printf(to, "brcond 32 ne t2 $%x %d\n", value << up, other);
    }
}

static gint aot_longer(gconstpointer a, gconstpointer b)
{
    const Shape *x = a, *y = b;
    return x->bytes != y->bytes ? (x->bytes < y->bytes ? 1 : -1) : memcmp(x, y, sizeof *x);
}

static bool aot_ends_in_call(const IrBlock *b);

static int aot_index(const Ir *ir, uint32_t key)
{
    int a = 0, b = ir->nblock;
    while (a < b) {
        const int m = (a + b) / 2;
        if (ir->block[m].key < key) a = m + 1;
        else b = m;
    }
    return a < ir->nblock && ir->block[a].key == key ? a : -1;
}

static void aot_reach_end(const Ir *ir, bool *reaches)
{
    for (bool more = true; more;) {
        more = false;
        for (int i = ir->nblock - 1; i >= 0; i--) {
            const IrBlock *b = &ir->block[i];
            const bool call = aot_ends_in_call(b);
            const int after = call ? aot_index(ir, b->next) : -1;
            bool ends = reaches[i] || (after >= 0 && reaches[after]);
            for (int j = 0; j < b->nop && !ends && !call; j++) {
                const int to = b->op[j].code == IR_OP_JUMP ? aot_index(ir, (uint32_t)b->op[j].args[0].value) : -1;
                ends = to >= 0 && reaches[to];
            }
            more |= ends != reaches[i];
            reaches[i] = ends;
        }
    }
}

static bool aot_add_built(CPUState *cpu, Ir *ir)
{
    static Write write[WRITES];
    g_autofree bool *reaches = g_new0(bool, ir->nblock + 1);
    g_autofree guint *until = g_new0(guint, ir->nblock + 1);
    g_autoptr(GArray) shapes = g_array_new(false, false, sizeof(Shape)), own = g_array_new(false, false, sizeof(Shape));
    for (int i = 0; i < ir->nblock; i++) {
        const int n = aot_writes(&ir->block[i], write);
        g_autofree bool *used = g_new0(bool, n + 1);
        for (int j = 0; j < n; j++) {
            Shape shape = { .bytes = 0 };
            const Write *last = NULL;
            for (int k = j; k < n && write[j].at.name; k++) {
                const Write *w = &write[k];
                if (used[k] || shape.bytes + w->bytes > RUN_BYTES || (last && (w->at.name != last->at.name || w->at.add != last->at.add + last->bytes))) continue;
                for (uint32_t at = 0; at < w->bytes; at++, shape.bytes++) {
                    shape.byte[shape.bytes] = w->constant ? (uint8_t)(w->value >> 8 * at) : 0;
                    shape.hole[shape.bytes] = w->constant ? 0 : (uint8_t)(at + 1);
                }
                used[k] = true;
                last = w;
            }
            const guint before = own->len;
            if (shape.bytes && last->advances) aot_add_shape(cpu, own, &shape);
            if (own->len > before) reaches[i] |= aot_ends(shape.byte[0]);
        }
        until[i] = own->len;
    }
    aot_reach_end(ir, reaches);
    for (int i = 0; i < ir->nblock; i++)
        for (guint k = i ? until[i - 1] : 0; reaches[i] && k < until[i]; k++) {
            guint at = 0;
            while (at < shapes->len && memcmp(&g_array_index(shapes, Shape, at), &g_array_index(own, Shape, k), sizeof(Shape))) at++;
            if (at == shapes->len) g_array_append_val(shapes, g_array_index(own, Shape, k));
        }
    if (shapes->len < 2) return true;
    g_array_sort(shapes, aot_longer);
    Blk *b = g_new0(Blk, 1);
    b->key = IR_BUILT;
    b->c = g_string_new("");
    const uint32_t reach = TURNS * g_array_index(shapes, Shape, 0).bytes + WORD;
    OUT("insn 0 0\nbrcond 32 gtu %s $%x 0\nadd 32 t2 %s %s\nbrcond 32 gtu t2 $%x 0\nplace 32 t0 t2\nmov 32 t1 %s\n", "%eip", 0xffff - reach, "%cs_base", "%eip", 0xa0000 - reach, "%eip");
    int insns = 1, label = 1;
    for (int turn = 0; turn < TURNS; turn++) {
        const int next = label++;
        for (guint k = 0; k < shapes->len; k++) {
            const Shape *shape = &g_array_index(shapes, Shape, k);
            const int from = insns, other = k + 1 < shapes->len ? label++ : 0;
            g_autoptr(GString) body = g_string_new("");
            if (!aot_shape_text(cpu, shape, 0x100, body, &insns)) return false;
            aot_test_shape(shape, b->c, other);
            OUT("count %d\n%s", insns - from, body->str);
            if (!g_str_has_suffix(body->str, "leave\n")) OUT("add 32 t0 t0 $%x\nbr %d\n", shape->bytes, next);
            if (other) OUT("label %d\n", other);
        }
        OUT("label %d\n", next);
    }
    OUT("jump %x!\nlabel 0\ncount 1\ninsn %x 0\ninterp %x\n", IR_BUILT, insns, insns);
    IrBlock *parsed = g_new0(IrBlock, 1);
    if (!aot_parse(b, parsed)) return false;
    *parsed = (IrBlock){ .key = IR_BUILT, .next = IR_BUILT + (uint32_t)insns + 1, .proc = 1, .seed = 1, .nop = parsed->nop, .room = parsed->nop, .op = parsed->op };
    ir->block = g_renew(IrBlock, ir->block, ir->nblock + 1);
    ir->block[ir->nblock++] = *parsed;
    return true;
}

static Ir *aot_collect(CPUState *cpu, GArray *seeds);
static void aot_restore(GHashTable *h, const GArray *keys);
static Ir *aot_collect_from_all_blocks(CPUState *cpu, GArray *entries);

static void aot_make_tables(void)
{
    aot_blk = g_hash_table_new_full(NULL, NULL, NULL, aot_free_block);
    aot_proc = g_hash_table_new(NULL, NULL);
    aot_entry = g_hash_table_new(NULL, NULL);
    aot_work = g_queue_new();
    aot_runs = g_hash_table_new_full(NULL, NULL, NULL, aot_free_run);
    aot_parts = g_hash_table_new_full(g_int64_hash, g_int64_equal, NULL, aot_free_part);
    aot_parsed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, aot_free_parsed);
}

static void aot_parsed_ops_disown(const Ir *ir)
{
    for (int i = 0; i < ir->nblock; i++) {
        Blk *b = g_hash_table_lookup(aot_blk, P(ir->block[i].key));
        if (b) b->parsed->op = NULL;
    }
}

Ir *aot_program(CPUState *cpu, const QgenProgram *program, const char **why)
{
    aot_mem = program->memory;
    aot_lo = program->lo;
    aot_hi = program->hi;
    memset(aot_word, 0, sizeof aot_word);
    aot_unfollowed_shadows = g_hash_table_new(NULL, NULL);
    aot_illegal_insns = g_hash_table_new(NULL, NULL);
    if (!aot_blk) aot_make_tables();
    aot_reset_pass();
    aot_patches = g_hash_table_new(NULL, NULL);
    memset(aot_live, 0, sizeof aot_live);
    aot_length = g_hash_table_new(NULL, NULL);
    aot_marked = g_hash_table_new(NULL, NULL);
    aot_open = g_hash_table_new(NULL, NULL);
    aot_endings = g_hash_table_new(NULL, NULL);
    aot_base = program->base;
    aot_mode = program->mode;
    aot_resident = program->resident;
    aot_fixups = program->fixup;
    aot_nfixup = program->nfixup;
    g_free(aot_reloc);
    aot_reloc = NULL;
    g_free(aot_object);
    aot_object = aot_mode == QGEN_FLAT32 ? g_malloc0(program->size) : NULL;
    memset(aot_unfit, 0, sizeof aot_unfit);
    if (aot_mode != QGEN_REAL_MODE) aot_reloc = g_malloc0(program->size);
    if (aot_mode == QGEN_FLAT32) aot_object_globals(tcg_ctx);
    for (size_t i = 0; i < program->nfixup; i++)
        if (aot_mode != QGEN_REAL_MODE && program->fixup[i] < program->size) {
            const uint32_t site = program->site[i], at = program->fixup[i];
            if (CLE_SITE_WIDTH(site) == SITE && !CLE_SITE_RELATIVE(site) && CLE_SITE_TARGET(site) < IR_OBJECTS) aot_object[at] = CLE_SITE_TARGET(site) + 1;
            else memset(aot_reloc + at, FIXUP_FIRST_BYTE, MIN(CLE_SITE_WIDTH(site), program->size - at));
        } else if (!aot_add_fixup(program->fixup[i], program->size)) {
            *why = "fixup outside the memory";
            return NULL;
        }
    GArray *seeds = g_array_new(false, false, 4);
    for (size_t i = 0; i < program->nstart; i++) {
        uint32_t k = program->start[i];
        if (program->proc[i]) g_hash_table_add(aot_proc, P(k));
        g_hash_table_add(aot_open, P(k));
        g_array_append_val(seeds, k);
    }
    g_autoptr(GArray) proc = aot_keys(aot_proc), open = aot_keys(aot_open);
    if (seeds->len) aot_find_foreign(aot_segment(g_array_index(seeds, uint32_t, 0)));
    aot_guesses = true;
    Ir *ir = program->from_all_blocks ? aot_collect_from_all_blocks(cpu, seeds) : aot_collect(cpu, seeds);
    if (!ir) {
        aot_guesses = false;
        aot_reset_pass();
        g_hash_table_remove_all(aot_endings);
        aot_restore(aot_proc, proc);
        aot_restore(aot_open, open);
        ir = program->from_all_blocks ? aot_collect_from_all_blocks(cpu, seeds) : aot_collect(cpu, seeds);
    }
    if (!ir) *why = aot_error;
    if (ir && aot_mode == QGEN_REAL_MODE && !aot_add_built(cpu, ir)) *why = aot_error, ir = NULL;
    if (ir) aot_parsed_ops_disown(ir);
    aot_forget_parts();
    g_hash_table_remove_all(aot_runs);
    return ir;
}

static void aot_drop(Ir *ir)
{
    g_free(ir->block);
    g_free(ir);
}

static uint32_t aot_irq_shadow_target(const IrBlock *b)
{
    bool shadow = false;
    for (int j = 0; j < b->nop; j++)
        shadow |= b->op[j].code == IR_OP_NATIVE_STI || (b->op[j].code == IR_OP_SYSTEM && (b->op[j].args[0].value == AOT_SYSTEM_STI || b->op[j].args[0].value == IR_SEL2)) || (b->op[j].code == IR_OP_SETENV && b->op[j].args[0].value == IR_SEL2);
    if (!shadow) return NO_SHADOW;
    return b->op[b->nop - 1].code == IR_OP_JUMP ? (uint32_t)b->op[b->nop - 1].args[0].value : b->key;
}

static void aot_find_shadows(const Ir *ir, GHashTable *continuation)
{
    for (int i = 0; i < ir->nblock; i++) {
        const uint32_t to = aot_irq_shadow_target(&ir->block[i]);
        if (to != NO_SHADOW) g_hash_table_add(continuation, P(to));
    }
}

static void aot_layout_continuations(const Ir *ir, GHashTable *continuation)
{
    g_autofree int *fn = g_new(int, ir->nblock + 1), *first = g_new(int, ir->nblock + 1);
    g_autofree uint8_t *entry = g_new(uint8_t, ir->nblock + 1);
    int nf = qgen_layout(ir, fn, entry, first);
    g_autofree uint32_t *start = g_new(uint32_t, nf + 1), *end = g_new(uint32_t, nf + 1);
    for (int f = 0; f < nf; f++) {
        start[f] = ~0u;
        end[f] = 0;
        for (int i = first[f]; i < first[f + 1]; i++) {
            start[f] = MIN(start[f], LIN(ir->block[i].key));
            end[f] = MAX(end[f], LIN(ir->block[i].next));
        }
    }
    int64_t segment = -1, previous = -1;
    for (int i = 0; i < ir->nblock; i++) {
        if (!entry[i]) continue;
        uint32_t k = ir->block[i].key;
        if (aot_segment(k) == segment && start[fn[i]] == previous) g_hash_table_add(continuation, P(k));
        segment = aot_segment(k);
        previous = end[fn[i]];
    }
}

static Ir *aot_recollect(CPUState *cpu, GArray *keys, GHashTable *continuation)
{
    aot_reset_pass();
    aot_functions = false;
    for (guint i = 0; i < keys->len; i++) {
        uint32_t k = g_array_index(keys, uint32_t, i);
        if (!has(continuation, k)) g_hash_table_add(aot_proc, P(k));
    }
    return aot_collect(cpu, keys);
}

static Ir *aot_collect_from_all_blocks(CPUState *cpu, GArray *entries)
{
    Ir *ir = aot_collect(cpu, entries);
    g_autoptr(GHashTable) continuation = g_hash_table_new(NULL, NULL);
    for (int blocks = -1; ir;) {
        const guint known = g_hash_table_size(continuation);
        aot_find_shadows(ir, continuation);
        if (blocks >= 0 && (aot_resident || blocks > 1024)) aot_layout_continuations(ir, continuation);
        if (ir->nblock <= blocks && g_hash_table_size(continuation) == known) break;
        g_autoptr(GArray) keys = g_array_new(false, false, 4);
        for (int i = 0; i < ir->nblock; i++) g_array_append_val(keys, ir->block[i].key);
        blocks = ir->nblock;
        aot_drop(ir);
        ir = aot_recollect(cpu, keys, continuation);
    }
    return ir;
}

static uint32_t aot_last_insn(const IrBlock *b)
{
    int last = b->nop - 1;
    while (last >= 0 && b->op[last].code != IR_OP_INSN) last--;
    return aot_origin(aot_segment(b->key)) + (last >= 0 ? (uint32_t)b->op[last].args[0].value : 0);
}

static bool aot_ends_in_call(const IrBlock *b)
{
    if (b->kind != IR_CODE) return false;
    int rep, seg, os;
    uint32_t pc = aot_last_insn(b);
    pc += aot_prefix(pc, &rep, &seg, &os);
    int group = (aot_mem[pc + 1] >> 3) & 7;
    return aot_mem[pc] == 0xe8 || aot_mem[pc] == 0x9a || (aot_mem[pc] == 0xff && (group == 2 || group == 3));
}

static void aot_start(uint32_t key, bool proc)
{
    uint32_t l = LIN(key);
    if (l < aot_lo || l >= aot_hi) return;
    if (proc) g_hash_table_add(aot_proc, P(key));
    g_hash_table_add(aot_open, P(key));
    aot_queue_block(key, true);
}

static void aot_add_handler(uint32_t key) { aot_start(key, true); }

static void aot_add_ending(uint32_t key)
{
    if (g_hash_table_add(aot_endings, P(key))) aot_collection = COLLECTION_RESTART;
}

static void aot_classify_blocks(const Ir *ir, uint8_t *calls, uint8_t *open)
{
    for (int i = 0; i < ir->nblock; i++) {
        calls[i] = aot_ends_in_call(&ir->block[i]) ? CALLS : has(aot_endings, ir->block[i].key) ? ENDS : 0;
        open[i] = has(aot_open, ir->block[i].key);
    }
}

static void aot_add_table(const Ir *ir, int block, const uint8_t *used, bool compared)
{
    const IrBlock *b = &ir->block[block];
    bool call = aot_ends_in_call(b);
    uint32_t first = 0, stop = 0x10000;
    while (first < 0xffff && !used[first]) first++;
    for (int i = 0; i < ir->nblock; i++) {
        uint32_t at = LIN(ir->block[i].key) - (b->key >> 16) * 16;
        if (at > first && at < stop && (compared || ir->block[i].proc)) stop = at;
    }
    for (uint32_t at = first; at + 1 < stop; at++) {
        uint32_t l = (b->key >> 16) * 16 + at;
        if (!used[at] || l < aot_lo || l + 1 >= aot_hi || (aot_reloc && (aot_reloc[l] != FIXUP_NONE || aot_reloc[l + 1] != FIXUP_NONE))) continue;
        uint32_t target = lduw_le_p(aot_mem + l);
        if (target > first && target < stop) stop = target;
        aot_start((b->key & 0xffff0000u) | target, call);
    }
}

static void aot_note_stores(const Ir *ir, uint8_t *stored)
{
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        uint32_t place[IR_MAX_TEMPS] = { 0 };
        for (int j = 0; j < b->nop; j++) {
            const IrOp *o = &b->op[j];
            const IrArg *a = o->args;
            if (o->code == IR_OP_STORE && a[2].kind == IR_ARG_TEMP && place[a[2].value]) {
                const uint32_t at = place[a[2].value];
                stored[at] = MAX(stored[at], (uint8_t)(a[3].value / 8));
            }
            const int to = ir_forms[o->code].dest;
            if (to < 0 || a[to].kind != IR_ARG_TEMP) continue;
            place[a[to].value] = 0;
            if (o->code != IR_OP_ADD || a[2].kind != IR_ARG_REG || (a[2].value != IR_CS_BASE && (!aot_resident || a[2].value != IR_DS_BASE)) || a[3].kind != IR_ARG_CONST) continue;
            const uint32_t at = LIN(b->key) - aot_offset(b->key) + (uint32_t)a[3].value;
            if (a[3].value <= 0xffff && at > aot_lo && at < aot_hi) place[a[to].value] = at;
        }
    }
}

static uint8_t *aot_store_width;

static bool aot_table_word(uint32_t key, uint16_t *value)
{
    const uint32_t at = LIN(key);
    if (at < aot_lo || at + 1 >= aot_hi || aot_store_width[at] || aot_store_width[at + 1] || (at && aot_store_width[at - 1] > 1)) return false;
    if (aot_reloc && (aot_reloc[at] != FIXUP_NONE || aot_reloc[at + 1] != FIXUP_NONE)) return false;
    *value = lduw_le_p(aot_mem + at);
    return *value;
}

static bool aot_discover(const Ir *ir)
{
    guint known = g_hash_table_size(aot_entry);
    g_autofree uint8_t *calls = g_new0(uint8_t, ir->nblock + 1), *open = g_new0(uint8_t, ir->nblock + 1);
    aot_classify_blocks(ir, calls, open);
    qgen_tables(ir, calls, open, aot_add_table);
    for (int i = 0; i < ir->nblock; i++) open[i] = has(aot_open, ir->block[i].key);
    aot_store_width = g_malloc0(sizeof aot_live);
    aot_note_stores(ir, aot_store_width);
    qgen_vectors(ir, calls, open, aot_table_word, aot_add_handler);
    g_free(aot_store_width);
    return g_hash_table_size(aot_entry) > known;
}

enum { KNOWN_START = 1, KNOWN_INSIDE = 2, KNOWN_FUNCTION = 4, GUESS_INSNS = 4096, NEAR_IMMEDIATES = 2, TABLE_BYTES = 128 };
static uint8_t aot_known[0x110000 + 16], aot_within[0x110000 + 16];

typedef struct {
    uint32_t pc;
    uint16_t number;
    bool fixed;
} Immediate;

static bool aot_unlikely(uint32_t pc, uint32_t end)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    const uint8_t op = aot_mem[pc + n];
    if (aot_reloc && aot_dynamic_insn(pc, end)) return true;
    if (os & 1 && op >= 0xe8 && op <= 0xe9) {
        const int64_t to = (int64_t)end + (int32_t)ldl_le_p(aot_mem + end - 4);
        return to < aot_lo || to >= aot_hi;
    }
    if (os & 1 && ((op >= 0x70 && op <= 0x7f) || (op >= 0xe0 && op <= 0xe3) || op == 0xeb)) return true;
    return !lduw_le_p(aot_mem + pc) || op == 0x62 || op == 0x63 || op == 0xcc || op == 0xce || op == 0xf1 || op == 0xf4;
}

static void aot_know(uint32_t pc, uint32_t end)
{
    aot_known[pc] |= KNOWN_START;
    for (uint32_t at = pc + 1; at < end; at++) aot_known[at] |= KNOWN_INSIDE;
}

static void aot_know_gaps(const Ir *ir)
{
    g_autofree int *function = g_new(int, ir->nblock + 1), *over = g_new0(int, ir->nblock + 2);
    for (int i = 0, n = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        function[i] = n += b->proc || (i && aot_segment(b->key) != aot_segment(b[-1].key));
    }
    for (int i = 0; i < ir->nblock; i++)
        for (int j = 0; j < ir->block[i].nop; j++) {
            const IrOp *o = &ir->block[i].op[j];
            const int to = o->code == IR_OP_JUMP ? qgen_find(ir, (uint32_t)o->args[0].value) : -1;
            if (to < 0 || function[to] != function[i]) continue;
            over[MIN(i, to) + 1]++;
            over[MAX(i, to) + 1]--;
        }
    memset(aot_within, 0, sizeof aot_within);
    for (int i = 1, n = 0; i < ir->nblock; i++) {
        n += over[i];
        if (n) for (uint32_t pc = LIN(ir->block[i - 1].next); pc < LIN(ir->block[i].key); pc++) aot_within[pc] = 1;
    }
}

static void aot_know_all(const Ir *ir)
{
    memset(aot_known, 0, sizeof aot_known);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t origin = aot_origin(aot_segment(b->key));
        uint32_t pc = LIN(b->key);
        for (int j = 0; j < b->nop; j++) {
            if (b->op[j].code != IR_OP_INSN) continue;
            const uint32_t next = origin + (uint32_t)b->op[j].args[0].value;
            if (next > pc) aot_know(pc, next);
            pc = next;
        }
        aot_know(pc, LIN(b->next));
        if (b->proc || b->seed) aot_known[LIN(b->key)] |= KNOWN_FUNCTION;
    }
    if (aot_functions) aot_know_gaps(ir);
}

static bool aot_follow(CPUState *cpu, uint32_t key, bool sure, GArray *insns)
{
    TCGContext *s = tcg_ctx;
    g_autoptr(GArray) work = g_array_new(false, false, 4);
    g_autoptr(GHashTable) start = g_hash_table_new(NULL, NULL), inside = g_hash_table_new(NULL, NULL);
    bool ends = false;
    g_array_append_val(work, key);
    aot_cs = aot_segment(key);
    while (work->len) {
        const uint32_t k = g_array_index(work, uint32_t, work->len - 1), origin = aot_origin(aot_cs);
        g_array_set_size(work, work->len - 1);
        uint32_t pc = LIN(k);
        if (k != key && pc >= aot_lo && pc < aot_hi && aot_insn_state[pc] == INSN_EMPTY) continue;
        for (bool on = true; on;) {
            uint32_t end;
            int rep, seg, os;
            if (pc < aot_lo || pc >= aot_hi || aot_is_hole(pc)) return false;
            if (has(start, pc)) break;
            if (aot_known[pc] & (sure || aot_resident ? KNOWN_FUNCTION | KNOWN_START : KNOWN_FUNCTION)) {
                ends = true;
                break;
            }
            if (aot_known[pc] || has(inside, pc) || insns->len >= 2 * GUESS_INSNS) return false;
            if (aot_generate(cpu, s, aot_key(aot_cs, pc - origin), 1, &end) < 0 || end <= pc || end > MIN(aot_hi, origin + 0xffff) || aot_illegal(s) || aot_unlikely(pc, end)) return false;
            const int n = aot_prefix(pc, &rep, &seg, &os);
            const uint8_t op = aot_mem[pc + n], m = aot_mem[pc + n + 1];
            end = aot_after_operand(pc + n, end);
            for (uint32_t at = pc + 1; at < end; at++) {
                if (aot_known[at] || has(start, at)) return false;
                g_hash_table_add(inside, P(at));
            }
            g_hash_table_add(start, P(pc));
            g_array_append_val(insns, pc);
            g_array_append_val(insns, end);
            int64_t to = -1;
            if (op == 0xe8 || op == 0xe9) to = end + (os & 1 ? (int32_t)ldl_le_p(aot_mem + end - 4) : (int16_t)lduw_le_p(aot_mem + end - 2));
            else if (op == 0xeb || (op >= 0x70 && op <= 0x7f) || (op >= 0xe0 && op <= 0xe3)) to = end + (int8_t)aot_mem[end - 1];
            else if (op == 0x0f && m >= 0x80 && m <= 0x8f) to = end + (os & 1 ? (int32_t)ldl_le_p(aot_mem + end - 4) : (int16_t)lduw_le_p(aot_mem + end - 2));
            if (to >= 0) {
                const uint32_t next = aot_key(aot_cs, (uint32_t)(to - origin));
                g_array_append_val(work, next);
            }
            on = aot_insn_falls_through(pc) && !(aot_mode == QGEN_FLAT32 && aot_fpemu(pc));
            ends |= !on && op != 0xe9 && op != 0xeb;
            pc = end;
        }
    }
    return ends;
}

static bool aot_behind_code(uint32_t pc)
{
    if (pc < aot_lo + 3) return pc == aot_lo;
    while (pc > aot_lo + 3 && !aot_known[pc - 1] && (aot_mem[pc - 1] == 0x90 || !aot_mem[pc - 1])) pc--;
    const uint8_t *at = aot_mem + pc;
    return aot_known[pc - 1] || at[-1] == 0xc3 || at[-1] == 0xcb || at[-1] == 0xcf || at[-3] == 0xc2 || at[-3] == 0xca || at[-2] == 0xeb || at[-3] == 0xe9;
}

static bool aot_guess_long(CPUState *cpu, uint32_t key, bool sure, guint least)
{
    const uint32_t pc = LIN(key);
    if (pc < aot_lo || pc >= aot_hi || aot_is_hole(pc) || (!aot_known[pc] && aot_within[pc]) || aot_known[pc] & ~(sure ? KNOWN_START : 0) || (!sure && !aot_behind_code(pc))) return false;
    g_autoptr(GArray) insns = g_array_new(false, false, 4);
    if (!aot_known[pc] && (!aot_follow(cpu, key, sure, insns) || insns->len < 2 * least)) return false;
    for (guint i = 0; i < insns->len; i += 2) aot_know(g_array_index(insns, uint32_t, i), g_array_index(insns, uint32_t, i + 1));
    aot_known[pc] |= KNOWN_FUNCTION;
    aot_start(key, true);
    return true;
}

static bool aot_guess(CPUState *cpu, uint32_t key, bool sure) { return aot_guess_long(cpu, key, sure, 0); }

static bool aot_immediate(uint32_t pc, uint32_t end, Immediate *to)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    const uint8_t op = aot_mem[pc + n];
    *to = (Immediate){ .pc = pc };
    if (os & 1) return false;
    if (op == 0x6a) to->number = (uint16_t)(int8_t)aot_mem[end - 1];
    else if ((op >= 0xb8 && op <= 0xbf) || op == 0x68 || (op == 0xc7 && !(aot_mem[pc + n + 1] & 0x38))) {
        to->number = lduw_le_p(aot_mem + end - 2);
        to->fixed = aot_reloc && aot_reloc[end - 2] == FIXUP_FIRST_BYTE;
    } else return false;
    return true;
}

static void aot_guess_immediates(CPUState *cpu, const Ir *ir, bool near)
{
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t segment = aot_segment(b->key), origin = aot_origin(segment);
        Immediate last[NEAR_IMMEDIATES + 1] = { 0 };
        uint32_t at[2] = { LIN(b->key), 0 };
        if (b->kind != IR_CODE) continue;
        for (int j = 0; j <= b->nop; j++) {
            if (j < b->nop && b->op[j].code != IR_OP_INSN) continue;
            at[1] = j < b->nop ? origin + (uint32_t)b->op[j].args[0].value : LIN(b->next);
            if (at[1] <= at[0]) continue;
            memmove(last + 1, last, sizeof last - sizeof *last);
            if (!aot_immediate(at[0], at[1], last)) *last = (Immediate){ 0 };
            at[0] = at[1];
            if (!last->pc) continue;
            if (near && !last->fixed) aot_guess(cpu, segment << 16 | last->number, false);
            for (int k = 1; !near && k <= NEAR_IMMEDIATES; k++) {
                const Immediate *offset = last->fixed ? &last[k] : last, *base = last->fixed ? last : &last[k];
                if (offset->pc && !offset->fixed && base->fixed) aot_guess(cpu, (uint32_t)base->number << 16 | offset->number, true);
            }
        }
    }
}

static void aot_guess_data(CPUState *cpu)
{
    for (uint32_t at = aot_lo + 2; aot_reloc && at + 1 < aot_hi; at++)
        if (aot_reloc[at] == FIXUP_FIRST_BYTE && !aot_reloc[at - 2] && !aot_reloc[at - 1] && !aot_known[at - 2] && !aot_known[at - 1] && !aot_known[at] && !aot_known[at + 1])
            aot_guess(cpu, (uint32_t)lduw_le_p(aot_mem + at) << 16 | lduw_le_p(aot_mem + at - 2), true);
}

static void aot_guess_code_table(CPUState *cpu, uint32_t segment, uint32_t first)
{
    for (uint32_t at = first, stop = 0xffff; at + 1 < stop; at += 2) {
        const uint32_t l = segment * 16 + at;
        if (l < aot_lo || l + 1 >= aot_hi || aot_known[l] || aot_known[l + 1]) return;
        const uint32_t target = lduw_le_p(aot_mem + l), key = aot_key(segment, target);
        if (!target || (!(aot_known[LIN(key)] & KNOWN_FUNCTION) && !aot_guess(cpu, key, true))) return;
        if (target > first) stop = MIN(stop, target);
    }
}

static void aot_guess_tables(CPUState *cpu, const Ir *ir)
{
    enum { INDEXED = 0x90, STACK_BASED = 2, STACK_PLUS_INDEX = 3, BP_BASED = 6 };
    g_autoptr(GHashTable) loaded = g_hash_table_new(NULL, NULL);
    for (size_t i = 0; i < aot_nfixup; i++) {
        const uint32_t at = aot_fixups[i];
        if (at > aot_lo && at + 1 < aot_hi && aot_known[at - 1] & KNOWN_START && aot_known[at] == KNOWN_INSIDE && (aot_mem[at - 1] == 0x68 || (aot_mem[at - 1] >= 0xb8 && aot_mem[at - 1] <= 0xbf)))
            g_hash_table_add(loaded, P(lduw_le_p(aot_mem + at)));
    }
    g_autoptr(GArray) data = aot_keys(loaded);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        int rep, seg, os;
        if (!aot_ends_in_call(b)) continue;
        uint32_t pc = aot_last_insn(b);
        pc += aot_prefix(pc, &rep, &seg, &os);
        const uint8_t m = aot_mem[pc + 1], base = m & 7;
        if (aot_mem[pc] != 0xff || (m & 0xf8) != INDEXED || os || (seg >= 0 && seg != R_CS && seg != R_DS) || (seg < 0 && (base == STACK_BASED || base == STACK_PLUS_INDEX || base == BP_BASED))) continue;
        const uint32_t first = lduw_le_p(aot_mem + pc + 2);
        if (seg == R_CS) aot_guess_code_table(cpu, aot_segment(b->key), first);
        for (guint k = 0; seg != R_CS && k < data->len; k++) {
            const uint32_t from = g_array_index(data, uint32_t, k) * 16 + first;
            for (uint32_t at = from; at >= aot_lo && at + 1 < aot_hi && at < from + TABLE_BYTES && first + (at - from) < 0xffff; at += 2)
                if (!aot_known[at] && !aot_known[at + 1] && lduw_le_p(aot_mem + at)) aot_guess(cpu, aot_key(aot_segment(b->key), lduw_le_p(aot_mem + at)), false);
        }
    }
}

static uint32_t aot_nearest(uint32_t segment, uint32_t pc)
{
    for (size_t i = 0; i < aot_nfixup; i++) {
        const uint32_t to = lduw_le_p(aot_mem + aot_fixups[i]);
        if (to > segment && to * 16 <= pc) segment = to;
    }
    return segment;
}

static void aot_guess_gaps(CPUState *cpu, const Ir *ir)
{
    for (guint least = 64; least; least /= 2)
        for (uint32_t pc = aot_lo; pc < aot_hi; pc++) {
            if (aot_known[pc] || !aot_mem[pc] || aot_mem[pc] == 0x90) continue;
            const uint32_t segment = aot_nearest(MIN(aot_base, aot_segment(ir->block[0].key)), pc);
            if (pc - segment * 16 < 0xffff) aot_guess_long(cpu, aot_key(segment, pc - segment * 16), false, least);
        }
}

static bool aot_pointers(CPUState *cpu, const Ir *ir)
{
    const guint known = g_hash_table_size(aot_entry);
    if (aot_mode != QGEN_REAL_MODE || !aot_guesses) return false;
    aot_know_all(ir);
    aot_guess_immediates(cpu, ir, false);
    aot_guess_immediates(cpu, ir, true);
    if (g_hash_table_size(aot_entry) == known) aot_guess_data(cpu);
    if (g_hash_table_size(aot_entry) == known) aot_guess_tables(cpu, ir);
    if (aot_resident && g_hash_table_size(aot_entry) == known) aot_guess_gaps(cpu, ir);
    return g_hash_table_size(aot_entry) > known;
}

static bool aot_opens(CPUState *cpu, uint32_t key, uint32_t next, uint32_t at, uint32_t bytes, bool stored, bool segment)
{
    const uint32_t pc = LIN(key);
    const uint8_t object = aot_object && bytes == SITE ? aot_object[at] : 0;
    uint32_t end;
    if (at + bytes > next) return false;
    if (object) aot_object[at] = 0;
    bool good = !aot_has_site(at - SITE + 1, at + bytes);
    for (uint32_t i = 0; i < bytes; i++) good = good && !aot_live[at + i] && (segment || !(aot_reloc && aot_reloc[at + i]));
    if (good) {
        for (uint32_t i = 0; i < bytes; i++) aot_live[at + i] = (uint8_t)(i + 1);
        aot_cs = aot_segment(key);
        aot_follows = false;
        if (aot_stop_class(pc) == INSN_PLAIN && !aot_generate(cpu, tcg_ctx, key, 1, &end) && end == next && !aot_operands(cpu, tcg_ctx, key, 1, &end) && (stored || !aot_follows)) return true;
        memset(aot_live + at, 0, bytes);
    }
    if (object) aot_object[at] = object;
    return false;
}

static bool aot_find_words(const Ir *ir)
{
    bool found = false;
    if (aot_mode == QGEN_FLAT32) return false;
    aot_know_all(ir);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t origin = aot_origin(aot_segment(b->key));
        uint32_t place[IR_MAX_TEMPS] = { 0 }, value[IR_MAX_TEMPS] = { 0 };
        for (int j = 0; j < b->nop; j++) {
            const IrOp *o = &b->op[j];
            const IrArg *a = o->args;
            if (o->code == IR_OP_SETENV && a[0].value >= IR_SEL0 && a[0].value < IR_SEL0 + 6 && a[1].kind == IR_ARG_TEMP && value[a[1].value]) {
                const uint32_t at = value[a[1].value];
                if (at <= aot_lo || at + 1 >= aot_hi || aot_word[at] || aot_word[at + 1] || (!aot_known[at] && !aot_known[at + 1])) continue;
                if (aot_known[at] & KNOWN_INSIDE && aot_known[at + 1] & KNOWN_INSIDE && !(aot_known[at + 2] & KNOWN_INSIDE)) continue;
                aot_word[at] = 1;
                aot_word[at + 1] = 2;
                found = true;
            }
            const int to = ir_forms[o->code].dest;
            if (to < 0 || a[to].kind != IR_ARG_TEMP) continue;
            uint32_t from = 0;
            if (o->code == IR_OP_ADD && a[3].kind == IR_ARG_CONST) from = a[2].kind == IR_ARG_REG && a[2].value == IR_CS_BASE ? origin : a[2].kind == IR_ARG_TEMP ? place[a[2].value] : 0;
            value[a[to].value] = o->code == IR_OP_LOAD && a[2].kind == IR_ARG_TEMP ? place[a[2].value] : 0;
            place[a[to].value] = from && a[3].value <= 0xffff ? from + (uint32_t)a[3].value : 0;
        }
    }
    return found;
}

static void aot_note_addresses(uint8_t *stored)
{
    GHashTableIter it;
    gpointer key, unused;
    g_hash_table_iter_init(&it, aot_open);
    while (g_hash_table_iter_next(&it, &key, &unused)) {
        const uint32_t at = LIN(GPOINTER_TO_UINT(key));
        if (!aot_referred[at]) stored[at] = 1;
    }
}

typedef struct { uint32_t at, stride; bool loaded; } Place;
typedef struct { uint32_t at, stride, bytes; } Row;

static Place aot_place(const IrOp *o, const Place *reg, const Place *temp)
{
    Place v[2] = { { 0 } };
    uint32_t constant[2] = { 0 };
    for (int i = 0; i < 2 && 2 + i < o->n; i++) {
        const IrArg *a = &o->args[2 + i];
        if (a->kind == IR_ARG_REG && a->value < 8) v[i] = reg[a->value];
        else if (a->kind == IR_ARG_TEMP) v[i] = temp[a->value];
        else if (a->kind == IR_ARG_CONST) constant[i] = (uint32_t)a->value;
    }
    const bool object = o->n > 2 && o->args[2].kind == IR_ARG_REG && o->args[2].value >= IR_OBJECT0 && o->args[2].value <= IR_OBJECT3;
    if (object && aot_foreign[o->args[2].value - IR_OBJECT0]) return (Place){ 0 };
    if (o->code == IR_OP_MOV) return v[0];
    if (o->code == IR_OP_SHL && !v[0].at && constant[1] && constant[1] < 8) return (Place){ 0, 1u << constant[1] };
    if (o->code != IR_OP_ADD) return (Place){ 0 };
    if (v[0].loaded || v[1].loaded) return v[0].loaded && !v[1].at && !constant[1] ? v[0] : (Place){ 0 };
    if (object) return (Place){ constant[1] < aot_hi - aot_origin(aot_cs) ? constant[1] : 0, 0 };
    if (v[0].at && v[1].at) return (Place){ 0 };
    return (Place){ v[0].at || v[1].at ? v[0].at + v[1].at + constant[0] + constant[1] : 0, MAX(v[0].stride, v[1].stride) };
}

static bool aot_switches(uint32_t table, uint8_t value)
{
    bool found = false;
    for (uint32_t at = table; at + SITE <= aot_hi && aot_object[at]; at += SITE) {
        const uint32_t pc = aot_origin(aot_cs) + ldl_le_p(aot_mem + at);
        Patch *patch;
        if (pc < aot_lo || pc >= aot_hi || !(aot_known[pc] & KNOWN_START) || aot_live[pc]) continue;
        if (!(patch = aot_patch(pc))) {
            if (aot_mem[pc] == value) continue;
            patch = g_new0(Patch, 1);
            *patch = (Patch){ .at = pc, .size = 1, .count = 1, .value = { aot_mem[pc] } };
            g_hash_table_insert(aot_patches, P(pc), patch);
        }
        if (memchr(patch->value, value, patch->count) || patch->count == PATCH_VALUES) continue;
        patch->value[patch->count++] = value;
        found = true;
    }
    return found;
}

static bool aot_switched;

static GArray *aot_note_rows(const Ir *ir)
{
    GArray *rows = g_array_new(false, false, sizeof(Row));
    Place *start = g_new0(Place, (gsize)(ir->nblock + 1) * 8);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        Place reg[8], temp[IR_MAX_TEMPS] = { { 0 } };
        memcpy(reg, start + i * 8, sizeof reg);
        aot_cs = aot_segment(b->key);
        for (int j = 0; j < b->nop; j++) {
            const IrOp *o = &b->op[j];
            const IrArg *a = o->args;
            if (o->code == IR_OP_STORE && a[2].kind == IR_ARG_TEMP && temp[a[2].value].loaded) {
                if (a[1].kind == IR_ARG_CONST && a[3].value == 8) aot_switched |= aot_switches(aot_origin(aot_cs) + temp[a[2].value].at, (uint8_t)a[1].value);
            } else if (o->code == IR_OP_STORE && a[2].kind == IR_ARG_TEMP && temp[a[2].value].at) {
                const Row row = { aot_origin(aot_cs) + temp[a[2].value].at, temp[a[2].value].stride, (uint32_t)a[3].value / 8 };
                g_array_append_val(rows, row);
            }
            if (o->code == IR_OP_JUMP) {
                const int to = aot_index(ir, (uint32_t)a[0].value);
                if (to > i) memcpy(start + to * 8, reg, sizeof reg);
            }
            const int to = ir_forms[o->code].dest;
            if (to < 0) continue;
            const bool entry = o->code == IR_OP_LOAD && a[3].value == IR_32U && a[2].kind == IR_ARG_TEMP && temp[a[2].value].at && temp[a[2].value].stride == SITE && !temp[a[2].value].loaded;
            const Place p = entry ? (Place){ temp[a[2].value].at, SITE, true } : aot_place(o, reg, temp);
            if (a[to].kind == IR_ARG_TEMP) temp[a[to].value] = p;
            else if (a[to].kind == IR_ARG_REG && a[to].value < 8) reg[a[to].value] = p;
        }
    }
    g_free(start);
    return rows;
}

static bool aot_find_data(const Ir *ir)
{
    if (aot_mode != QGEN_FLAT32) return false;
    g_autoptr(GArray) rows = aot_note_rows(ir);
    g_autofree uint8_t *target = g_malloc0(sizeof aot_live);
    bool found = false;
    for (int i = 0; i < ir->nblock; i++)
        for (int j = 0; j < ir->block[i].nop; j++)
            if (ir->block[i].op[j].code == IR_OP_JUMP) target[LIN((uint32_t)ir->block[i].op[j].args[0].value)] = 1;
    for (guint i = 0; i < rows->len; i++) {
        const Row *row = &g_array_index(rows, Row, i);
        const int at = row->stride || row->at + row->bytes > aot_hi || aot_word[row->at] ? -1 : aot_index(ir, aot_key(aot_cs, row->at - aot_origin(aot_cs)));
        if (at < 0 || !ir->block[at].seed || target[row->at] || aot_live[row->at]) continue;
        for (uint32_t k = 0; k < row->bytes; k++) aot_word[row->at + k] = (uint8_t)(k + 1);
        found = true;
    }
    return found;
}

static bool aot_opens_segment(CPUState *cpu, uint32_t key, uint32_t next, uint32_t at)
{
    const uint8_t op = aot_mem[at - 1];
    return aot_reloc && aot_reloc[at] == FIXUP_FIRST_BYTE && !aot_live[at] && at - 1 == LIN(key) && next == at + 2 && (op == 0x68 || (op >= 0xb8 && op <= 0xbf)) &&
           aot_opens(cpu, key, next, at, 2, true, true);
}

static bool aot_find_operands(CPUState *cpu, const Ir *ir)
{
    if (aot_mode != QGEN_REAL_MODE && aot_mode != QGEN_FLAT32) return false;
    g_autofree uint8_t *stored = g_malloc0(sizeof aot_live);
    g_autofree uint32_t *insn = g_new0(uint32_t, sizeof aot_live), *after = g_new0(uint32_t, sizeof aot_live);
    bool found = false;
    aot_know_all(ir);
    if (aot_mode == QGEN_FLAT32) aot_note_addresses(stored);
    else aot_note_stores(ir, stored);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t origin = aot_origin(aot_segment(b->key));
        uint32_t pc = LIN(b->key);
        if (aot_live[pc]) continue;
        for (int j = 0; j <= b->nop; j++) {
            if (j < b->nop && b->op[j].code != IR_OP_INSN) continue;
            const uint32_t next = j < b->nop ? origin + (uint32_t)b->op[j].args[0].value : LIN(b->next);
            for (uint32_t at = pc + 1; at < next; at++) {
                insn[at] = aot_key(aot_segment(b->key), pc - origin);
                after[at] = next;
                if (aot_resident && aot_mode == QGEN_REAL_MODE) found |= aot_opens_segment(cpu, insn[at], next, at);
                for (uint32_t bytes = 4; stored[at] && bytes; bytes /= 2)
                    if ((aot_mode == QGEN_FLAT32 || bytes >= stored[at]) && aot_opens(cpu, insn[at], next, at, bytes, aot_mode != QGEN_FLAT32, false)) {
                        found = true;
                        break;
                    }
            }
            pc = MAX(pc, next);
        }
    }
    g_autoptr(GArray) rows = aot_mode == QGEN_FLAT32 ? aot_note_rows(ir) : g_array_new(false, false, sizeof(Row));
    for (guint i = 0; i < rows->len; i++) {
        const Row *row = &g_array_index(rows, Row, i);
        for (uint32_t at = row->at; at < aot_hi && insn[at]; at += row->stride) {
            const uint32_t was = after[at] == at + 4 ? ldl_le_p(aot_mem + at) + after[at] : 0;
            if (!aot_opens(cpu, insn[at], after[at], at, row->bytes, true, false)) break;
            if (was >= aot_lo && was < aot_hi) aot_start(aot_key(aot_segment(insn[at]), was - aot_origin(aot_segment(insn[at]))), true);
            found = true;
            if (!row->stride) break;
        }
    }
    found |= aot_switched;
    aot_switched = false;
    if (found) aot_forget_parts();
    return found;
}

static bool aot_find_patches(const Ir *ir)
{
    bool found = false;
    if (aot_mode != QGEN_REAL_MODE) return false;
    aot_know_all(ir);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t origin = aot_origin(aot_segment(b->key));
        for (int j = 0; j < b->nop; j++) {
            const uint32_t pc = origin + (uint32_t)b->op[j].args[0].value;
            if (b->op[j].code != IR_OP_INSN || aot_mem[pc] != 0x2e || aot_mem[pc + 1] != 0xc6 || aot_mem[pc + 2] != 0x06) continue;
            const uint32_t at = origin + lduw_le_p(aot_mem + pc + 3);
            const uint8_t value = aot_mem[pc + 5];
            uint32_t from = at, to = at + 1;
            if (at < aot_lo || at >= aot_hi || aot_live[at]) continue;
            while (from > aot_lo && aot_known[from] & KNOWN_INSIDE) from--;
            while (to < aot_hi && aot_known[to] == KNOWN_INSIDE) to++;
            if (!(aot_known[from] & KNOWN_START) || (to - from != 1 && to - from != 2 && to - from != 4) || (aot_reloc && aot_fixup_in(MAX(from, 1) - 1, to) >= 0)) continue;
            Patch *patch = aot_patch(from);
            if (!patch) {
                patch = g_new0(Patch, 1);
                *patch = (Patch){ .at = at, .size = to - from, .count = 1, .value = { aot_mem[at] } };
                g_hash_table_insert(aot_patches, P(from), patch);
                found = true;
            }
            if (patch->at != at || memchr(patch->value, value, patch->count) || patch->count == PATCH_VALUES) continue;
            patch->value[patch->count++] = value;
            found = true;
        }
    }
    return found;
}

static gboolean aot_is_cut(gpointer key, gpointer block, gpointer unused)
{
    const Blk *b = block;
    uint32_t end = LIN(b->next);
    bool cut = end <= LIN(b->key);
    for (uint32_t pc = LIN(b->key) + 1; pc < end && !cut; pc++) cut = aot_split[pc] || aot_insn_state[pc] != INSN_UNTRIED;
    return cut;
}

static bool aot_find_unpaired(const Ir *ir)
{
    const guint known = g_hash_table_size(aot_unfollowed_shadows);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        const uint32_t to = aot_irq_shadow_target(b);
        if (to != NO_SHADOW && (to <= b->key || aot_index(ir, to) < 0)) g_hash_table_add(aot_unfollowed_shadows, P(b->kind == IR_CODE ? aot_last_insn(b) : LIN(b->key)));
    }
    return g_hash_table_size(aot_unfollowed_shadows) > known;
}

static Ir *aot_build(CPUState *cpu)
{
    TCGContext *s = tcg_ctx;
    aot_drain(cpu, s);

    GArray *keys = aot_keys(aot_blk);
    for (int pass = 0; pass < 2; pass++) {
        for (guint i = 0; i < keys->len; i++) {
            uint32_t k = g_array_index(keys, uint32_t, i);
            aot_split[LIN(k)] = 1;
        }
        guint before = keys->len, cut = g_hash_table_foreach_remove(aot_blk, aot_is_cut, NULL);
        for (guint i = 0; i < keys->len; i++) aot_queue_block(g_array_index(keys, uint32_t, i), false);
        aot_drain(cpu, s);
        if (!cut && g_hash_table_size(aot_blk) == before) break;
        g_array_unref(keys);
        keys = aot_keys(aot_blk);
    }
    Ir *ir = g_new0(Ir, 1);
    *ir = (Ir){ .lo = aot_lo, .hi = aot_hi, .reloc_exits = aot_reloc_exits, .addressing = aot_mode == QGEN_FLAT32 ? IR_FLAT32 : IR_MARKED, .base = aot_base,
                .block = g_new0(IrBlock, keys->len), .nblock = (int)keys->len };
    for (guint i = 0; i < keys->len; i++) {
        uint32_t k = g_array_index(keys, uint32_t, i);
        Blk *b = g_hash_table_lookup(aot_blk, P(k));
        IrBlock *o = &ir->block[i];
        *o = (IrBlock){ .key = k, .next = b->next, .kind = (IrKind)b->kind, .icount = b->icount,
                        .proc = has(aot_proc, k), .seed = has(aot_entry, k) };
        if (!b->parsed) {
            char *text = g_strdup_printf("%08x %s", k, b->c->str);
            IrBlock *parsed = g_hash_table_lookup(aot_parsed, text);
            if (parsed) g_free(text);
            else {
                g_hash_table_insert(aot_parsed, text, parsed = g_new0(IrBlock, 1));
                if (!aot_parse(b, parsed)) return NULL;
            }
            b->parsed = parsed;
        } else if (b->text && !b->parsed->op && !aot_parse(b->text, b->parsed)) return NULL;
        o->nop = o->room = b->parsed->nop;
        o->op = b->parsed->op;
    }
    g_array_unref(keys);
    qgen_index(ir);
    return ir;
}

static void aot_restore(GHashTable *h, const GArray *keys)
{
    g_hash_table_remove_all(h);
    for (guint i = 0; i < keys->len; i++) g_hash_table_add(h, P(g_array_index(keys, uint32_t, i)));
}

static Ir *aot_explore(CPUState *cpu, GArray *seeds)
{
    for (guint i = 0; i < seeds->len; i++) aot_queue_block(g_array_index(seeds, uint32_t, i), true);
    Ir *ir = aot_build(cpu);
    while (ir && aot_mode != QGEN_FLAT32 && (aot_discover(ir) || aot_pointers(cpu, ir))) {
        aot_drop(ir);
        ir = aot_build(cpu);
    }
    return ir;
}

static Ir *aot_collect(CPUState *cpu, GArray *seeds)
{
    g_autoptr(GArray) proc = aot_keys(aot_proc), open = aot_keys(aot_open);
    for (;;) {
        Ir *ir = aot_explore(cpu, seeds);
        if (!ir) return NULL;
        g_autofree uint8_t *calls = g_new0(uint8_t, ir->nblock + 1), *open_blocks = g_new0(uint8_t, ir->nblock + 1);
        aot_classify_blocks(ir, calls, open_blocks);
        aot_collection = COLLECTION_SETTLED;
        qgen_ends(ir, calls, open_blocks, aot_add_ending);
        if (aot_collection == COLLECTION_SETTLED && !aot_find_unpaired(ir) && !aot_find_words(ir) && !aot_find_operands(cpu, ir) && !aot_find_patches(ir) && !aot_find_data(ir)) return ir;
        aot_drop(ir);
        aot_reset_pass();
        aot_restore(aot_proc, proc);
        aot_restore(aot_open, open);
    }
}
