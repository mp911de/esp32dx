#include "tcg.c"
#include "exec/translator.h"
#include "ir.h"
#include "qgen.h"

static const uint8_t *aot_mem;

enum { B_CODE, B_REP, B_INTERP };
typedef struct {
    uint32_t key;
    int kind;
    uint32_t next;
    GString *c;
    GArray *jumps;
    int icount;
} Blk;

static GHashTable *aot_hole, *aot_blk, *aot_proc, *aot_split, *aot_bad, *aot_entry, *aot_open, *aot_last;
static GQueue *aot_work;
static uint32_t aot_cs, aot_start_pc, aot_lo, aot_hi;
static int aot_fail_insn;
static char aot_error[1024];

#define LIN(k) (((k) >> 16) * 16 + ((k) & 0xffff))
#define P(k) GUINT_TO_POINTER(k)
static bool has(GHashTable *h, uint32_t k) { return g_hash_table_contains(h, P(k)); }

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


static int aot_class(uint32_t pc)
{
    int rep, seg, os, n = aot_prefix(pc, &rep, &seg, &os);
    uint8_t op = aot_mem[pc + n], m = aot_mem[pc + n + 1];
    if (has(aot_bad, pc)) return 2;
    if (rep && ((op >= 0xa4 && op <= 0xa7) || (op >= 0xaa && op <= 0xaf))) return os & 2 ? 2 : 1;
    switch (op) {
    case 0x9d: case 0xcc: case 0xcd: case 0xce: case 0xcf: case 0xe4 ... 0xe7: case 0xec ... 0xef:
    case 0x6c ... 0x6f: case 0xf4: case 0xfb: case 0x62: case 0x63: case 0xf0: case 0xf1: case 0xd8 ... 0xdf: case 0x9b:
        return 2;
    case 0x0f:
        return m <= 0x3f || m == 0xa2 || m == 0xaa || m >= 0xc0 ? 2 : 0;
    case 0xf6: case 0xf7:
        return ((m >> 3) & 7) >= 6 ? 3 : 0;
    }
    return 0;
}

static bool aot_fpemu(uint32_t pc) { return aot_mem[pc] == 0xcd && aot_mem[pc + 1] >= 0x34 && aot_mem[pc + 1] <= 0x3e; }

