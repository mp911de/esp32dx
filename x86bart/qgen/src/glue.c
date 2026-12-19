#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "hw/core/cpu.h"
#include "cle.h"
#include "file.h"
#include "qgen.h"

#define MEMORY 0x110000u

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

static void usage(void)
{
    fprintf(stderr, "usage: qgen IN.cle [--starts LIST] [--base SEGMENT] -o OUT.ir\n"
                    "       AOT_MEM=FILE AOT_LIST=FILE AOT_OUT=DIR qgen QEMU-ARGUMENT...\n");
    exit(2);
}

static void reject(const char *input, const char *why)
{
    fprintf(stderr, "qgen: %s: %s\n", input, why);
    exit(1);
}

static void add_start(GArray *start, GArray *proc, uint16_t segment, uint16_t offset, bool is_proc)
{
    uint32_t key = (uint32_t)segment << 16 | offset;
    uint8_t flag = is_proc;
    g_array_append_val(start, key);
    g_array_append_val(proc, flag);
}

static void read_starts(const char *path, uint16_t base, GArray *start, GArray *proc)
{
    FILE *f = strcmp(path, "-") ? fopen(path, "r") : stdin;
    if (!f) reject(path, "cannot read the start list");
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char what[8], extra;
        unsigned segment, offset;
        if (sscanf(line, "%7s %x %x %c", what, &segment, &offset, &extra) != 3 ||
            (strcmp(what, "proc") && strcmp(what, "entry")) || segment > 0xffff || offset > 0xffff)
            reject(path, "expected lines of proc or entry, segment and offset");
        add_start(start, proc, (uint16_t)(segment + base), (uint16_t)offset, !strcmp(what, "proc"));
    }
    if (ferror(f) || !start->len) reject(path, "no starts in the list");
    if (f != stdin) fclose(f);
}

static int translate(int argc, char **argv)
{
    const char *input = NULL, *output = NULL, *list = NULL, *segment = NULL;
    for (int i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
        if (!strcmp(argv[i], "-o") && more && !output) output = argv[++i];
        else if (!strcmp(argv[i], "--starts") && more && !list) list = argv[++i];
        else if (!strcmp(argv[i], "--base") && more && !segment) segment = argv[++i];
        else if (!input && (argv[i][0] != '-' || !argv[i][1])) input = argv[i];
        else usage();
    }
    if (!input || !output || (list && !strcmp(list, "-") && !strcmp(input, "-"))) usage();
    unsigned long base = 0x2000;
    if (segment) {
        char *end;
        base = strtoul(segment, &end, 0);
        if (!*segment || *end || base > 0xffff) usage();
    }

    size_t size;
    uint8_t *data = strcmp(input, "-") ? read_file(input, &size) : read_stream(stdin, &size);
    if (!data) reject(input, "cannot read the input");
    struct cle_file c;
    const char *why = cle_file_read(data, size, &c);
    if (why) reject(input, why);
    uint32_t lo = (uint32_t)base * 16 + c.origin;
    if (lo + c.size > MEMORY) reject(input, "image does not fit at that segment");

    uint8_t *memory = g_malloc0(MEMORY);
    memcpy(memory + lo, c.image, c.size);
    g_autofree uint32_t *fixup = g_new(uint32_t, c.nfixup + 1);
    for (uint32_t i = 0; i < c.nfixup; i++) {
        fixup[i] = lo + cle_u32(c.fixup + 4 * i);
        uint8_t *at = memory + fixup[i];
        unsigned value = (at[0] | at[1] << 8) + base;
        at[0] = (uint8_t)value;
        at[1] = (uint8_t)(value >> 8);
    }
    GArray *start = g_array_new(false, false, 4), *proc = g_array_new(false, false, 1);
    if (list) read_starts(list, (uint16_t)base, start, proc);
    else
        for (uint32_t i = 0; i < c.nentry; i++) {
            uint32_t e = cle_u32(c.entry + 4 * i);
            add_start(start, proc, (uint16_t)((e >> 16) + base), (uint16_t)e, true);
        }
    QgenProgram program = {
        .memory = memory, .size = MEMORY, .lo = lo, .hi = lo + c.size,
        .fixup = fixup, .nfixup = c.nfixup,
        .start = (const uint32_t *)start->data, .proc = (const uint8_t *)proc->data, .nstart = start->len,
        .loop = !list,
    };

    const char *qemu[] = { argv[0], "-accel", "tcg", "-M", "isapc", "-cpu", "486", "-L", QGEN_BIOS,
                     "-display", "none", "-S", "-nodefaults", NULL };
    qemu_init(G_N_ELEMENTS(qemu) - 1, (char **)qemu);
    int status = aot_program(first_cpu, &program, strcmp(output, "-") ? output : "/dev/stdout");
    if (status && strcmp(output, "-")) unlink(output);
    return status;
}

int main(int argc, char **argv)
{
    const char *mem = getenv("AOT_MEM"), *list = getenv("AOT_LIST"), *out = getenv("AOT_OUT");
    bool named = false;
    for (int i = 1; i < argc; i++) named |= !strcmp(argv[i], "-o");
    if (named) finish(translate(argc, argv));
    if (!mem || !list || !out) usage();
    qemu_init(argc, argv);
    finish(aot_main(first_cpu, mem, list, out));
}
