/* Ahead-of-time output for QEMU's x86 frontend: the optimized TCG ops of a real-mode program, written as C. */
#include "exec/translator.h"
extern const uint8_t *aot_mem;
extern int (*aot_stop)(uint32_t pc);

enum { B_CODE, B_REP, B_INTERP };
typedef struct {
    uint32_t key;            /* cs << 16 | ip */
    int kind;
    uint32_t next;           /* key after the last instruction */
    GString *c;
    GArray *jumps;           /* const successors */
    bool entry;
    int fn, label, icount;
} Blk;

static GHashTable *aot_hole, *aot_blk, *aot_proc, *aot_split, *aot_bad, *aot_entry;
static GQueue *aot_work;
static Blk *aot_cur;
static uint32_t aot_cs, aot_start_pc, aot_lo = 0xa0000, aot_hi;
static int aot_fail_insn;
static char aot_fail_why[128];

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
        case 0x66: *os32 = 1; break;
        case 0x67: *os32 |= 2; break;
        case 0xf2: case 0xf3: *rep = aot_mem[pc + n]; break;
        default: return n;
        }
        if (n > 8) return n;
    }
}

/* 0 plain, 1 repeated string, 2 interpreter only, 3 starts its own block */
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

static int aot_stop_hook(uint32_t pc)
{
    return aot_class(pc) != 0 || has(aot_split, pc) || has(aot_blk, aot_cs << 16 | ((pc - aot_cs * 16) & 0xffff));
}

static const char *const aot_seg[6] = { "es", "cs", "ss", "ds", "fs", "gs" };
#define OFF(f) offsetof(CPUX86State, f)

static const char *aot_envname(intptr_t off)
{
    static char b[4][24]; static int k;
    char *r = b[k++ & 3];
    for (int i = 0; i < 6; i++) if (off == OFF(segs[i].selector)) { sprintf(r, "s->sel[%d]", i); return r; }
    if (off == OFF(eflags)) return "s->eflags";
    if (off == OFF(df)) return "s->df";
    if (off == OFF(hflags)) return "s->ignored";
    return NULL;
}

static bool aot_tmp[TCG_MAX_TEMPS];
static const char *aot_arg(TCGContext *s, TCGArg a)
{
    static char b[16][40]; static int k;
    char *r = b[k++ & 15];
    TCGTemp *t = arg_temp(a);
    if (t->kind == TEMP_CONST) {
        if (t->type == TCG_TYPE_I64) sprintf(r, "0x%" PRIx64 "ull", (uint64_t)t->val);
        else sprintf(r, "0x%xu", (uint32_t)t->val);
    } else if (t->kind == TEMP_GLOBAL) {
        return t->name;
    } else {
        aot_tmp[temp_idx(t)] = true;
        sprintf(r, "t%d", (int)temp_idx(t));
    }
    return r;
}

static bool aot_fail(const char *why) { snprintf(aot_fail_why, sizeof aot_fail_why, "%s", why); return false; }

static void aot_jump_key(Blk *b, uint32_t k)
{
    g_array_append_val(b->jumps, k);
    g_string_append_printf(b->c, "    @J%08x@\n", k);
}

static void aot_jump(Blk *b, uint32_t ip) { aot_jump_key(b, aot_cs << 16 | (ip & 0xffff)); }
static uint32_t aot_far;

static const char *aot_cond(TCGCond c, bool w, const char *a, const char *b)
{
    static char r[4][120]; static int k;
    char *o = r[k++ & 3];
    const char *st = w ? "s64" : "s32";
    switch (c) {
    case TCG_COND_NEVER: return "0"; case TCG_COND_ALWAYS: return "1";
#define C(n, x) case n: snprintf(o, 120, "%s " x " %s", a, b); return o;
    C(TCG_COND_EQ, "==") C(TCG_COND_NE, "!=") C(TCG_COND_LTU, "<") C(TCG_COND_GEU, ">=") C(TCG_COND_LEU, "<=") C(TCG_COND_GTU, ">")
#undef C
#define C(n, x) case n: snprintf(o, 120, "(%s)%s " x " (%s)%s", st, a, st, b); return o;
    C(TCG_COND_LT, "<") C(TCG_COND_GE, ">=") C(TCG_COND_LE, "<=") C(TCG_COND_GT, ">")
#undef C
    default: return "0 /*cond*/";
    }
}