static int aot_stop(uint32_t pc)
{
    return aot_class(pc) != 0 || has(aot_split, pc) || has(aot_blk, aot_cs << 16 | ((pc - aot_cs * 16) & 0xffff));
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

static const char *ir_arg(TCGContext *s, TCGArg a)
{
    static char b[16][40]; static int k;
    char *r = b[k++ & 15];
    TCGTemp *t = arg_temp(a);
    if (aot_mark_of(t)) {
        sprintf(r, "$%x%c", (uint32_t)t->val, aot_mark_of(t));
    } else if (t->kind == TEMP_CONST) {
        if (t->type == TCG_TYPE_I64) sprintf(r, "$$%" PRIx64, (uint64_t)t->val);
        else sprintf(r, "$%x", (uint32_t)t->val);
    } else if (t->kind == TEMP_GLOBAL) {
        sprintf(r, "%%%s", t->name);
    } else {
        sprintf(r, "%c%d", t->type == TCG_TYPE_I64 ? 'q' : 't', (int)temp_idx(t));
    }
    return r;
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
    g_string_append_printf(b->c, "jump %08x%s\n", k, relative ? "!" : "");
}

static void aot_jump(Blk *b, uint32_t ip) { aot_jump_key(b, aot_cs << 16 | (ip & 0xffff), true); }
static uint32_t aot_far;
static bool aot_far_relative;

#define A(i) ir_arg(s, op->args[i])
#define OUT(...) g_string_append_printf(b->c, __VA_ARGS__)

static bool aot_call(TCGContext *s, TCGOp *op, Blk *b)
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
        OUT("%.3s %c %s %s %s\n", n, n[3], A(0), A(o + 1), A(o + 2));
    }
    else if (!strcmp(n, "lcall_real")) {
        TCGTemp *sh = arg_temp(op->args[o + 3]);
        if (sh->kind != TEMP_CONST || sh->val != 0) return false;
        TCGTemp *cs = arg_temp(op->args[o + 1]), *ip = arg_temp(op->args[o + 2]);
        if (cs->kind == TEMP_CONST && ip->kind == TEMP_CONST) {
            aot_far = (uint32_t)cs->val << 16 | (ip->val & 0xffff);
            aot_far_relative = aot_mark_of(cs) != 0;
        }
        OUT("lcall16 %s %s %s\n", A(o + 1), A(o + 2), A(o + 4));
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

static bool aot_emit(TCGContext *s, Blk *b)
{
    TCGOp *op;
    int insn = 0;
    aot_far = 0;
    bool eip_known = false; uint32_t eip_val = 0;
    int32_t target_cs = aot_cs;
    bool target_relative = true;
    QTAILQ_FOREACH(op, &s->ops, link) {
        const TCGOpDef *d = &tcg_op_defs[op->opc];
        TCGArg *a = op->args;
        int no = d->nb_oargs;
        int w = d->flags & TCG_OPF_64BIT ? 64 : 32;
        if (op->opc != INDEX_op_call && op->opc != INDEX_op_insn_start)
            for (int i = 0; i < no; i++)
                if (arg_temp(a[i])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[i])->name, "eip")) eip_known = false;
#define G1(OPC, N) case glue(glue(INDEX_op_, OPC), _i32): case glue(glue(INDEX_op_, OPC), _i64): OUT(N " %d %s %s\n", w, A(0), A(1)); break;
#define G2(OPC, N) case glue(glue(INDEX_op_, OPC), _i32): case glue(glue(INDEX_op_, OPC), _i64): OUT(N " %d %s %s %s\n", w, A(0), A(1), A(2)); break;
        switch (op->opc) {
        case INDEX_op_insn_start: insn++; OUT("insn %x %u\n", (unsigned)((a[0] - aot_cs * 16) & 0xffff), (unsigned)a[1]); break;
        case INDEX_op_discard: case INDEX_op_mb: break;
        case INDEX_op_set_label: OUT("label %d\n", arg_label(a[0])->id); eip_known = false; if (target_cs != (int32_t)aot_cs) target_cs = -1; break;
        case INDEX_op_br: OUT("br %d\n", arg_label(a[0])->id); break;
        case INDEX_op_brcond_i32: case INDEX_op_brcond_i64:
            OUT("brcond %d %s %s %s %d\n", w, ir_cond(a[2]), A(0), A(1), arg_label(a[3])->id); break;
        case INDEX_op_mov_i32:
            if (arg_temp(a[0])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[0])->name, "eip") && arg_temp(a[1])->kind == TEMP_CONST) {
                eip_known = true; eip_val = arg_temp(a[1])->val;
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
            if (a[2] == offsetof(CPUX86State, segs[R_CS].selector))
                target_cs = arg_temp(a[0])->kind == TEMP_CONST ? (int32_t)(uint16_t)arg_temp(a[0])->val : -1,
                target_relative = aot_mark_of(arg_temp(a[0])) != 0;
            OUT("setenv %s %s\n", n, A(0)); break; }
        case INDEX_op_qemu_ld_i32: case INDEX_op_qemu_ld_i64: {
            MemOp m = get_memop(a[2]);
            int sz = 8 << (m & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return false; }
            OUT("load %d %s %s %d%c%s\n", w, A(0), A(1), sz, m & MO_SIGN ? 's' : 'u', aot_rmw(op) ? " rmw" : "");
            break; }
        case INDEX_op_qemu_st_i32: case INDEX_op_qemu_st_i64: {
            int sz = 8 << (get_memop(a[2]) & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return false; }
            OUT("store %d %s %s %d\n", w, A(0), A(1), sz); break; }
        case INDEX_op_call:
            if (!aot_call(s, op, b)) { aot_fail_insn = insn; return false; }
            if (!strcmp(tcg_call_info(op)->name, "lcall_real")) eip_known = false;
            break;
        case INDEX_op_goto_tb: break;
        case INDEX_op_exit_tb: case INDEX_op_goto_ptr:
            if (aot_far && LIN(aot_far) >= aot_lo && LIN(aot_far) < aot_hi) aot_jump_key(b, aot_far, aot_far_relative);
            else if (aot_far) OUT("leave\n");
            else if (eip_known && target_cs >= 0) aot_jump_key(b, (uint32_t)target_cs << 16 | (eip_val & 0xffff), target_relative);
            else OUT("leave\n");
            break;
        default: aot_fail_insn = insn; return false;
        }
    }
    return true;
}

