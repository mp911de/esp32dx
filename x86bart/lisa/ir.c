#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ir.h"
#include "../cle/publish.h"

#define LIN(k) (((k) >> 16) * 16 + ((k) & 0xffff))

static const char *const kinds[] = { "code", "rep", "interp" };

typedef struct {
    const char *name, *operands;
} Form;

static const Form forms[] = {
    { "insn", "xu" }, { "label", "L" }, { "br", "l" }, { "brcond", "wcvvl" },
    { "mov", "wdv" }, { "setcond", "wcdvv" }, { "movcond", "wcdvvvv" },
    { "add", "wdvv" }, { "sub", "wdvv" }, { "mul", "wdvv" }, { "and", "wdvv" }, { "or", "wdvv" }, { "xor", "wdvv" },
    { "shl", "wdvv" }, { "shr", "wdvv" }, { "sar", "wdvv" }, { "rotl", "wdvv" }, { "rotr", "wdvv" },
    { "andc", "wdvv" }, { "orc", "wdvv" }, { "eqv", "wdvv" },
    { "not", "wdv" }, { "neg", "wdv" }, { "sext8", "wdv" }, { "sext16", "wdv" }, { "zext8", "wdv" },
    { "zext16", "wdv" }, { "sext32", "wdv" }, { "zext32", "wdv" }, { "lo32", "wdv" }, { "hi32", "wdv" },
    { "bswap32", "wdv" }, { "deposit", "wdvvuu" }, { "extract", "wdvuu" }, { "sextract", "wdvuu" },
    { "extract2", "wdvvu" }, { "clz", "wdvv" }, { "ctz", "wdvv" },
    { "getenv", "dfz" }, { "setenv", "fv" }, { "load", "wdvm" }, { "store", "wvvz" },
    { "flags_all", "dvvvv" }, { "flags_c", "dvvvv" }, { "read_eflags", "d" },
    { "div", "sv" }, { "idiv", "sv" }, { "aam", "v" }, { "aad", "v" },
    { "aaa", "" }, { "aas", "" }, { "daa", "" }, { "das", "" },
    { "rcl", "sdvv" }, { "rcr", "sdvv" }, { "lcall16", "vvv" }, { "leave", "" }, { "jump", "k" },
    { "rep", "xngux" }, { "native_iret", "" }, { "native_int", "xxx" }, { "native_popf", "x" },
    { "native_sti", "x" }, { "interp", "x" },
};

static const char *const registers[] = {
    "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "eip", "cc_dst", "cc_src", "cc_src2", "cc_op",
    "es_base", "cs_base", "ss_base", "ds_base", "fs_base", "gs_base", NULL
};
static const char *const fields[] = { "sel0", "sel1", "sel2", "sel3", "sel4", "sel5", "eflags", "df", "ignored", NULL };
static const char *const conditions[] = {
    "never", "always", "eq", "ne", "lt", "ge", "le", "gt", "ltu", "geu", "leu", "gtu", NULL
};
static const char *const widths[] = { "32", "64", NULL };
static const char *const sizes[] = { "8", "16", "32", NULL };
static const char *const loads[] = { "8u", "8s", "16u", "16s", "32u", "32s", NULL };
static const char *const letters[] = { "b", "w", "l", NULL };
static const char *const counts[] = { "1", "2", "4", NULL };
static const char *const segments[] = { "es", "cs", "ss", "ds", "fs", "gs", NULL };

static bool among(const char *s, const char *const *list)
{
    for (; *list; list++) if (!strcmp(s, *list)) return true;
    return false;
}

static bool digits(const char *s, const char *set, size_t max)
{
    size_t n = strlen(s);
    return n && n <= max && strspn(s, set) == n;
}

static bool decimal(const char *s) { return digits(s, "0123456789", 9); }
static bool hex(const char *s, size_t max) { return digits(s, "0123456789abcdef", max); }

static bool temporary(const char *s)
{
    return (s[0] == 't' || s[0] == 'q') && decimal(s + 1) && atoi(s + 1) < IR_MAX_TEMPS;
}

static bool destination(const char *s)
{
    return s[0] == '%' ? among(s + 1, registers) : temporary(s);
}

static bool value(const char *s)
{
    if (s[0] != '$') return destination(s);
    return s[1] == '$' ? hex(s + 2, 16) : hex(s + 1, 8);
}

static bool fail(char *error, size_t size, const char *what, const char *detail)
{
    snprintf(error, size, "%s%s%s", what, detail ? ": " : "", detail ? detail : "");
    return false;
}

