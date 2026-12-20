#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include "ir.h"
#include "qgen.h"

#define LIN(k) (((k) >> 16) * 16 + ((k) & 0xffff))

typedef struct {
    const IrBlock *ir;
    uint32_t key;
    int entry, fn, label;
} Blk;

static Blk *blk; static int nblk;
static char tmark[IR_MAX_TEMPS]; static char ttype[IR_MAX_TEMPS];
static bool relocatable;

static Blk *find(uint32_t k)
{
    int a = 0, b = nblk - 1;
    while (a <= b) { int m = (a + b) / 2; if (blk[m].key == k) return &blk[m]; if (blk[m].key < k) a = m + 1; else b = m - 1; }
    return NULL;
}

static const char *arg(const char *s)
{
    static char b[16][64]; static int k;
    char *r = b[k++ & 15];
    if (s[0] == '%') return s + 1;
    if (s[0] == 't' || s[0] == 'q') { int i = atoi(s + 1); tmark[i] = 1; ttype[i] = s[0]; sprintf(r, "t%d", i); return r; }
    if (s[0] == '$' && s[1] == '$') { sprintf(r, "0x%sull", s + 2); return r; }
    if (s[0] == '$') {
        size_t n = strlen(s) - 1;
        unsigned v = (unsigned)strtoul(s + 1, NULL, 16);
        if (s[n] == '!') sprintf(r, "((u16)(0x%xu + RS))", v);
        else if (s[n] == '^') sprintf(r, "((u32)(u16)(0x%xu + RS) * 16u)", v >> 4);
        else sprintf(r, "0x%su", s + 1);
        return r;
    }
    abort();
}

static const char *cond(const char *c, int w, const char *a, const char *b)
{
    static char r[4][120]; static int k;
    char *o = r[k++ & 3];
    const char *st = w == 64 ? "s64" : "s32";
    static const char *const u[][2] = { {"eq","=="},{"ne","!="},{"ltu","<"},{"geu",">="},{"leu","<="},{"gtu",">"} };
    static const char *const sg[][2] = { {"lt","<"},{"ge",">="},{"le","<="},{"gt",">"} };
    if (!strcmp(c, "never")) return "0";
    if (!strcmp(c, "always")) return "1";
    for (int i = 0; i < 6; i++) if (!strcmp(c, u[i][0])) { snprintf(o, 120, "%s %s %s", a, u[i][1], b); return o; }
    for (int i = 0; i < 4; i++) if (!strcmp(c, sg[i][0])) { snprintf(o, 120, "(%s)%s %s (%s)%s", st, a, sg[i][1], st, b); return o; }
    return "0";
}

static const char *env(const char *n)
{
    static char r[24];
    if (!strncmp(n, "sel", 3)) { sprintf(r, "s->sel[%d]", atoi(n + 3)); return r; }
    sprintf(r, "s->%s", n); return r;
}

static void jumpto(FILE *o, Blk *b, uint32_t k, bool moves)
{
    Blk *t = relocatable && !moves ? NULL : find(k);
    if (!t) fprintf(o, "JUMP_OUT(0x%x);", k & 0xffff);
    else if (t->fn != b->fn) fprintf(o, "CHAIN(0x%x, %d, %d);", k & 0xffff, t->fn, t->label);
    else if (k <= b->key) fprintf(o, "BACK(0x%x, L%08x);", k & 0xffff, k);
    else fprintf(o, "goto L%08x;", k);
}