static void aot_add(uint32_t key, bool entry)
{
    uint32_t l = LIN(key);
    if (l < aot_lo || l >= aot_hi || has(aot_hole, l)) return;
    if (entry) g_hash_table_add(aot_entry, P(key));
    if (has(aot_blk, key)) return;
    g_queue_push_tail(aot_work, P(key));
}

static uint8_t *aot_reloc;
static bool aot_protected16;
static unsigned aot_reloc_exits;

static int aot_fixup_in(uint32_t pc, uint32_t end)
{
    for (uint32_t at = pc; at < end; at++) if (aot_reloc[at] == 1) return at;
    return -1;
}

static void aot_private(TCGContext *s, TCGOp *op, int i, char mark)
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
        if (hit) aot_private(s, hit, 1, '!');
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
                aot_private(s, op, 0, '!');
            else if (op->opc == INDEX_op_mov_i32 && aot_is_cs_base(op->args[0]) && aot_const(op->args[1], word * 16))
                aot_private(s, op, 1, '^');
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

static uint32_t aot_unmarked(TCGContext *s, uint32_t endpc)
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

static int aot_translate_raw(CPUState *cpu, TCGContext *s, uint32_t key, int max, uint32_t *end, int *icount)
{
    static TranslationBlock tb;
    memset(&tb, 0, sizeof tb);
    uint32_t pc = LIN(key);
    uint32_t off = pc & 0xfff;
    tb.pc = pc - off; tb.cs_base = (key >> 16) * 16 - off;
    tb.flags = HF_ADDSEG_MASK | HF_MP_MASK | HF_OSFXSR_MASK | (aot_protected16 ? HF_PE_MASK | 3 << HF_CPL_SHIFT : 0);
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
    if (aot_reloc && !aot_protected16) aot_mark_sources(s, pc + tb.size);
    tcg_optimize(s);
    reachable_code_pass(s);
    liveness_pass_0(s);
    liveness_pass_1(s);
    if (s->nb_indirects > 0 && liveness_pass_2(s)) liveness_pass_1(s);
    if (aot_reloc && !aot_protected16) aot_mark_ljmp(s, pc + tb.size);
    *end = pc + tb.size;
    *icount = tb.icount;
    return 0;
}

static int aot_translate(CPUState *cpu, TCGContext *s, uint32_t key, int max, uint32_t *end, int *icount)
{
    uint32_t start = LIN(key), p = start, e;
    int n = 0, ic;
    while (n < max) {
        if (n > 0 && aot_stop(p)) break;
        if (aot_translate_raw(cpu, s, (key & 0xffff0000u) | ((p - (key >> 16) * 16) & 0xffff), 1, &e, &ic) < 0 || e <= p) break;
        n++; p = e;
    }
    return aot_translate_raw(cpu, s, key, n ? n : 1, end, icount);
}

