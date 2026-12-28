#include <stdlib.h>
#include <string.h>
#include "build.h"
#include "file.h"
#include "qgen.h"
#define BART_FIRMWARE FRINC_FIRMWARE
#include "../modules/envelope.h"

enum { SIGNATURE = 32, KEY = 16, FUNCTIONS = 1024, RANGES = 2048, SLOT_SIZE = 0x300000,
       MODULE_HEADER = 256, MODULE_HINT = 128, MODULE_LENGTH = 60, MODULE_KERNEL = 1, ENVELOPE_MODULE = 1,
       STARTUP_WINDOW = 128, COPY_LENGTH = 7 };

typedef struct {
    uint32_t pos;
    uint16_t count;
    uint8_t key[KEY];
    uint16_t segment[52], mode;
} ModuleHint;
_Static_assert(sizeof(ModuleHint) == 128, "module header");

static const char *find_copied_size(const struct cle_file *c, uint32_t *copied)
{
    char error[CLE_ERROR];
    uint16_t origin, entry;
    const uint8_t *data = c->image;
    if (c->nfixup || c->nentry != 1 || cle_kernel(data, c->size, &origin, &entry, error) || origin != c->origin ||
        cle_u32(c->entry) != entry)
        return "expected the MS-DOS 6.22 kernel";
    if (c->size < 11 || data[9] != 0x06 || data[10] != 0x16) return "expected the MS-DOS 6.22 kernel header";
    uint32_t end = (uint32_t)entry - origin, rest = c->size - end;
    const uint8_t *startup = data + end, *copy = NULL;
    for (uint32_t i = 0; !copy && i + COPY_LENGTH <= rest && i + COPY_LENGTH <= STARTUP_WINDOW; i++)
        if (!memcmp(startup + i, "\x33\xff\xb9", 3) && !memcmp(startup + i + 5, "\xf3\xa4", 2)) copy = startup + i + 3;
    const uint8_t length[] = { 0x81, 0xe9, data[3], data[4] };
    if (!copy || !memmem(startup, rest, length, sizeof length)) return "unsupported kernel initialization";
    *copied = copy[0] | (uint32_t)copy[1] << 8;
    return *copied + SIGNATURE > end ? "the signature lies outside the resident part of the kernel" : NULL;
}

static bool find_signature_hint(const struct cle_file *c, const Ir *ir, uint32_t copied, ModuleHint *found)
{
    for (uint32_t at = copied; at <= copied + SIGNATURE - KEY; at++) {
        bool seen[256] = { 0 };
        int values = 0;
        for (int i = 0; i < KEY; i++) values += !seen[c->image[at + i]], seen[c->image[at + i]] = true;
        if (values <= 5) continue;
        *found = (ModuleHint){ .pos = ir->lo + at, .count = 1, .segment = { (uint16_t)ir->base }, .mode = MODULE_KERNEL };
        memcpy(found->key, c->image + at, KEY);
        return true;
    }
    return false;
}

static bool starts_interrupt_shadow(const IrBlock *b)
{
    for (int i = 0; i < b->nop; i++)
        if (b->op[i].code == IR_OP_NATIVE_STI || (b->op[i].code == IR_OP_SETENV && b->op[i].args[0].value == IR_SEL2)) return true;
    return false;
}

static bool shadow_kept(const Ir *ir, const int *function, int i)
{
    const IrBlock *b = &ir->block[i];
    const IrOp *last = &b->op[b->nop - 1];
    if (last->code != IR_OP_JUMP || (ir->addressing == IR_MARKED && last->args[0].kind != IR_ARG_MOVING_KEY)) return false;
    for (int next = i + 1; next < ir->nblock && function[next] == function[i]; next++)
        if (ir->block[next].key == last->args[0].value) return true;
    return false;
}

static const char *check_blocks(const Ir *ir)
{
    int *function = calloc(ir->nblock + 1, sizeof *function), *first = calloc(ir->nblock + 1, sizeof *first);
    uint8_t *entry = calloc(ir->nblock + 1, 1);
    const char *why = NULL;
    qgen_layout(ir, function, entry, first);
    for (int i = 0; !why && i < ir->nblock; i++) {
        if (!entry[i]) why = "a block has no entry in the entry table";
        else if (starts_interrupt_shadow(&ir->block[i]) && !shadow_kept(ir, function, i)) why = "an interrupt shadow leaves its function";
    }
    free(function);
    free(first);
    free(entry);
    return why;
}

static bool append_config(const CodeTable *t)
{
    FILE *f = work_open("aot_cfg.h", "a");
    if (!f) return false;
    fprintf(f, "#undef AOT_FUNCS\n#define AOT_FUNCS %u\nu32 aot_f%u(AotState *, u32);\n#define AOT_RANGES %u\n",
            (unsigned)t->nfunction + 1, (unsigned)t->nfunction, (unsigned)t->nrange + 1);
    return work_close(f);
}

static bool write_code_file(const CodeTable *t)
{
    FILE *f = work_open("aot_kernel.c", "w");
    if (!f) return false;
    fputs("#include \"aot_gen.h\"\n#include \"kernel-code.h\"\n", f);
    for (int i = 0; i < UNITS; i++) fprintf(f, "#include \"aot_gen%d.c\"\n", i);
    fprintf(f, "u32 aot_f%u(AotState *s, u32 entry) { return AOT_INTERP; }\n", (unsigned)t->nfunction);
    return work_close(f);
}