#define O(...) fprintf(o, "    " __VA_ARGS__)
static void op(FILE *o, Blk *b, char *const *v, int n)
{
    const char *m = v[0];
    int w = n > 1 ? atoi(v[1]) : 32;
    const char *T = w == 64 ? "u64" : "u32", *S = w == 64 ? "s64" : "s32";
    int bits = w;
    static const char *const bin[][2] = { {"add","+"},{"sub","-"},{"mul","*"},{"and","&"},{"or","|"},{"xor","^"} };
    for (int i = 0; i < 6; i++) if (!strcmp(m, bin[i][0])) { O("%s = %s %s %s;\n", arg(v[2]), arg(v[3]), bin[i][1], arg(v[4])); return; }
    if (!strcmp(m, "insn")) O("FIP(0x%s, %s);\n", v[1], v[2]);
    else if (!strcmp(m, "label")) O("X%08x_%s: ;\n", b->key, v[1]);
    else if (!strcmp(m, "br")) O("goto X%08x_%s;\n", b->key, v[1]);
    else if (!strcmp(m, "brcond")) { const char *x = arg(v[3]), *y = arg(v[4]); O("if (%s) goto X%08x_%s;\n", cond(v[2], w, x, y), b->key, v[5]); }
    else if (!strcmp(m, "mov")) O("%s = %s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "setcond")) { const char *d = arg(v[3]), *x = arg(v[4]), *y = arg(v[5]); O("%s = %s;\n", d, cond(v[2], w, x, y)); }
    else if (!strcmp(m, "movcond")) { const char *d = arg(v[3]), *x = arg(v[4]), *y = arg(v[5]); O("%s = (%s) ? %s : %s;\n", d, cond(v[2], w, x, y), arg(v[6]), arg(v[7])); }
    else if (!strcmp(m, "shl")) O("%s = %s << (%s & %d);\n", arg(v[2]), arg(v[3]), arg(v[4]), bits - 1);
    else if (!strcmp(m, "shr")) O("%s = %s >> (%s & %d);\n", arg(v[2]), arg(v[3]), arg(v[4]), bits - 1);
    else if (!strcmp(m, "sar")) O("%s = (%s)((%s)%s >> (%s & %d));\n", arg(v[2]), T, S, arg(v[3]), arg(v[4]), bits - 1);
    else if (!strcmp(m, "rotl")) O("%s = rol32(%s, %s);\n", arg(v[2]), arg(v[3]), arg(v[4]));
    else if (!strcmp(m, "rotr")) O("%s = ror32(%s, %s);\n", arg(v[2]), arg(v[3]), arg(v[4]));
    else if (!strcmp(m, "not")) O("%s = ~%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "neg")) O("%s = -%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "andc")) O("%s = %s & ~%s;\n", arg(v[2]), arg(v[3]), arg(v[4]));
    else if (!strcmp(m, "orc")) O("%s = %s | ~%s;\n", arg(v[2]), arg(v[3]), arg(v[4]));
    else if (!strcmp(m, "eqv")) O("%s = ~(%s ^ %s);\n", arg(v[2]), arg(v[3]), arg(v[4]));
    else if (!strcmp(m, "sext8")) O("%s = (%s)(%s)(s8)%s;\n", arg(v[2]), T, S, arg(v[3]));
    else if (!strcmp(m, "sext16")) O("%s = (%s)(%s)(s16)%s;\n", arg(v[2]), T, S, arg(v[3]));
    else if (!strcmp(m, "sext32")) O("%s = (u64)(s64)(s32)%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "zext8")) O("%s = (u8)%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "zext16")) O("%s = (u16)%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "zext32") || !strcmp(m, "lo32")) O("%s = (u32)%s;\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "hi32")) O("%s = (u32)(%s >> 32);\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "bswap32")) O("%s = __builtin_bswap32(%s);\n", arg(v[2]), arg(v[3]));
    else if (!strcmp(m, "deposit")) {
        int pos = atoi(v[5]), len = atoi(v[6]);
        uint64_t mk = (len == 64 ? ~0ull : (1ull << len) - 1) << pos;
        O("%s = (%s & ~(%s)0x%" PRIx64 "ull) | (((%s)%s << %d) & (%s)0x%" PRIx64 "ull);\n", arg(v[2]), arg(v[3]), T, mk, T, arg(v[4]), pos, T, mk);
    }
    else if (!strcmp(m, "extract")) O("%s = (%s >> %d) & (%s)0x%" PRIx64 "ull;\n", arg(v[2]), arg(v[3]), atoi(v[4]), T, atoi(v[5]) == 64 ? ~0ull : (1ull << atoi(v[5])) - 1);
    else if (!strcmp(m, "sextract")) O("%s = (%s)((%s)((%s)%s << %d) >> %d);\n", arg(v[2]), T, S, T, arg(v[3]), bits - atoi(v[4]) - atoi(v[5]), bits - atoi(v[5]));
    else if (!strcmp(m, "extract2")) O("%s = (u32)((((u64)%s << 32) | %s) >> %d);\n", arg(v[2]), arg(v[4]), arg(v[3]), atoi(v[5]));
    else if (!strcmp(m, "clz")) { const char *d = arg(v[2]), *x = arg(v[3]); O("%s = %s ? (u32)__builtin_clz(%s) : %s;\n", d, x, x, arg(v[4])); }
    else if (!strcmp(m, "ctz")) { const char *d = arg(v[2]), *x = arg(v[3]); O("%s = %s ? (u32)__builtin_ctz(%s) : %s;\n", d, x, x, arg(v[4])); }
    else if (!strcmp(m, "getenv")) O("%s = %s%s;\n", arg(v[1]), atoi(v[3]) == 16 ? "(u16)" : "", env(v[2]));
    else if (!strcmp(m, "setenv")) O("%s = %s;\n", env(v[1]), arg(v[2]));
    else if (!strcmp(m, "load")) {
        int sz = atoi(v[4]); const char *rw = n > 5 && !strcmp(v[5], "rmw") ? "W" : "";
        if (strchr(v[4], 's')) O("%s = (%s)(%s)(s%d)LD%s%d(%s);\n", arg(v[2]), T, S, sz, rw, sz, arg(v[3]));
        else O("%s = LD%s%d(%s);\n", arg(v[2]), rw, sz, arg(v[3]));
    }
    else if (!strcmp(m, "store")) O("ST%d(%s, %s);\n", atoi(v[4]), arg(v[3]), arg(v[2]));
    else if (!strcmp(m, "flags_all")) O("%s = cc_all(%s, %s, %s, %s);\n", arg(v[1]), arg(v[2]), arg(v[3]), arg(v[4]), arg(v[5]));
    else if (!strcmp(m, "flags_c")) O("%s = cc_c(%s, %s, %s, %s);\n", arg(v[1]), arg(v[2]), arg(v[3]), arg(v[4]), arg(v[5]));
    else if (!strcmp(m, "read_eflags")) O("%s = cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | (s->eflags & ~0x30000u);\n", arg(v[1]));
    else if (!strcmp(m, "div") || !strcmp(m, "idiv")) {
        const char *sg = m[0] == 'i' ? "i" : ""; char sz = v[1][0];
        O("if (rt_%sdiv%c_bad(eax, edx, %s)) INTERP(0x%x);\n", sg, sz, arg(v[2]), b->key & 0xffff);
        O("{ u64 r = rt_%sdiv%c(eax, edx, %s); eax = (u32)r; edx = (u32)(r >> 32); }\n", sg, sz, arg(v[2]));
    }
    else if (!strcmp(m, "aam") || !strcmp(m, "aad")) O("eax = rt_%s(eax, %s); cc_dst = eax & 0xff;\n", m, arg(v[1]));
    else if (!strcmp(m, "aaa") || !strcmp(m, "aas") || !strcmp(m, "daa") || !strcmp(m, "das"))
        O("{ u64 r = rt_%s(eax, cc_all(cc_dst, cc_src, cc_src2, cc_op)); eax = (u32)r; cc_src = (u32)(r >> 32); }\n", m);
    else if (!strcmp(m, "rcl") || !strcmp(m, "rcr")) O("{ u64 r = rt_%s%s(%s, %s, cc_src); %s = (u32)r; cc_src = (u32)(r >> 32); }\n", m, v[1], arg(v[3]), arg(v[4]), arg(v[2]));
    else if (!strcmp(m, "lcall16")) {
        O("{ u32 ns = %s, no = %s, sp = esp;\n", arg(v[1]), arg(v[2]));
        O("  sp -= 2; ST16(ss_base + (sp & 0xffff), s->sel[1]); sp -= 2; ST16(ss_base + (sp & 0xffff), %s);\n", arg(v[3]));
        O("  esp = (esp & ~0xffffu) | (sp & 0xffff); eip = no; s->sel[1] = ns & 0xffff; cs_base = (ns & 0xffff) << 4; }\n");
    }
    else if (!strcmp(m, "leave")) O("LEAVE();\n");
    else if (!strcmp(m, "jump")) { fprintf(o, "    "); jumpto(o, b, strtoul(v[1], NULL, 16), v[1][strlen(v[1]) - 1] == '!'); fprintf(o, "\n"); }
    else if (!strcmp(m, "rep")) O("REP_%02X(%s, %s_base, %s, 0x%s);\n", (unsigned)strtoul(v[1], NULL, 16), v[2], v[3], v[4], v[5]);
    else if (!strcmp(m, "native_iret")) O("NATIVE_IRET();\n");
    else if (!strcmp(m, "native_int")) O("NATIVE_INT(0x%s, 0x%s, 0x%s);\n", v[1], v[2], v[3]);
    else if (!strcmp(m, "native_popf")) O("NATIVE_POPF(0x%s);\n", v[1]);
    else if (!strcmp(m, "native_sti")) O("NATIVE_STI(0x%s);\n", v[1]);
    else if (!strcmp(m, "interp")) O("INTERP(0x%s);\n", v[1]);
    else abort();
}