static bool aot_call(TCGContext *s, TCGOp *op, Blk *b)
{
    const char *n = tcg_call_info(op)->name;
    int o = TCGOP_CALLO(op);
#define A(i) aot_arg(s, op->args[i])
#define OUT(...) g_string_append_printf(b->c, "    " __VA_ARGS__)
    if (!strcmp(n, "lookup_tb_ptr")) return true;
    if (!strcmp(n, "cc_compute_all")) OUT("%s = cc_all(%s, %s, %s, %s);\n", A(0), A(1), A(2), A(3), A(4));
    else if (!strcmp(n, "cc_compute_c")) OUT("%s = cc_c(%s, %s, %s, %s);\n", A(0), A(1), A(2), A(3), A(4));
    else if (!strcmp(n, "read_eflags")) OUT("%s = cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | (s->eflags & ~0x30000u);\n", A(0));
    else if (!strncmp(n, "div", 3) || !strncmp(n, "idiv", 4)) {
        const char *sg = n[0] == 'i' ? "i" : ""; char sz = n[n[0] == 'i' ? 4 : 3];
        if (sz == 'q') return aot_fail(n);
        OUT("if (rt_%sdiv%c_bad(eax, edx, %s)) INTERP(0x%x);\n", sg, sz, A(o + 1), (unsigned)(aot_start_pc - aot_cs * 16));
        OUT("{ u64 r = rt_%sdiv%c(eax, edx, %s); eax = (u32)r; edx = (u32)(r >> 32); }\n", sg, sz, A(o + 1));
    }
    else if (!strcmp(n, "aam") || !strcmp(n, "aad")) OUT("eax = rt_%s(eax, %s); cc_dst = eax & 0xff;\n", n, A(o + 1));
    else if (!strcmp(n, "aaa") || !strcmp(n, "aas") || !strcmp(n, "daa") || !strcmp(n, "das"))
        OUT("{ u64 r = rt_%s(eax, cc_all(cc_dst, cc_src, cc_src2, cc_op)); eax = (u32)r; cc_src = (u32)(r >> 32); }\n", n);
    else if (!strncmp(n, "rcl", 3) || !strncmp(n, "rcr", 3)) {
        if (n[3] == 'q') return aot_fail(n);
        OUT("{ u64 r = rt_%s(%s, %s, cc_src); %s = (u32)r; cc_src = (u32)(r >> 32); }\n", n, A(o + 1), A(o + 2), A(0));
    }
    else if (!strcmp(n, "lcall_real")) {
        TCGTemp *sh = arg_temp(op->args[o + 3]);
        if (sh->kind != TEMP_CONST || sh->val != 0) return aot_fail("lcall32");
        TCGTemp *cs = arg_temp(op->args[o + 1]), *ip = arg_temp(op->args[o + 2]);
        if (cs->kind == TEMP_CONST && ip->kind == TEMP_CONST) aot_far = (uint32_t)cs->val << 16 | (ip->val & 0xffff);
        OUT("{ u32 ns = %s, no = %s, sp = esp;\n", A(o + 1), A(o + 2));
        OUT("  sp -= 2; ST16(ss_base + (sp & 0xffff), s->sel[1]); sp -= 2; ST16(ss_base + (sp & 0xffff), %s);\n", A(o + 4));
        OUT("  esp = (esp & ~0xffffu) | (sp & 0xffff); eip = no; s->sel[1] = ns & 0xffff; cs_base = (ns & 0xffff) << 4; }\n");
    }
    else return aot_fail(n);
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
    memset(aot_tmp, 0, sizeof(aot_tmp));
    QTAILQ_FOREACH(op, &s->ops, link) {
        const TCGOpDef *d = &tcg_op_defs[op->opc];
        TCGArg *a = op->args;
        int no = d->nb_oargs;
        bool w = d->flags & TCG_OPF_64BIT;
        const char *T = w ? "u64" : "u32", *S = w ? "s64" : "s32";
        int bits = w ? 64 : 32;
        if (op->opc != INDEX_op_call && op->opc != INDEX_op_insn_start)
            for (int i = 0; i < no; i++)
                if (arg_temp(a[i])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[i])->name, "eip")) eip_known = false;