static bool write_tables_file(const struct cle_file *c, const Ir *ir, const CodeTable *t, const BartfileSlot *slot, uint32_t nslot,
                              uint32_t copied)
{
    FILE *f = work_open("aot_tab.c", "w");
    if (!f) return false;
    fputs("#include \"aot_gen.h\"\nconst AotEntry aot_hash[]={", f);
    for (uint32_t i = 0; i < nslot; i++) fprintf(f, "{%uu,%u,%u},", (unsigned)slot[i].key, slot[i].function, slot[i].label);
    fputs("};\nAotFn *const aot_fn[]={", f);
    for (uint32_t i = 0; i <= t->nfunction; i++) fprintf(f, "aot_f%u,", (unsigned)i);
    fputs("};\nconst AotRange aot_range[]={", f);
    for (int more = 0; more < 2; more++) {
        uint32_t extra = t->nfunction + 1;
        for (uint32_t i = 0; i < t->nrange; i++) {
            bool first = !i || t->range[i - 1].function != t->range[i].function;
            bool next = i + 1 < t->nrange && t->range[i + 1].function == t->range[i].function;
            extra += !first;
            if (first == more) continue;
            fprintf(f, "{%u,%u,%u},", (unsigned)t->range[i].lo, (unsigned)t->range[i].hi, next ? (unsigned)extra : 0);
        }
        if (!more) fprintf(f, "{%u,%u,0},", (unsigned)(ir->lo + copied), (unsigned)(ir->lo + copied + SIGNATURE));
    }
    fputs("};\nconst u16 aot_segs[]={", f);
    for (uint32_t i = 0; i <= t->nfunction; i++) fprintf(f, "%u,", ir->base);
    fputs("};\nconst u32 aot_reloc[]={0x7fffffff};\nconst u8 aot_image[]={", f);
    for (uint32_t i = 0; i < c->size; i++) fprintf(f, "%u,", c->image[i]);
    fputs("};\n", f);
    return work_close(f);
}

static const char *write_sources(const struct cle_file *c, const Ir *ir, uint32_t copied, char *header, size_t room)
{
    CodeTable t;
    const char *why = read_code_table(&t);
    if (why) return why;
    if (t.nfunction >= FUNCTIONS || t.nrange >= RANGES) why = "the kernel has more code than the module format holds";
    for (uint32_t i = 0; !why && i < t.nentry; i++)
        if (t.entry[i].key >> 16 != ir->base) why = "the kernel has code in more than one segment";
    for (uint32_t i = 0; !why && i < t.nrange; i++)
        if (t.range[i].lo < ir->lo || t.range[i].lo >= t.range[i].hi || t.range[i].hi > ir->hi) why = "a block lies outside the kernel";
    uint32_t nslot;
    unsigned shift;
    BartfileSlot *slot = build_slot_hash(&t, &nslot, &shift);
    if (!why && !(append_config(&t) && write_code_file(&t) && write_tables_file(c, ir, &t, slot, nslot, copied)))
        why = "cannot write into the working folder";
    snprintf(header, room, "0x%x,1,1,%u,%u,%u,%u,%u,%u,aot_hash,aot_fn,aot_range,aot_segs,aot_reloc,aot_image,0",
             (unsigned)BARTFILE_MAGIC, (unsigned)ir->lo, (unsigned)ir->hi, (unsigned)t.nfunction + 1, (unsigned)nslot, shift,
             (unsigned)t.nfunction);
    free(slot);
    code_table_free(&t);
    return why;
}

const char *build_kernel_module(const struct cle_file *c, const Ir *ir, const char *path, bool dry, const char *out)
{
    char header[256] = "0";
    uint32_t copied;
    ModuleHint found;
    const char *why = find_copied_size(c, &copied);
    if (why) return why;
    if (ir->lo != ir->base * 16 + c->origin || ir->hi - ir->lo != c->size) return "the Translation IR does not fit the kernel";
    if (!find_signature_hint(c, ir, copied, &found)) return "the kernel has no usable signature";
    if ((why = check_blocks(ir))) return why;
    if (!dry) {
        if (qgen_emit(path, work_folder(), -1, true, NULL)) return "cannot write the code";
        if ((why = write_sources(c, ir, copied, header, sizeof header))) return why;
    }
    const char *const object[] = { "aot_kernel.o", "aot_rt.o", "aot_tab.o" };
    start_compile("aot_kernel.c", object[0], false);
    start_compile(FRINC_RUNTIME "/aot_rt.c", object[1], false);
    start_compile("aot_tab.c", object[2], false);
    uint8_t *bank;
    size_t size;
    if ((why = link_code(header, MODULE_HEADER, object, 3, &bank, &size)) || dry) return why;
    if (size > SLOT_SIZE) why = "the module is larger than its slot";
    else {
        uint32_t length = (uint32_t)size;
        memcpy(bank + MODULE_LENGTH, &length, sizeof length);
        memcpy(bank + MODULE_HINT, &found, sizeof found);
        BartEnvelope head = { .abi = BART_ABI, .kind = ENVELOPE_MODULE, .length = length,
                              .base = BARTFILE_ADDRESS, .firmware = BART_FIRMWARE };
        memcpy(head.magic, BART_MAGIC, sizeof head.magic);
        head.crc = bart_crc32(0, (const uint8_t *)&head, offsetof(BartEnvelope, crc));
        head.crc = bart_crc32(head.crc, (const uint8_t *)head.firmware, BART_HEADER - offsetof(BartEnvelope, firmware));
        head.crc = bart_crc32(head.crc, bank, length);
        uint8_t *file = malloc(sizeof head + size);
        memcpy(file, &head, sizeof head);
        memcpy(file + sizeof head, bank, size);
        if (!write_file(out, file, sizeof head + size)) why = "cannot write the module";
        free(file);
    }
    free(bank);
    return why;
}