static void body(FILE *o, Blk *b)
{
    char *buf = NULL; size_t cap = 0;
    FILE *ops = open_memstream(&buf, &cap);
    memset(tmark, 0, sizeof tmark);
    for (int i = 0; i < b->ir->nop; i++) op(ops, b, b->ir->op[i].v, b->ir->op[i].n);
    fclose(ops);
    if (b->ir->kind == IR_CODE)
        for (int i = 0; i < IR_MAX_TEMPS; i++) if (tmark[i]) fprintf(o, "    %s t%d;\n", ttype[i] == 'q' ? "u64" : "u32", i);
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

int qgen_layout(const Ir *ir, int *fn, uint8_t *entry, int *first)
{
    int nf = 0, in_fn = 0; uint32_t pcs = ~0u;
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *c = &ir->block[i];
        entry[i] = c->seed != 0;
        if (c->key >> 16 != pcs || c->proc || in_fn > 400) { first[nf++] = i; in_fn = 0; pcs = c->key >> 16; entry[i] = 1; }
        fn[i] = nf - 1; in_fn++;
    }
    first[nf] = ir->nblock;
    for (int i = 0; i < ir->nblock; i++)
        for (int j = 0; j < ir->block[i].nop; j++) {
            const IrOp *o = &ir->block[i].op[j];
            if (strcmp(o->v[0], "jump")) continue;
            int t = position(ir, strtoul(o->v[1], NULL, 16));
            if (t >= 0 && (fn[t] != fn[i] || ir->block[t].key <= ir->block[i].key)) entry[t] = 1;
        }
    return nf;
}