static const Form *form(const char *name)
{
    for (size_t i = 0; i < sizeof forms / sizeof *forms; i++) if (!strcmp(name, forms[i].name)) return &forms[i];
    return NULL;
}

static bool marked_operand(const char *op, int at, const char *s)
{
    char plain[16];
    size_t n = strlen(s);
    if (n < 2 || n > sizeof plain) return false;
    char mark = s[n - 1];
    memcpy(plain, s, n - 1);
    plain[n - 1] = 0;
    if (!strcmp(op, "jump")) return mark == '!' && strlen(plain) == 8 && hex(plain, 8);
    if (plain[0] != '$' || !hex(plain + 1, 8)) return false;
    unsigned long v = strtoul(plain + 1, NULL, 16);
    if (mark == '!') return v <= 0xffff && at >= 0;
    return mark == '^' && v <= 0xffff0 && !(v & 15);
}

static bool operand(char type, const char *s, const bool *defined, const bool *labels)
{
    switch (type) {
    case 'x': return hex(s, 8);
    case 'k': return strlen(s) == 8 && hex(s, 8);
    case 'u': return decimal(s);
    case 'L': return decimal(s);
    case 'l': return decimal(s) && atoi(s) < 65536 && labels[atoi(s)];
    case 'w': return among(s, widths);
    case 'c': return among(s, conditions);
    case 'd': return destination(s);
    case 'v': return value(s) && (!temporary(s) || defined[atoi(s + 1)]);
    case 'f': return among(s, fields);
    case 'z': return among(s, sizes);
    case 'm': return among(s, loads);
    case 's': return among(s, letters);
    case 'n': return among(s, counts);
    case 'g': return among(s, segments);
    }
    return false;
}

static bool bit_field(const IrOp *o)
{
    bool two = !strcmp(o->v[0], "extract2");
    if (!two && strcmp(o->v[0], "deposit") && strcmp(o->v[0], "extract") && strcmp(o->v[0], "sextract")) return true;
    int width = atoi(o->v[1]);
    if (two) return width == 32 && atoi(o->v[o->n - 1]) <= width;
    int pos = atoi(o->v[o->n - 2]), len = atoi(o->v[o->n - 1]);
    return len >= 1 && pos <= width - len;
}

static bool validate_block(const IrBlock *b, bool marked, char *error, size_t size)
{
    static bool labels[65536];
    bool defined[IR_MAX_TEMPS] = { false };
    memset(labels, 0, sizeof labels);
    for (int i = 0; i < b->nop; i++) {
        const IrOp *o = &b->op[i];
        if (strcmp(o->v[0], "label")) continue;
        if (o->n != 2 || !decimal(o->v[1]) || atoi(o->v[1]) >= 65536 || labels[atoi(o->v[1])])
            return fail(error, size, "bad or repeated label", o->n > 1 ? o->v[1] : NULL);
        labels[atoi(o->v[1])] = true;
    }
    for (int i = 0; i < b->nop; i++) {
        const IrOp *o = &b->op[i];
        const Form *f = form(o->v[0]);
        if (!f) return fail(error, size, "unknown op", o->v[0]);
        int want = (int)strlen(f->operands), have = o->n - 1;
        if (!strcmp(f->name, "load") && have == want + 1 && !strcmp(o->v[o->n - 1], "rmw")) have--;
        if (have != want) return fail(error, size, "wrong operand count", f->name);
        for (int j = 0; j < want; j++)
            if (!operand(f->operands[j], o->v[j + 1], defined, labels) &&
                !(marked && (f->operands[j] == 'v' || f->operands[j] == 'k') && marked_operand(f->name, j, o->v[j + 1]))) {
                snprintf(error, size, "bad operand of %s: %s", f->name, o->v[j + 1]);
                return false;
            }
        if (!bit_field(o)) return fail(error, size, "bad bit field", f->name);
        for (int j = 0; j < want; j++)
            if (f->operands[j] == 'd' && temporary(o->v[j + 1])) defined[atoi(o->v[j + 1] + 1)] = true;
    }
    return true;
}

bool ir_validate(const Ir *ir, char *error, size_t size)
{
    if (ir->lo >= ir->hi) return fail(error, size, "empty range", NULL);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        char where[96], detail[160];
        snprintf(where, sizeof where, "block %08x", b->key);
        if (i && ir->block[i - 1].key >= b->key) return fail(error, size, where, "out of order or repeated");
        if (LIN(b->key) < ir->lo || LIN(b->key) >= ir->hi) return fail(error, size, where, "outside the range");
        if (!validate_block(b, ir->marked, detail, sizeof detail)) return fail(error, size, where, detail);
    }
    return true;
}