static bool aot_dynamic_insn(uint32_t pc, uint32_t end)
{
    if (end < pc || end - pc > 15 || aot_reloc[pc] == 2) return true;
    for (uint32_t at = pc; at < end; at++) {
        if (aot_reloc[at] != 1) continue;
        if (aot_protected16) return true;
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

static uint32_t aot_dynamic_pc(TCGContext *s, Blk *b, uint32_t pc, uint32_t end)
{
    if (!aot_reloc) return 0;
    if (b->kind == B_CODE) {
        TCGOp *op;
        QTAILQ_FOREACH(op, &s->ops, link) {
            if (op->opc != INDEX_op_insn_start) continue;
            uint32_t next = op->args[0];
            if (pc != next && aot_dynamic_insn(pc, next)) return pc;
            pc = next;
        }
    }
    return aot_dynamic_insn(pc, end) ? pc : 0;
}

static uint32_t aot_wraps(TCGContext *s, Blk *b, uint32_t pc, uint32_t end)
{
    uint32_t top = aot_protected16 ? aot_hi : aot_cs * 16 + 0xffff;
    if (end <= top) return 0;
    if (b->kind == B_CODE) {
        TCGOp *op;
        QTAILQ_FOREACH(op, &s->ops, link) {
            if (op->opc != INDEX_op_insn_start) continue;
            uint32_t next = op->args[0];
            if (next > top) return pc;
            pc = next;
        }
    }
    return pc;
}

static void aot_block(CPUState *cpu, TCGContext *s, uint32_t key)
{
    if (has(aot_blk, key) || has(aot_hole, LIN(key))) return;
    Blk *b = g_new0(Blk, 1);
    b->key = key; aot_cs = key >> 16; b->c = g_string_new(""); b->jumps = g_array_new(false, false, 4);
    uint32_t pc = LIN(key), end = 0;
    int ic = 1, cls = aot_class(pc), rep, seg, os;
    if (cls == 1) {
        int n = aot_prefix(pc, &rep, &seg, &os);
        uint8_t op = aot_mem[pc + n];
        b->kind = B_REP; end = pc + n + 1;
        OUT("rep %02x %d %s %d %x\n", op & ~1, op & 1 ? (os & 1 ? 4 : 2) : 1, aot_seg[seg < 0 ? R_DS : seg], rep == 0xf3, key & 0xffff);
        aot_jump(b, end - aot_cs * 16);
    } else if (cls == 2 && !aot_protected16 && !has(aot_bad, pc) && (aot_mem[pc] == 0x9d || aot_mem[pc] == 0xfb || aot_mem[pc] == 0xcf || (aot_mem[pc] == 0xcd && !aot_fpemu(pc)))) {
        uint8_t op = aot_mem[pc];
        b->kind = B_REP; end = pc + (op == 0xcd ? 2 : 1);
        uint32_t ip = key & 0xffff, nx = (end - aot_cs * 16) & 0xffff;
        if (op == 0xcf) OUT("native_iret\n");
        else if (op == 0xcd) OUT("native_int %x %x %x\n", aot_mem[pc + 1], ip, nx);
        else {
            if (op == 0x9d) OUT("native_popf %x\n", nx); else OUT("native_sti %x\n", ip);
            aot_jump(b, nx);
        }
    } else if (cls == 2) {
interp:
        b->kind = B_INTERP; g_string_truncate(b->c, 0); g_array_set_size(b->jumps, 0);
        if (aot_translate(cpu, s, key, 1, &end, &ic) < 0) end = pc + 1;
        OUT("interp %x\n", key & 0xffff);
    } else {
        int max = 400;
again:
        g_string_truncate(b->c, 0); g_array_set_size(b->jumps, 0);
        if (aot_translate(cpu, s, key, max, &end, &ic) < 0) { max = max / 2; if (max) goto again; goto interp; }
        if (!aot_emit(s, b)) {
            if (aot_fail_insn <= 1) {
                g_hash_table_add(aot_bad, P(pc));
                goto interp;
            }
            max = aot_fail_insn - 1;
            goto again;
        }
    }
    uint32_t wrap = aot_wraps(s, b, pc, end);
    if (wrap) {
        g_hash_table_add(aot_bad, P(wrap));
        g_hash_table_add(aot_hole, P(wrap));
        if (wrap != pc) aot_add(key, false);
        g_string_free(b->c, true);
        g_array_free(b->jumps, true);
        g_free(b);
        return;
    }
    uint32_t dynamic = aot_protected16 && b->kind == B_INTERP ? 0 : aot_dynamic_pc(s, b, pc, end);
    if (!dynamic && b->kind == B_CODE && !aot_protected16) dynamic = aot_unmarked(s, end);
    if (dynamic) {
        aot_reloc_exits++;
        g_hash_table_add(aot_bad, P(dynamic));
        if (!aot_protected16) g_hash_table_add(aot_hole, P(dynamic));
        if (dynamic != pc || aot_protected16) aot_add(key, false);
        g_string_free(b->c, true);
        g_array_free(b->jumps, true);
        g_free(b);
        return;
    }
    b->icount = ic;
    b->next = aot_cs << 16 | ((end - aot_cs * 16) & 0xffff);
    g_hash_table_insert(aot_blk, P(key), b);
    for (guint i = 0; i < b->jumps->len; i++) aot_add(g_array_index(b->jumps, uint32_t, i), false);
    if (cls == 2 && b->kind == B_REP) { if (aot_mem[pc] != 0xcf && !has(aot_last, key)) aot_add(b->next, true); return; }
    if (b->kind == B_INTERP) {
        int n = aot_prefix(pc, &rep, &seg, &os);
        uint8_t op = aot_mem[pc + n];
        if (op != 0xcf && !aot_fpemu(pc + n)) aot_add(b->next, true);
        return;
    }

    uint32_t last = pc;
    if (cls != 1) {
        TCGOp *op;
        QTAILQ_FOREACH(op, &s->ops, link) if (op->opc == INDEX_op_insn_start) last = op->args[0];
        int n = aot_prefix(last, &rep, &seg, &os);
        uint8_t o = aot_mem[last + n], m = aot_mem[last + n + 1];
        if (o == 0xe8 || o == 0x9a || (o == 0xff && (((m >> 3) & 7) == 2 || ((m >> 3) & 7) == 3))) {
            aot_add(b->next, true);
            for (guint i = 0; i < b->jumps->len; i++) {
                uint32_t k = g_array_index(b->jumps, uint32_t, i);
                g_hash_table_add(aot_proc, P(k)); aot_add(k, true);
            }
            if (o == 0x9a && aot_reloc && aot_reloc[last + n + 3] == 1) {
                uint32_t k = (uint32_t)lduw_le_p(aot_mem + last + n + 3) << 16 | lduw_le_p(aot_mem + last + n + 1);
                if (LIN(k) >= aot_lo && LIN(k) < aot_hi) { g_hash_table_add(aot_proc, P(k)); aot_add(k, true); }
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
    while (!g_queue_is_empty(aot_work)) aot_block(cpu, s, GPOINTER_TO_UINT(g_queue_pop_head(aot_work)));
}

static void aot_tables(void)
{
    aot_blk = g_hash_table_new(NULL, NULL); aot_proc = g_hash_table_new(NULL, NULL); aot_split = g_hash_table_new(NULL, NULL);
    aot_hole = g_hash_table_new(NULL, NULL); aot_bad = g_hash_table_new(NULL, NULL); aot_entry = g_hash_table_new(NULL, NULL); aot_work = g_queue_new();
    aot_reloc_exits = 0;
}

static bool aot_fixup(uint32_t at, size_t len)
{
    if (at + 1 >= len) return false;
    if (!aot_reloc) aot_reloc = g_malloc0(len);
    aot_reloc[at] = 1; aot_reloc[at + 1] = 2;
    return true;
}

static Ir *aot_collect(CPUState *cpu, GArray *seeds);
static Ir *aot_loop(CPUState *cpu, GArray *entries);

Ir *aot_program(CPUState *cpu, const QgenProgram *program, const char **why)
{
    aot_mem = program->memory;
    aot_lo = program->lo;
    aot_hi = program->hi;
    aot_tables();
    aot_marked = g_hash_table_new(NULL, NULL);
    aot_open = g_hash_table_new(NULL, NULL);
    aot_last = g_hash_table_new(NULL, NULL);
    aot_base = program->base;
    aot_protected16 = program->protected16;
    g_free(aot_reloc);
    aot_reloc = NULL;
    for (size_t i = 0; i < program->nfixup; i++)
        if (aot_protected16 && program->fixup[i] < program->size) {
            if (!aot_reloc) aot_reloc = g_malloc0(program->size);
            aot_reloc[program->fixup[i]] = 1;
        } else if (!aot_fixup(program->fixup[i], program->size)) {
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
    Ir *ir = program->loop ? aot_loop(cpu, seeds) : aot_collect(cpu, seeds);
    if (!ir) *why = aot_error;
    return ir;
}

static bool aot_shadows(const Ir *ir, GHashTable *continuation)
{
    g_autofree int *fn = g_new(int, ir->nblock + 1), *first = g_new(int, ir->nblock + 1);
    g_autofree uint8_t *entry = g_new(uint8_t, ir->nblock + 1);
    qgen_layout(ir, fn, entry, first);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        bool shadow = false;
        for (int j = 0; j < b->nop; j++)
            shadow |= b->op[j].code == IR_OP_NATIVE_STI || (b->op[j].code == IR_OP_SETENV && b->op[j].args[0].value == IR_SEL2);
        if (!shadow) continue;
        int t = -1;
        uint32_t k = 0;
        if (b->nop && b->op[b->nop - 1].code == IR_OP_JUMP) {
            k = (uint32_t)b->op[b->nop - 1].args[0].value;
            for (int j = 0; j < ir->nblock && t < 0; j++)
                if (ir->block[j].key == k) t = j;
        }
        if (t < 0 || (fn[t] == fn[i] && k <= b->key)) {
            snprintf(aot_error, sizeof aot_error, "unresolved interrupt shadow at %08x", b->key);
            return false;
        }
        g_hash_table_add(continuation, P((b->key & 0xffff0000u) | (k & 0xffff)));
    }
    return true;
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
        if (k >> 16 == segment && start[fn[i]] == previous) g_hash_table_add(continuation, P(k));
        segment = k >> 16;
        previous = end[fn[i]];
    }
}

static Ir *aot_again(CPUState *cpu, GArray *keys, GHashTable *continuation)
{
    aot_tables();
    for (guint i = 0; i < keys->len; i++) {
        uint32_t k = g_array_index(keys, uint32_t, i);
        if (!has(continuation, k)) g_hash_table_add(aot_proc, P(k));
    }
    return aot_collect(cpu, keys);
}

static Ir *aot_loop(CPUState *cpu, GArray *entries)
{
    Ir *ir = aot_collect(cpu, entries);
    if (!ir) return NULL;
    GHashTable *continuation = g_hash_table_new(NULL, NULL);
    if (!aot_shadows(ir, continuation)) return NULL;
    GArray *keys = g_array_new(false, false, 4);
    for (int i = 0; i < ir->nblock; i++) g_array_append_val(keys, ir->block[i].key);
    if (keys->len > 1024) {
        ir = aot_again(cpu, keys, continuation);
        if (!ir) return NULL;
        aot_layout_continuations(ir, continuation);
    }
    return aot_again(cpu, keys, continuation);
}

static bool aot_calls(const IrBlock *b)
{
    if (b->kind != IR_CODE) return false;
    uint32_t ip = 0;
    int rep, seg, os;
    for (int i = 0; i < b->nop; i++) if (b->op[i].code == IR_OP_INSN) ip = (uint32_t)b->op[i].args[0].value;
    uint32_t pc = (b->key >> 16) * 16 + ip;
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
    aot_add(key, true);
}

static void aot_handler(uint32_t key) { aot_start(key, true); }

static void aot_end(uint32_t key) { g_hash_table_add(aot_last, P(key)); }

static void aot_known(const Ir *ir, uint8_t *calls, uint8_t *open)
{
    for (int i = 0; i < ir->nblock; i++) {
        calls[i] = aot_calls(&ir->block[i]) ? CALLS : has(aot_last, ir->block[i].key) ? ENDS : 0;
        open[i] = has(aot_open, ir->block[i].key);
    }
}

static void aot_table(const Ir *ir, int block, const uint8_t *used)
{
    const IrBlock *b = &ir->block[block];
    bool call = aot_calls(b);
    uint32_t first = 0, stop = 0x10000;
    while (first < 0xffff && !used[first]) first++;
    for (int i = 0; i < ir->nblock; i++) {
        uint32_t at = LIN(ir->block[i].key) - (b->key >> 16) * 16;
        if (at > first && at < stop) stop = at;
    }
    for (uint32_t at = first; at + 1 < stop; at++) {
        uint32_t l = (b->key >> 16) * 16 + at;
        if (!used[at] || l < aot_lo || l + 1 >= aot_hi || (aot_reloc && (aot_reloc[l] || aot_reloc[l + 1]))) continue;
        uint32_t target = lduw_le_p(aot_mem + l);
        if (target > first && target < stop) stop = target;
        aot_start((b->key & 0xffff0000u) | target, call);
    }
}

static bool aot_follow(const Ir *ir)
{
    guint known = g_hash_table_size(aot_entry);
    g_autofree uint8_t *calls = g_new0(uint8_t, ir->nblock + 1), *open = g_new0(uint8_t, ir->nblock + 1);
    aot_known(ir, calls, open);
    qgen_tables(ir, calls, open, aot_table);
    aot_known(ir, calls, open);
    qgen_vectors(ir, calls, open, aot_handler);
    return g_hash_table_size(aot_entry) > known;
}

static gboolean aot_cut(gpointer key, gpointer block, gpointer unused)
{
    const Blk *b = block;
    uint32_t end = LIN(b->next);
    bool cut = end <= LIN(b->key);
    for (uint32_t pc = LIN(b->key) + 1; pc < end && !cut; pc++) cut = has(aot_split, pc) || has(aot_bad, pc);
    return cut;
}

static Ir *aot_build(CPUState *cpu)
{
    TCGContext *s = tcg_ctx;
    aot_drain(cpu, s);

    GArray *keys = aot_keys(aot_blk);
    for (int pass = 0; pass < 2; pass++) {
        keys = aot_keys(aot_blk);
        for (guint i = 0; i < keys->len; i++) {
            uint32_t k = g_array_index(keys, uint32_t, i);
            g_hash_table_add(aot_split, P(LIN(k)));
        }
        g_hash_table_foreach_remove(aot_blk, aot_cut, NULL);
        for (guint i = 0; i < keys->len; i++) aot_add(g_array_index(keys, uint32_t, i), false);
        aot_drain(cpu, s);
    }
    keys = aot_keys(aot_blk);
    Ir *ir = g_new0(Ir, 1);
    *ir = (Ir){ .lo = aot_lo, .hi = aot_hi, .reloc_exits = aot_reloc_exits, .marked = true, .base = aot_base,
                .block = g_new0(IrBlock, keys->len), .nblock = (int)keys->len };
    for (guint i = 0; i < keys->len; i++) {
        uint32_t k = g_array_index(keys, uint32_t, i);
        Blk *b = g_hash_table_lookup(aot_blk, P(k));
        IrBlock *o = &ir->block[i];
        *o = (IrBlock){ .key = k, .next = b->next, .kind = (IrKind)b->kind, .icount = b->icount,
                        .proc = has(aot_proc, k), .seed = has(aot_entry, k) };
        for (char *line = b->c->str, *end; (end = strchr(line, '\n')); line = end + 1) {
            *end = 0;
            if (ir_add_op(o, line)) {
                *end = '\n';
                continue;
            }
            snprintf(aot_error, sizeof aot_error, "block %08x: bad operation %s", k, line);
            return NULL;
        }
    }
    return ir;
}

static void aot_restore(GHashTable *h, const GArray *keys)
{
    g_hash_table_remove_all(h);
    for (guint i = 0; i < keys->len; i++) g_hash_table_add(h, P(g_array_index(keys, uint32_t, i)));
}

static Ir *aot_grow(CPUState *cpu, GArray *seeds)
{
    for (guint i = 0; i < seeds->len; i++) aot_add(g_array_index(seeds, uint32_t, i), true);
    Ir *ir = aot_build(cpu);
    while (ir && aot_follow(ir)) {
        ir_free(ir);
        ir = aot_build(cpu);
    }
    return ir;
}

static Ir *aot_collect(CPUState *cpu, GArray *seeds)
{
    g_autoptr(GArray) proc = aot_keys(aot_proc), open = aot_keys(aot_open);
    for (;;) {
        Ir *ir = aot_grow(cpu, seeds);
        if (!ir) return NULL;
        guint known = g_hash_table_size(aot_last);
        g_autofree uint8_t *calls = g_new0(uint8_t, ir->nblock + 1), *open_blocks = g_new0(uint8_t, ir->nblock + 1);
        aot_known(ir, calls, open_blocks);
        qgen_ends(ir, calls, open_blocks, aot_end);
        if (g_hash_table_size(aot_last) == known) return ir;
        ir_free(ir);
        aot_tables();
        aot_restore(aot_proc, proc);
        aot_restore(aot_open, open);
    }
}