int qgen_emit(const char *path, const char *outdir, long base)
{
    char error[512];
    Ir *ir = ir_read(path, error, sizeof error);
    if (!ir || (base >= 0 && !ir_fill(ir, (unsigned)base, error, sizeof error))) {
        fprintf(stderr, "%s: %s\n", path, error);
        ir_free(ir);
        return 1;
    }
    nblk = ir->nblock;
    relocatable = ir->marked;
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
        ir_free(ir);
        return 1;
    }
    for (int i = 0; i < nblk; i++) { blk[i].fn = fn[i]; blk[i].entry = entry[i]; }
    free(fn);
    free(entry);
    int entries = 0, insns = 0, interp = 0;
    FILE *tab = out_open(outdir, "aot_tab.inc");
    for (int i = 0; i < nf; i++) {
        int lab = 0; uint32_t l0 = ~0u, h0 = 0;
        for (int j = first[i]; j < first[i + 1]; j++) {
            Blk *c = &blk[j];
            uint32_t l = LIN(c->key), e = LIN(c->ir->next);
            if (l < l0) l0 = l;
            if (e > h0) h0 = e;
            insns += c->ir->icount; interp += c->ir->kind == IR_INTERP;
            if (c->entry) { c->label = lab++; entries++; fprintf(tab, "E(0x%08x, %d, %d)\n", c->key, i, c->label); }
        }
        fprintf(tab, "F(%d, 0x%x, 0x%x)\n", i, l0, h0);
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
            if (c->ir->kind == IR_CODE) fprintf(o, "    COUNT(%d);\n", c->ir->icount);
            body(o, c);
            fprintf(o, "}\n");
        }
        fprintf(o, "STORE();\n}\n");
    }
    for (int i = 0; i < 16; i++) out_close(out[i], outdir);
    FILE *f = out_open(outdir, "aot_cfg.h");
    fprintf(f, "#define AOT_RELOC_EXITS %u\n", ir->reloc_exits);
    fputs("#define AOT_SEGMENTED_EXITS 1\n", f);
    fprintf(f, "#define AOT_LO 0x%x\n#define AOT_HI 0x%x\n#define AOT_FUNCS %d\n#define AOT_ENTRIES %d\n", ir->lo, ir->hi, nf, entries);
    for (int i = 0; i < nf; i++) fprintf(f, "u32 aot_f%d(AotState *, u32);\n", i);
    out_close(f, outdir);
    printf("functions %d blocks %d instructions %d interpreted blocks %d entries %d\n", nf, nblk, insns, interp, entries);
    free(first);
    free(blk);
    ir_free(ir);
    return 0;
}