static char *read_text(const char *path, char *error, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fail(error, size, "cannot read", strerror(errno)); return NULL; }
    char *text = NULL;
    size_t length = 0, room = 0, got;
    do {
        if (length + 65536 + 1 > room) text = realloc(text, room = (length + 65536) * 2);
        if (!text) abort();
        got = fread(text + length, 1, 65536, f);
        length += got;
    } while (got);
    bool broken = ferror(f);
    fclose(f);
    text[length] = 0;
    if (broken || !length || text[length - 1] != '\n' || strlen(text) != length) {
        fail(error, size, "truncated or not text", NULL);
        free(text);
        return NULL;
    }
    return text;
}

static char *next_line(char **at)
{
    char *line = *at, *end = strchr(line, '\n');
    if (!end) return NULL;
    *end = 0;
    *at = end + 1;
    return line;
}

static bool split(char *line, IrOp *op)
{
    op->n = 0;
    for (;;) {
        if (op->n == IR_MAX_TOKENS || !*line || *line == ' ') return false;
        op->v[op->n++] = line;
        line = strchr(line, ' ');
        if (!line) return true;
        *line++ = 0;
    }
}

bool ir_add_op(IrBlock *b, char *line)
{
    if (b->nop == b->room) b->op = realloc(b->op, (b->room = b->room ? b->room * 2 : 16) * sizeof *b->op);
    if (!b->op) abort();
    return split(line, &b->op[b->nop++]);
}

static bool parse(Ir *ir, char *at, char *error, size_t size)
{
    char *line = next_line(&at), expect[128];
    ir->marked = line && !strcmp(line, IR_MARKED_HEADER);
    if (!line || (!ir->marked && strcmp(line, IR_HEADER)))
        return fail(error, size, "not " IR_HEADER " or " IR_MARKED_HEADER, NULL);
    line = next_line(&at);
    if (ir->marked) {
        if (!line || sscanf(line, "base %x", &ir->base) != 1 || ir->base > 0xffff) return fail(error, size, "bad base line", line);
        snprintf(expect, sizeof expect, "base %x", ir->base);
        if (strcmp(line, expect)) return fail(error, size, "bad base line", line);
        line = next_line(&at);
    }
    if (!line || sscanf(line, "range %x %x", &ir->lo, &ir->hi) != 2) return fail(error, size, "bad range line", line);
    snprintf(expect, sizeof expect, "range %x %x", ir->lo, ir->hi);
    if (strcmp(line, expect)) return fail(error, size, "bad range line", line);
    line = next_line(&at);
    if (!line || sscanf(line, "reloc_exits %u", &ir->reloc_exits) != 1) return fail(error, size, "bad reloc_exits line", line);
    snprintf(expect, sizeof expect, "reloc_exits %u", ir->reloc_exits);
    if (strcmp(line, expect)) return fail(error, size, "bad reloc_exits line", line);
    int room = 0;
    while ((line = next_line(&at)) && !strncmp(line, "block ", 6)) {
        unsigned key, next, icount, proc, seed;
        char kind[8];
        if (sscanf(line, "block %x %7s %x %u %u %u", &key, kind, &next, &icount, &proc, &seed) != 6 || proc > 1 || seed > 1)
            return fail(error, size, "bad block line", line);
        snprintf(expect, sizeof expect, "block %08x %s %08x %u %u %u", key, kind, next, icount, proc, seed);
        int k = 0;
        while (k < 3 && strcmp(kind, kinds[k])) k++;
        if (k == 3 || strcmp(line, expect)) return fail(error, size, "bad block line", line);
        if (ir->nblock == room) ir->block = realloc(ir->block, (room = room ? room * 2 : 1024) * sizeof *ir->block);
        if (!ir->block) abort();
        IrBlock *b = &ir->block[ir->nblock++];
        *b = (IrBlock){ .key = key, .next = next, .kind = (IrKind)k, .icount = icount, .proc = proc, .seed = seed };
        for (;;) {
            line = next_line(&at);
            if (!line) return fail(error, size, "truncated block", NULL);
            if (!strcmp(line, "end")) break;
            if (strncmp(line, "  ", 2)) return fail(error, size, "bad line", line);
            if (!ir_add_op(b, line + 2)) return fail(error, size, "bad spacing or too many operands", NULL);
        }
    }
    if (!line) return fail(error, size, "truncated, no blocks line", NULL);
    snprintf(expect, sizeof expect, "blocks %d", ir->nblock);
    if (strcmp(line, expect)) return fail(error, size, "bad blocks line", line);
    if (*at) return fail(error, size, "text after the blocks line", NULL);
    return true;
}