#define B2(OPC, X) case glue(glue(INDEX_op_, OPC), _i32): case glue(glue(INDEX_op_, OPC), _i64): OUT("%s = %s " X " %s;\n", A(0), A(1), A(2)); break;
        switch (op->opc) {
        case INDEX_op_insn_start: insn++; OUT("FIP(0x%x, %u);\n", (unsigned)((a[0] - aot_cs * 16) & 0xffff), (unsigned)a[1]); break;
        case INDEX_op_discard: case INDEX_op_mb: break;
        case INDEX_op_set_label: OUT("X%08x_%d: ;\n", b->key, arg_label(a[0])->id); eip_known = false; if (target_cs != (int32_t)aot_cs) target_cs = -1; break;
        case INDEX_op_br: OUT("goto X%08x_%d;\n", b->key, arg_label(a[0])->id); break;
        case INDEX_op_brcond_i32: case INDEX_op_brcond_i64:
            OUT("if (%s) goto X%08x_%d;\n", aot_cond(a[2], w, A(0), A(1)), b->key, arg_label(a[3])->id); break;
        case INDEX_op_mov_i32:
            if (arg_temp(a[0])->kind == TEMP_GLOBAL && !strcmp(arg_temp(a[0])->name, "eip") && arg_temp(a[1])->kind == TEMP_CONST) {
                eip_known = true; eip_val = arg_temp(a[1])->val;
            }
            /* fall through */
        case INDEX_op_mov_i64: OUT("%s = %s;\n", A(0), A(1)); break;
        case INDEX_op_setcond_i32: case INDEX_op_setcond_i64: OUT("%s = %s;\n", A(0), aot_cond(a[3], w, A(1), A(2))); break;
        case INDEX_op_movcond_i32: case INDEX_op_movcond_i64:
            OUT("%s = (%s) ? %s : %s;\n", A(0), aot_cond(a[5], w, A(1), A(2)), A(3), A(4)); break;
        B2(add, "+") B2(sub, "-") B2(mul, "*") B2(and, "&") B2(or, "|") B2(xor, "^")
        case INDEX_op_shl_i32: case INDEX_op_shl_i64: OUT("%s = %s << (%s & %d);\n", A(0), A(1), A(2), bits - 1); break;
        case INDEX_op_shr_i32: case INDEX_op_shr_i64: OUT("%s = %s >> (%s & %d);\n", A(0), A(1), A(2), bits - 1); break;
        case INDEX_op_sar_i32: case INDEX_op_sar_i64: OUT("%s = (%s)((%s)%s >> (%s & %d));\n", A(0), T, S, A(1), A(2), bits - 1); break;
        case INDEX_op_rotl_i32: OUT("%s = rol32(%s, %s);\n", A(0), A(1), A(2)); break;
        case INDEX_op_rotr_i32: OUT("%s = ror32(%s, %s);\n", A(0), A(1), A(2)); break;
        case INDEX_op_not_i32: case INDEX_op_not_i64: OUT("%s = ~%s;\n", A(0), A(1)); break;
        case INDEX_op_neg_i32: case INDEX_op_neg_i64: OUT("%s = -%s;\n", A(0), A(1)); break;
        case INDEX_op_andc_i32: case INDEX_op_andc_i64: OUT("%s = %s & ~%s;\n", A(0), A(1), A(2)); break;
        case INDEX_op_orc_i32: case INDEX_op_orc_i64: OUT("%s = %s | ~%s;\n", A(0), A(1), A(2)); break;
        case INDEX_op_eqv_i32: case INDEX_op_eqv_i64: OUT("%s = ~(%s ^ %s);\n", A(0), A(1), A(2)); break;
        case INDEX_op_ext8s_i32: case INDEX_op_ext8s_i64: OUT("%s = (%s)(%s)(s8)%s;\n", A(0), T, S, A(1)); break;
        case INDEX_op_ext16s_i32: case INDEX_op_ext16s_i64: OUT("%s = (%s)(%s)(s16)%s;\n", A(0), T, S, A(1)); break;
        case INDEX_op_ext32s_i64: case INDEX_op_ext_i32_i64: OUT("%s = (u64)(s64)(s32)%s;\n", A(0), A(1)); break;
        case INDEX_op_ext8u_i32: case INDEX_op_ext8u_i64: OUT("%s = (u8)%s;\n", A(0), A(1)); break;
        case INDEX_op_ext16u_i32: case INDEX_op_ext16u_i64: OUT("%s = (u16)%s;\n", A(0), A(1)); break;
        case INDEX_op_ext32u_i64: case INDEX_op_extu_i32_i64: OUT("%s = (u32)%s;\n", A(0), A(1)); break;
        case INDEX_op_extrl_i64_i32: OUT("%s = (u32)%s;\n", A(0), A(1)); break;
        case INDEX_op_extrh_i64_i32: OUT("%s = (u32)(%s >> 32);\n", A(0), A(1)); break;
        case INDEX_op_bswap32_i32: OUT("%s = __builtin_bswap32(%s);\n", A(0), A(1)); break;
        case INDEX_op_deposit_i32: case INDEX_op_deposit_i64: {
            uint64_t m = (a[4] == 64 ? -1ull : (1ull << a[4]) - 1) << a[3];
            OUT("%s = (%s & ~(%s)0x%" PRIx64 "ull) | (((%s)%s << %d) & (%s)0x%" PRIx64 "ull);\n", A(0), A(1), T, m, T, A(2), (int)a[3], T, m);
            break; }
        case INDEX_op_extract_i32: case INDEX_op_extract_i64:
            OUT("%s = (%s >> %d) & (%s)0x%" PRIx64 "ull;\n", A(0), A(1), (int)a[2], T, (1ull << a[3]) - 1); break;
        case INDEX_op_sextract_i32: case INDEX_op_sextract_i64:
            OUT("%s = (%s)((%s)((%s)%s << %d) >> %d);\n", A(0), T, S, T, A(1), (int)(bits - a[2] - a[3]), (int)(bits - a[3])); break;
        case INDEX_op_extract2_i32: OUT("%s = (u32)((((u64)%s << 32) | %s) >> %d);\n", A(0), A(2), A(1), (int)a[3]); break;
        case INDEX_op_clz_i32: OUT("%s = %s ? (u32)__builtin_clz(%s) : %s;\n", A(0), A(1), A(1), A(2)); break;
        case INDEX_op_ctz_i32: OUT("%s = %s ? (u32)__builtin_ctz(%s) : %s;\n", A(0), A(1), A(1), A(2)); break;
        case INDEX_op_ld_i32: case INDEX_op_ld16u_i32: case INDEX_op_ld8u_i32: {
            const char *n = aot_envname(a[2]);
            if (a[2] < 0) break;
            if (!n) { char e[60]; sprintf(e, "env load %ld", (long)a[2]); aot_fail_insn = insn; return aot_fail(e); }
            OUT("%s = %s%s;\n", A(0), op->opc == INDEX_op_ld16u_i32 ? "(u16)" : "", n); break; }
        case INDEX_op_st_i32: case INDEX_op_st16_i32: {
            const char *n = aot_envname(a[2]);
            if (a[2] < 0) break;
            if (!n) { char e[60]; sprintf(e, "env store %ld", (long)a[2]); aot_fail_insn = insn; return aot_fail(e); }
            if (a[2] == offsetof(CPUX86State, segs[R_CS].selector))
                target_cs = arg_temp(a[0])->kind == TEMP_CONST ? (int32_t)(uint16_t)arg_temp(a[0])->val : -1;
            OUT("%s = %s;\n", n, A(0)); break; }
        case INDEX_op_qemu_ld_i32: case INDEX_op_qemu_ld_i64: {
            MemOp m = get_memop(a[2]);
            int sz = 8 << (m & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return aot_fail("ld64"); }
            const char *rw = aot_rmw(op) ? "W" : "";
            if (m & MO_SIGN) OUT("%s = (%s)(%s)(s%d)LD%s%d(%s);\n", A(0), T, S, sz, rw, sz, A(1));
            else OUT("%s = LD%s%d(%s);\n", A(0), rw, sz, A(1));
            break; }
        case INDEX_op_qemu_st_i32: case INDEX_op_qemu_st_i64: {
            int sz = 8 << (get_memop(a[2]) & MO_SIZE);
            if (sz == 64) { aot_fail_insn = insn; return aot_fail("st64"); }
            OUT("ST%d(%s, %s);\n", sz, A(1), A(0)); break; }
        case INDEX_op_call:
            if (!aot_call(s, op, b)) { aot_fail_insn = insn; return false; }
            if (!strcmp(tcg_call_info(op)->name, "lcall_real")) eip_known = false;
            break;
        case INDEX_op_goto_tb: break;
        case INDEX_op_exit_tb: case INDEX_op_goto_ptr:
            if (aot_far && LIN(aot_far) >= aot_lo && LIN(aot_far) < aot_hi) aot_jump_key(b, aot_far);
            else if (aot_far) OUT("LEAVE();\n");
            else if (eip_known && target_cs >= 0) aot_jump_key(b, (uint32_t)target_cs << 16 | (eip_val & 0xffff));
            else OUT("LEAVE();\n");
            break;
        default: aot_fail_insn = insn; return aot_fail(d->name);
        }
    }
    GString *decl = g_string_new("");
    for (int i = s->nb_globals; i < s->nb_temps; i++)
        if (aot_tmp[i]) g_string_append_printf(decl, "    %s t%d;\n", s->temps[i].type == TCG_TYPE_I64 ? "u64" : "u32", i);
    g_string_prepend(b->c, decl->str);
    g_string_free(decl, true);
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

