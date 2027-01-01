#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "hw/core/cpu.h"
#include "cle.h"
#include "cli.h"
#include "file.h"
#include "ir.h"
#include "qgen.h"

#define MEMORY 0x110000u
#define QGEN_SEGMENT 0x2000u

int qemu_default_main(void)
{
    int status = qemu_main_loop();
    qemu_cleanup();
    return status;
}

int (*qemu_main)(void) = qemu_default_main;

static void finish(int status)
{
    fflush(NULL);
    _exit(status);
}

static void add_start(GArray *start, GArray *proc, uint32_t key, bool is_proc)
{
    uint8_t flag = is_proc;
    g_array_append_val(start, key);
    g_array_append_val(proc, flag);
}

static const char *read_starts(const char *path, uint16_t base, GArray *start, GArray *proc)
{
    FILE *f = strcmp(path, "-") ? fopen(path, "r") : stdin;
    if (!f) return "cannot read the start list";
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char what[8], extra;
        unsigned segment, offset;
        if (sscanf(line, "%7s %x %x %c", what, &segment, &offset, &extra) != 3 ||
            (strcmp(what, "proc") && strcmp(what, "entry")) || segment > 0xffff || offset > 0xffff)
            return "expected lines of proc or entry, segment and offset";
        add_start(start, proc, (uint32_t)(uint16_t)(segment + base) << 16 | offset, !strcmp(what, "proc"));
    }
    if (ferror(f) || !start->len) return "no starts in the list";
    if (f != stdin) fclose(f);
    return NULL;
}

static Ir *translate_segments(const struct cle_file *c, const char **why)
{
    static char error[256];
    const uint32_t lo = QGEN_SEGMENT * 16;
    const bool flat = c->layout == CLE_LAYOUT_FLAT32;
    if (flat && c->nsegment > IR_FLAT32_SEGMENTS) {
        *why = "more than 4095 segments";
        return NULL;
    }
    uint8_t *memory = g_malloc(MEMORY);
    Ir *all = g_new0(Ir, 1);
    *all = (Ir){ .hi = flat ? CLE_FLAT32_SEGMENT : 0x10000, .addressing = flat ? IR_FLAT32 : IR_SEGMENTS16, .segments = c->nsegment };
    for (uint32_t i = 0, at = 0, size; i < c->nsegment; i++, at += size) {
        size = cle_u32(c->segment + 4 * i);
        g_autoptr(GArray) start = g_array_new(false, false, 4);
        g_autoptr(GArray) proc = g_array_new(false, false, 1);
        g_autoptr(GArray) fixup = g_array_new(false, false, 4);
        g_autoptr(GArray) site = g_array_new(false, false, 4);
        for (uint32_t k = 0; k < c->nentry && flat; k++) {
            const uint8_t *e = c->entry + 8 * (size_t)k;
            if (cle_u32(e) == i + 1) add_start(start, proc, (i + 1) << IR_FLAT32_SHIFT | cle_u32(e + 4), true);
        }
        for (uint32_t k = 0; k < c->nentry && !flat; k++) {
            uint32_t e = cle_u32(c->entry + 4 * k);
            if (e >> 16 == i + 1) add_start(start, proc, QGEN_SEGMENT << 16 | (e & 0xffff), true);
        }
        if (!size || !start->len) continue;
        memset(memory, 0, MEMORY);
        memcpy(memory + lo, c->image + at, size);
        for (uint32_t k = 0; k < c->nfixup; k++) {
            const uint8_t *record = c->fixup + (c->layout == CLE_LAYOUT_FLAT32 ? 8 : 4) * (size_t)k;
            uint32_t f = cle_u32(record), kind = c->layout == CLE_LAYOUT_FLAT32 ? cle_u32(record + 4) : CLE_SITE(1, true, 0);
            if (f >= at && f - at < size) {
                f += lo - at;
                g_array_append_val(fixup, f);
                g_array_append_val(site, kind);
            }
        }
        QgenProgram program = {
            .memory = memory, .size = MEMORY, .lo = lo, .hi = lo + size, .base = QGEN_SEGMENT,
            .fixup = (const uint32_t *)fixup->data, .site = (const uint32_t *)site->data, .nfixup = fixup->len,
            .start = (const uint32_t *)start->data, .proc = (const uint8_t *)proc->data, .nstart = start->len,
            .from_all_blocks = true, .mode = flat ? QGEN_FLAT32 : QGEN_SEGMENTS16,
        };
        Ir *one = aot_program(first_cpu, &program, why);
        if (!one) return NULL;
        if (!flat && !ir_bind_base(one, i + 1, error, sizeof error)) {
            *why = error;
            return NULL;
        }
        all->block = g_renew(IrBlock, all->block, all->nblock + one->nblock);
        memcpy(all->block + all->nblock, one->block, one->nblock * sizeof *one->block);
        all->nblock += one->nblock;
        all->reloc_exits += one->reloc_exits;
    }
    return all;
}