Ir *ir_read(const char *path, char *error, size_t size)
{
    char *text = read_text(path, error, size);
    if (!text) return NULL;
    Ir *ir = calloc(1, sizeof *ir);
    if (!ir) abort();
    ir->text = text;
    if (parse(ir, text, error, size) && ir_validate(ir, error, size)) return ir;
    ir_free(ir);
    return NULL;
}

bool ir_write(const Ir *ir, const char *path, char *error, size_t size)
{
    Publish p;
    if (!publish_open(&p, path)) return fail(error, size, "cannot write", strerror(errno));
    FILE *f = p.file;
    if (ir->marked) fprintf(f, IR_MARKED_HEADER "\nbase %x\n", ir->base);
    else fputs(IR_HEADER "\n", f);
    fprintf(f, "range %x %x\nreloc_exits %u\n", ir->lo, ir->hi, ir->reloc_exits);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        fprintf(f, "block %08x %s %08x %u %d %d\n", b->key, kinds[b->kind], b->next, b->icount, b->proc, b->seed);
        for (int j = 0; j < b->nop; j++) {
            fputc(' ', f);
            for (int k = 0; k < b->op[j].n; k++) { fputc(' ', f); fputs(b->op[j].v[k], f); }
            fputc('\n', f);
        }
        fputs("end\n", f);
    }
    fprintf(f, "blocks %d\n", ir->nblock);
    if (!publish_close(&p, true)) return fail(error, size, "cannot write", path);
    return true;
}

static uint32_t moved(uint32_t key, unsigned delta)
{
    return (((key >> 16) + delta) & 0xffff) << 16 | (key & 0xffff);
}

static char *own(Ir *ir, const char *format, uint32_t value)
{
    char text[16];
    snprintf(text, sizeof text, format, value);
    if (ir->nown == ir->own_room) ir->own = realloc(ir->own, (ir->own_room = ir->own_room ? ir->own_room * 2 : 256) * sizeof *ir->own);
    char *copy = malloc(strlen(text) + 1);
    if (!ir->own || !copy) abort();
    ir->own[ir->nown++] = strcpy(copy, text);
    return copy;
}

bool ir_fill(Ir *ir, unsigned base, char *error, size_t size)
{
    if (!ir->marked) return fail(error, size, "the IR has no load-address marks", NULL);
    unsigned delta = (base - ir->base) & 0xffff;
    int64_t shift = ((int64_t)base - ir->base) * 16;
    if ((int64_t)ir->lo + shift < 0) return fail(error, size, "the program does not fit at that segment", NULL);
    ir->lo = (uint32_t)(ir->lo + shift);
    ir->hi = (uint32_t)(ir->hi + shift);
    for (int i = 0; i < ir->nblock; i++) {
        IrBlock *b = &ir->block[i];
        b->key = moved(b->key, delta);
        b->next = moved(b->next, delta);
        for (int j = 0; j < b->nop; j++)
            for (int k = 1; k < b->op[j].n; k++) {
                char *s = b->op[j].v[k], mark = s[strlen(s) - 1];
                if (mark != '!' && mark != '^') continue;
                uint32_t v = (uint32_t)strtoul(s + (s[0] == '$'), NULL, 16);
                if (s[0] != '$') b->op[j].v[k] = own(ir, "%08x", moved(v, delta));
                else if (mark == '!') b->op[j].v[k] = own(ir, "$%x", (v + delta) & 0xffff);
                else b->op[j].v[k] = own(ir, "$%x", (((v >> 4) + delta) & 0xffff) << 4);
            }
    }
    ir->marked = false;
    ir->base = 0;
    return ir_validate(ir, error, size);
}

void ir_free(Ir *ir)
{
    if (!ir) return;
    for (int i = 0; i < ir->nown; i++) free(ir->own[i]);
    free(ir->own);
    for (int i = 0; i < ir->nblock; i++) free(ir->block[i].op);
    free(ir->block);
    free(ir->text);
    free(ir);
}