static int aot_translate(CPUState *cpu, TCGContext *s, uint32_t key, int max, uint32_t *end, int *icount)
{
    static TranslationBlock tb;
    memset(&tb, 0, sizeof tb);
    uint32_t pc = LIN(key);
    tb.pc = pc; tb.cs_base = (key >> 16) * 16;
    tb.flags = HF_ADDSEG_MASK | HF_MP_MASK | HF_OSFXSR_MASK;
    tb.cflags = CF_NOIRQ;
    tb_set_page_addr0(&tb, pc & ~0xfff); tb_set_page_addr1(&tb, -1);
    aot_start_pc = pc;
    s->gen_tb = &tb;
    if (sigsetjmp(s->jmp_trans, 0)) return -1;
    tcg_func_start(s);
    s->cpu = cpu;
    gen_intermediate_code(cpu, &tb, &max, pc, NULL);
    s->cpu = NULL;
    tcg_optimize(s);
    reachable_code_pass(s);
    liveness_pass_0(s);
    liveness_pass_1(s);
    if (s->nb_indirects > 0 && liveness_pass_2(s)) liveness_pass_1(s);
    *end = pc + tb.size;
    *icount = tb.icount;
    return 0;
}

static uint8_t *aot_reloc;
static unsigned aot_reloc_exits;