static int translate(int argc, char **argv)
{
    static const char help[] =
        "Translate the code of a CLE file into Translation IR.\n\n"
        "  -o FILE          write the Translation IR to FILE\n"
        "  --starts LIST    start at the entries in LIST and not at those of the CLE file\n"
        "  --resident       translate a driver, a kernel, a ROM or a resident program:\n"
        "                   take the code between known code too, which runs only\n"
        "                   through pointers\n"
        "  -v               print how long it took and the file written\n"
        "  --help           print this help\n";
    const char *input = NULL, *output = NULL, *list = NULL;
    bool verbose = false, resident = false;
    const CliOption option[] = { { "-o", &output, NULL }, { "--starts", &list, NULL },
                                 { "--resident", NULL, &resident }, { "-v", NULL, &verbose }, { NULL, NULL, NULL } };
    const Cli cli = { "qgen", "qgen [options] FILE.cle", help, option, &input, 1 };
    int parsed = cli_parse(&cli, argc, argv);
    if (parsed != CLI_CONTINUE) return parsed;
    double since = cli_clock();
    char name[PATH_MAX];
    if (!output) {
        if (!strcmp(input, "-")) return cli_fail(&cli, input, "standard input needs -o");
        if (!cli_output_name(name, sizeof name, input, true, ".ir")) return cli_fail(&cli, input, "cannot name the output");
        output = name;
    }
    if (list && !strcmp(list, "-") && !strcmp(input, "-")) return cli_fail(&cli, input, "is both the input and the start list");
    bool piped = !strcmp(output, "-");
    const uint32_t base = QGEN_SEGMENT;

    size_t size;
    uint8_t *data = strcmp(input, "-") ? read_file(input, &size) : read_stream(stdin, &size);
    if (!data) return cli_fail(&cli, input, "cannot read the input");
    struct cle_file c;
    const char *why = cle_file_read(data, size, &c);
    if (why) return cli_fail(&cli, input, why);
    if (c.layout != CLE_LAYOUT_REAL_MODE && list) return cli_fail(&cli, input, "--starts is not for a program with segments");
    if (c.layout != CLE_LAYOUT_REAL_MODE && resident) return cli_fail(&cli, input, "--resident is not for a program with segments");
    uint32_t lo = base * 16 + c.origin;
    if (c.layout == CLE_LAYOUT_REAL_MODE && lo + c.size > MEMORY) return cli_fail(&cli, input, "image does not fit at that segment");

    uint8_t *memory = g_malloc0(MEMORY);
    if (c.layout == CLE_LAYOUT_REAL_MODE) memcpy(memory + lo, c.image, c.size);
    g_autofree uint32_t *fixup = g_new(uint32_t, c.nfixup + 1);
    for (uint32_t i = 0; i < c.nfixup && c.layout == CLE_LAYOUT_REAL_MODE; i++) {
        fixup[i] = lo + cle_u32(c.fixup + 4 * i);
        uint8_t *at = memory + fixup[i];
        unsigned value = (at[0] | at[1] << 8) + base;
        at[0] = (uint8_t)value;
        at[1] = (uint8_t)(value >> 8);
    }
    GArray *start = g_array_new(false, false, 4), *proc = g_array_new(false, false, 1);
    if (list) {
        why = read_starts(list, base, start, proc);
        if (why) return cli_fail(&cli, list, why);
    } else
        for (uint32_t i = 0; i < c.nentry; i++) {
            uint32_t e = cle_u32(c.entry + 4 * i);
            add_start(start, proc, (uint32_t)(uint16_t)((e >> 16) + base) << 16 | (e & 0xffff), true);
        }
    QgenProgram program = {
        .memory = memory, .size = MEMORY, .lo = lo, .hi = lo + c.size,
        .base = base, .fixup = fixup, .nfixup = c.nfixup,
        .start = (const uint32_t *)start->data, .proc = (const uint8_t *)proc->data, .nstart = start->len,
        .from_all_blocks = !list, .mode = QGEN_REAL_MODE, .resident = resident,
    };

    const char *qemu[] = { argv[0], "-accel", "tcg", "-M", "isapc", "-cpu", "486", "-L", QGEN_BIOS,
                     "-display", "none", "-S", "-nodefaults", NULL };
    qemu_init(G_N_ELEMENTS(qemu) - 1, (char **)qemu);
    char error[512] = "cannot write";
    const char *file = input;
    Ir *ir = c.layout == CLE_LAYOUT_REAL_MODE ? aot_program(first_cpu, &program, &why) : translate_segments(&c, &why);
    if (ir) {
        ir->has_cle = true;
        ir->cle_crc = c.crc;
    }
    if (ir && !(piped ? ir_print(ir, stdout) : ir_write(ir, output, error, sizeof error))) {
        file = output;
        why = error;
    }
    if (!why) {
        cli_report_elapsed(&cli, verbose, output, since);
        return 0;
    }
    return cli_fail(&cli, file, why);
}

int main(int argc, char **argv)
{
    finish(translate(argc, argv));
}