static bool aot_dynamic_insn(uint32_t pc, uint32_t end)
{
    if (end < pc || end - pc > 15 || aot_reloc[pc] == 2) return true;
    for (uint32_t at = pc; at < end; at++) {
        if (aot_reloc[at] != 1) continue;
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
        OUT("REP_%02X(%d, %s_base, %d, 0x%x);\n", op & ~1, op & 1 ? (os & 1 ? 4 : 2) : 1, aot_seg[seg < 0 ? R_DS : seg], rep == 0xf3, key & 0xffff);
        aot_jump(b, end - aot_cs * 16);
    } else if (cls == 2 && !has(aot_bad, pc) && (aot_mem[pc] == 0x9d || aot_mem[pc] == 0xfb || aot_mem[pc] == 0xcf || (aot_mem[pc] == 0xcd && !aot_fpemu(pc)))) {
        uint8_t op = aot_mem[pc];
        b->kind = B_REP; end = pc + (op == 0xcd ? 2 : 1);
        uint32_t ip = key & 0xffff, nx = (end - aot_cs * 16) & 0xffff;
        if (op == 0xcf) OUT("NATIVE_IRET();\n");
        else if (op == 0xcd) OUT("NATIVE_INT(0x%x, 0x%x, 0x%x);\n", aot_mem[pc + 1], ip, nx);
        else {
            if (op == 0x9d) OUT("NATIVE_POPF(0x%x);\n", nx); else OUT("NATIVE_STI(0x%x);\n", ip);
            aot_jump(b, nx);
        }
    } else if (cls == 2) {
        int max = 1;
interp:
        b->kind = B_INTERP; g_string_truncate(b->c, 0); g_array_set_size(b->jumps, 0);
        max = 1;
        (void)max;
        if (aot_translate(cpu, s, key, 1, &end, &ic) < 0) end = pc + 1;
        OUT("INTERP(0x%x);\n", key & 0xffff);
    } else {
        int max = 400;
again:
        g_string_truncate(b->c, 0); g_array_set_size(b->jumps, 0);
        if (aot_translate(cpu, s, key, max, &end, &ic) < 0) { max = max / 2; if (max) goto again; goto interp; }
        if (!aot_emit(s, b)) {
            if (aot_fail_insn <= 1) {
                fprintf(stderr, "interp %04x:%04x %s (%02x %02x %02x)\n", aot_cs, key & 0xffff, aot_fail_why, aot_mem[pc], aot_mem[pc + 1], aot_mem[pc + 2]);
                g_hash_table_add(aot_bad, P(pc));
                goto interp;
            }
            max = aot_fail_insn - 1;
            goto again;
        }
    }
    uint32_t dynamic = aot_dynamic_pc(s, b, pc, end);
    if (dynamic) {
        aot_reloc_exits++;
        g_hash_table_add(aot_bad, P(dynamic));
        g_hash_table_add(aot_hole, P(dynamic));
        if (dynamic != pc) aot_add(key, false);
        g_string_free(b->c, true);
        g_array_free(b->jumps, true);
        g_free(b);
        return;
    }
    b->icount = ic;
    b->next = aot_cs << 16 | ((end - aot_cs * 16) & 0xffff);
    g_hash_table_insert(aot_blk, P(key), b);
    for (guint i = 0; i < b->jumps->len; i++) aot_add(g_array_index(b->jumps, uint32_t, i), false);
    if (cls == 2 && b->kind == B_REP) { if (aot_mem[pc] != 0xcf) aot_add(b->next, true); return; }
    if (b->kind == B_INTERP) {
        int n = aot_prefix(pc, &rep, &seg, &os);
        uint8_t op = aot_mem[pc + n];
        if (op != 0xcf && !aot_fpemu(pc + n)) aot_add(b->next, true);
        return;
    }
    /* the last instruction: a call's target is a procedure, and its return address an entry */
    uint32_t q = pc, last = pc;
    if (cls != 1) {
        TCGOp *op;
        QTAILQ_FOREACH(op, &s->ops, link) if (op->opc == INDEX_op_insn_start) last = op->args[0];
        (void)q;
        int n = aot_prefix(last, &rep, &seg, &os);
        uint8_t o = aot_mem[last + n], m = aot_mem[last + n + 1];
        if (o == 0xe8 || o == 0x9a || (o == 0xff && (((m >> 3) & 7) == 2 || ((m >> 3) & 7) == 3))) {
            aot_add(b->next, true);
            for (guint i = 0; i < b->jumps->len; i++) {
                uint32_t k = g_array_index(b->jumps, uint32_t, i);
                g_hash_table_add(aot_proc, P(k)); aot_add(k, true);
            }
            if (o == 0x9a) {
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

int aot_main(CPUState *cpu, const char *mem, const char *list, const char *outdir);
int aot_main(CPUState *cpu, const char *mem, const char *list, const char *outdir)
{
    gchar *data; gsize len;
    TCGContext *s = tcg_ctx;
    if (!g_file_get_contents(mem, &data, &len, NULL)) return 1;
    aot_mem = (const uint8_t *)data;
    aot_blk = g_hash_table_new(NULL, NULL); aot_proc = g_hash_table_new(NULL, NULL); aot_split = g_hash_table_new(NULL, NULL);
    aot_hole = g_hash_table_new(NULL, NULL); aot_bad = g_hash_table_new(NULL, NULL); aot_entry = g_hash_table_new(NULL, NULL); aot_work = g_queue_new();
    aot_stop = aot_stop_hook;
    FILE *f = fopen(list, "r");
    char what[16]; unsigned x, y;
    GArray *seeds = g_array_new(false, false, 4);
    while (fscanf(f, "%15s %x %x", what, &x, &y) == 3) {
        uint32_t k = x << 16 | y;
        if (!strcmp(what, "range")) { aot_lo = x; aot_hi = y; continue; }
        if (!strcmp(what, "fixup")) {
            uint32_t at = LIN(k);
            if (at + 1 >= len) return 1;
            if (!aot_reloc) aot_reloc = g_malloc0(len);
            aot_reloc[at] = 1; aot_reloc[at + 1] = 2;
            continue;
        }
        if (!strcmp(what, "bad")) { g_hash_table_add(aot_bad, P(LIN(k))); g_hash_table_add(aot_hole, P(LIN(k))); continue; }
        if (!strcmp(what, "proc")) g_hash_table_add(aot_proc, P(k));
        g_array_append_val(seeds, k);
    }
    fclose(f);
    for (guint i = 0; i < seeds->len; i++) aot_add(g_array_index(seeds, uint32_t, i), true);
    aot_drain(cpu, s);
    /* second pass: the same blocks, now split at every known leader */
    GArray *keys = aot_keys(aot_blk);
    for (int pass = 0; pass < 2; pass++) {
        keys = aot_keys(aot_blk);
        for (guint i = 0; i < keys->len; i++) {
            uint32_t k = g_array_index(keys, uint32_t, i);
            g_hash_table_add(aot_split, P(LIN(k)));
        }
        g_hash_table_remove_all(aot_blk);
        for (guint i = 0; i < keys->len; i++) aot_add(g_array_index(keys, uint32_t, i), false);
        aot_drain(cpu, s);
    }
    keys = aot_keys(aot_blk);
    /* functions: a block belongs to the procedure before it in its segment */
    GPtrArray *fns = g_ptr_array_new();
    uint32_t pcs = -1; int fn = -1; int in_fn = 0;
    for (guint i = 0; i < keys->len; i++) {
        uint32_t k = g_array_index(keys, uint32_t, i);
        Blk *b = g_hash_table_lookup(aot_blk, P(k));
        if (k >> 16 != pcs || has(aot_proc, k) || in_fn > 400) {
            fn++; in_fn = 0; pcs = k >> 16;
            g_ptr_array_add(fns, g_ptr_array_new());
            b->entry = true;
        }
        b->fn = fn; in_fn++;
        g_ptr_array_add(g_ptr_array_index(fns, fn), b);
        if (has(aot_entry, k)) b->entry = true;
    }
    for (guint i = 0; i < keys->len; i++) {
        Blk *b = g_hash_table_lookup(aot_blk, P(g_array_index(keys, uint32_t, i)));
        for (guint j = 0; j < b->jumps->len; j++) {
            uint32_t k = g_array_index(b->jumps, uint32_t, j);
            Blk *t = g_hash_table_lookup(aot_blk, P(k));
            if (t && (t->fn != b->fn || k <= b->key)) t->entry = true;
        }
    }
    int entries = 0, insns = 0, interp = 0, nf = fns->len, parts = 16;
    g_autofree char *p = g_strdup_printf("%s/aot_tab.inc", outdir);
    FILE *tab = fopen(p, "w");
    for (int i = 0; i < nf; i++) {
        GPtrArray *v = g_ptr_array_index(fns, i);
        int lab = 0;
        uint32_t lo = -1, hi = 0;
        for (guint j = 0; j < v->len; j++) {
            Blk *b = g_ptr_array_index(v, j);
            uint32_t l = LIN(b->key), e = LIN(b->next);
            if (l < lo) lo = l;
            if (e > hi) hi = e;
            insns += b->icount; interp += b->kind == B_INTERP;
            if (b->entry) { b->label = lab++; entries++; fprintf(tab, "E(0x%08x, %d, %d)\n", b->key, i, b->label); }
        }
        fprintf(tab, "F(%d, 0x%x, 0x%x)\n", i, lo, hi);
    }
    fclose(tab);
    FILE *out[16];
    for (int i = 0; i < parts; i++) {
        g_autofree char *q = g_strdup_printf("%s/aot_gen%d.c", outdir, i);
        out[i] = fopen(q, "w"); fprintf(out[i], "#include \"aot_gen.h\"\n");
    }
    for (int i = 0; i < nf; i++) {
        GPtrArray *v = g_ptr_array_index(fns, i);
        FILE *o = out[i % parts];
        fprintf(o, "\nu32 aot_f%d(AotState *s, u32 entry)\n{\n    LOAD();\n    switch (entry) {\n", i);
        for (guint j = 0; j < v->len; j++) {
            Blk *b = g_ptr_array_index(v, j);
            if (b->entry) fprintf(o, "    case %d: goto L%08x;\n", b->label, b->key);
        }
        fprintf(o, "    default: __builtin_unreachable();\n    }\n");
        for (guint j = 0; j < v->len; j++) {
            Blk *b = g_ptr_array_index(v, j);
            fprintf(o, "L%08x: {\n    %s\n", b->key, b->kind == B_INTERP ? "" : "");
            if (b->kind == B_CODE) fprintf(o, "    COUNT(%d);\n", b->icount);
            const char *c = b->c->str, *m;
            while ((m = strstr(c, "@J"))) {
                fwrite(c, 1, m - c, o);
                uint32_t k = strtoul(m + 2, NULL, 16);
                Blk *t = g_hash_table_lookup(aot_blk, P(k));
                if (!t) fprintf(o, "JUMP_OUT(0x%x);", k & 0xffff);
                else if (t->fn != b->fn) fprintf(o, "CHAIN(0x%x, %d, %d);", k & 0xffff, t->fn, t->label);
                else if (t->fn == b->fn && k <= b->key) fprintf(o, "BACK(0x%x, L%08x);", k & 0xffff, k);
                else fprintf(o, "goto L%08x;", k);
                c = m + 11;
            }
            fputs(c, o);
            fprintf(o, "}\n");
        }
        fprintf(o, "STORE();\n}\n");
    }
    for (int i = 0; i < parts; i++) fclose(out[i]);
    g_autofree char *h = g_strdup_printf("%s/aot_cfg.h", outdir);
    f = fopen(h, "w");
    fprintf(f, "#define AOT_RELOC_EXITS %u\n", aot_reloc_exits);
    fputs("#define AOT_SEGMENTED_EXITS 1\n", f);
    fprintf(f, "#define AOT_LO 0x%x\n#define AOT_HI 0x%x\n#define AOT_FUNCS %d\n#define AOT_ENTRIES %d\n", aot_lo, aot_hi, nf, entries);
    for (int i = 0; i < nf; i++) fprintf(f, "u32 aot_f%d(AotState *, u32);\n", i);
    fclose(f);
    g_autofree char *im = g_strdup_printf("%s/aot_image.bin", outdir);
    f = fopen(im, "wb"); fwrite(aot_mem + aot_lo, 1, aot_hi - aot_lo, f); fclose(f);
    printf("functions %d blocks %d instructions %d interpreted blocks %d entries %d\n", nf, (int)keys->len, insns, interp, entries);
    return 0;
}
#undef A
#undef OUT
