#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "build.h"
#include "cli.h"
#include "file.h"
#include "qgen.h"

enum {
#include "../modules/abi.h"
    , ABI_FUNCTIONS };
#define ABI(name) [name] = #name
static const char *const abi[] = { ABI(aot_code_store), ABI(aot_invalidate_if_range_hits_code), ABI(aot_ld8), ABI(aot_ld16),
                                   ABI(aot_ld32), ABI(aot_load_for_update8), ABI(aot_load_for_update16), ABI(aot_load_for_update32),
                                   ABI(aot_st8), ABI(aot_st16), ABI(aot_st32), ABI(aot_lods),
                                   ABI(aot_movs), ABI(aot_scan), ABI(aot_stos) };
_Static_assert(sizeof abi / sizeof *abi == ABI_FUNCTIONS && ABI_FUNCTIONS <= BARTFILE_ABI_SLOTS, "Runtime ABI table");
static const char *const target_flags[] = { "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f" };

static const char *input[2], *output, *work, *backend, *jobs;
static bool verbose, dry;
static const CliOption option[] = { { "-o", &output, NULL }, { "-w", &work, NULL }, { "--backend", &backend, NULL },
                                    { "-j", &jobs, NULL }, { "-n", NULL, &dry }, { "-v", NULL, &verbose }, { 0 } };
static const Cli cli = {
    .tool = "frinc",
    .usage = "frinc [options] FILE.cle FILE.ir",
    .help = "Build the Bartfile of a Guest program from its CLE file and its\n"
            "Translation IR. The two files must belong together.\n\n"
            "  -o FILE          write the Bartfile to FILE\n"
            "  -w DIR           working folder for the files in between,\n"
            "                   default the current folder. It must exist.\n"
            "  --backend=NAME   c (default, the cross compiler)\n"
            "  -j N             run N compile jobs\n"
            "  -n               print the steps and run nothing\n"
            "  -v               print each step, how long it took, and each file written\n"
            "  --help           print this help\n",
    .option = option,
    .input = input,
    .inputs = 2,
};

static int running, limit = 1;
static enum { JOBS_ACCEPTED, JOBS_FAILED } job_state;

static void reap(void)
{
    int status;
    if (wait(&status) > 0) {
        running--;
        if (!WIFEXITED(status) || WEXITSTATUS(status)) job_state = JOBS_FAILED;
    }
}

static void start_job(char *const argv[])
{
    if (dry || verbose) {
        for (int i = 0; argv[i]; i++) fprintf(dry ? stdout : stderr, "%s%s", i ? " " : "", argv[i]);
        fputc('\n', dry ? stdout : stderr);
    }
    if (dry || job_state == JOBS_FAILED) return;
    while (running >= limit) reap();
    pid_t child = fork();
    if (!child) {
        if (!chdir(work)) execvp(argv[0], argv);
        _exit(127);
    }
    if (child < 0) job_state = JOBS_FAILED;
    else running++;
}

static int finish(void)
{
    while (running) reap();
    return job_state == JOBS_FAILED;
}

const char *work_folder(void) { return work; }

static bool work_path(char path[FILENAME_MAX], const char *name)
{
    return snprintf(path, FILENAME_MAX, "%s/%s", work, name) < FILENAME_MAX;
}

FILE *work_open(const char *name, const char *mode)
{
    char path[FILENAME_MAX];
    return work_path(path, name) ? fopen(path, mode) : NULL;
}

bool work_close(FILE *file)
{
    bool bad = ferror(file);
    return !fclose(file) && !bad;
}

static bool write_work_text(const char *name, const char *content)
{
    if (dry) return true;
    FILE *file = work_open(name, "w");
    if (!file) return false;
    fputs(content, file);
    return work_close(file);
}

static uint8_t *work_read(const char *name, size_t *size)
{
    char path[FILENAME_MAX];
    return work_path(path, name) ? read_file(path, size) : NULL;
}

const char *read_code_table(CodeTable *t)
{
    size_t size = 0;
    char *rows = (char *)work_read("aot_tab.inc", &size);
    if (!rows) return "cannot read the entry table";
    *t = (CodeTable){ calloc(size / 8 + 1, sizeof *t->entry), calloc(size / 8 + 1, sizeof *t->range), 0, 0, 0 };
    for (char *line = rows; line && line < rows + size; line = memchr(line, '\n', rows + size - line) + 1) {
        unsigned key, function, label, lo, hi;
        if (sscanf(line, "E(%x, %u, %u)", &key, &function, &label) == 3)
            t->entry[t->nentry++] = (BartfileSlot){ key, (uint16_t)function, (uint16_t)label };
        else if (sscanf(line, "F(%u, %x, %x)", &function, &lo, &hi) == 3) {
            t->range[t->nrange++] = (CodeRange){ function, lo, hi };
            t->nfunction = function + 1;
        }
    }
    free(rows);
    if (t->nentry && t->nfunction) return NULL;
    code_table_free(t);
    return "the Translation IR holds no code";
}

void code_table_free(CodeTable *t)
{
    free(t->entry);
    free(t->range);
    *t = (CodeTable){ 0 };
}

BartfileSlot *build_slot_hash(const CodeTable *t, uint32_t *nslot, unsigned *shift)
{
    *nslot = 4;
    while (*nslot < 2 * t->nentry) *nslot *= 2;
    *shift = 32;
    for (uint32_t v = *nslot; v > 1; v /= 2) --*shift;
    BartfileSlot *slot = calloc(*nslot, sizeof *slot);
    for (uint32_t i = 0; i < t->nentry; i++) {
        uint32_t h = (t->entry[i].key * BARTFILE_HASH_MULTIPLIER) >> *shift;
        while (slot[h].key) h = (h + 1) & (*nslot - 1);
        slot[h] = t->entry[i];
    }
    return slot;
}

void start_compile(const char *source, const char *object, bool paged)
{
    char *argv[] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-O2", "-fno-strict-aliasing",
                     "-g0", "-std=gnu17", "-w", "-ffunction-sections", "-fdata-sections", "-I", ".",
                     "-I", FRINC_RUNTIME, "-c", (char *)source, "-o", (char *)object, paged ? "-DAOT_PAGED" : NULL, NULL };
    start_job(argv);
}

const char *link_code(const char *header, unsigned room, const char *const *object, int nobject, uint8_t **code, size_t *size)
{
    static char stubs[4096];
    char *s = stubs;
    s += sprintf(s, ".section .header,\"a\"\n.long %s\n.org %u\n.text\n", header, room);
    for (size_t i = 0; i < sizeof abi / sizeof *abi; i++)
        s += sprintf(s, ".globl %s\n%s:\n lui t0,0x4a000\n lw t0,%u(t0)\n jr t0\n", abi[i], abi[i],
                     (unsigned)(BARTFILE_ABI_OFFSET + 4 * i));
    if (!write_work_text("frinc_bind.S", stubs) ||
        !write_work_text("frinc.ld", "SECTIONS {\n . = 0x4a000000;\n .header : { KEEP(*(.header)) }\n .text : { *(.text .text.*) }\n"
                                     " .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }\n"
                                     " .data : { *(.data .data.* .sdata .sdata.*) }\n .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }\n"
                                     " ASSERT(SIZEOF(.bss) == 0 && SIZEOF(.data) == 0, \"writable data\")\n}\n"))
        return "cannot write into the working folder";
    char *link[UNITS + 16] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-nostdlib",
                                    "-Wl,-T,frinc.ld,--gc-sections", "-o", "frinc.elf", "frinc_bind.S" };
    int n = 8;
    for (int i = 0; i < nobject; i++) link[n++] = (char *)object[i];
    link[n++] = "-lgcc";
    link[n] = NULL;
    if (finish()) return "the compiler failed";
    start_job(link);
    if (finish()) return "the linker failed";
    char *copy[] = { "riscv32-esp-elf-objcopy", "-O", "binary", "frinc.elf", "frinc.bin", NULL };
    start_job(copy);
    if (finish()) return "objcopy failed";
    if (dry) return NULL;
    *code = work_read("frinc.bin", size);
    return *code ? NULL : "cannot read the linked code";
}

static int ascending(const void *a, const void *b)
{
    const BartfileCover *x = a, *y = b;
    return x->offset < y->offset ? -1 : x->offset > y->offset;
}

static void put(uint8_t **at, const void *data, size_t size)
{
    memcpy(*at, data, size);
    *at += size;
}

static const char *add_covers(const Ir *ir, int from, int to, uint32_t bytes, BartfileCover *cover, uint32_t *ncover,
                              BartfileFunction *function)
{
    uint32_t first = *ncover, n = first, kept = first;
    for (int i = from; i < to; i++) {
        const IrBlock *b = &ir->block[i];
        uint32_t lo = ir_offset(ir, b->key), hi = ir_segment(ir, b->next) == ir_segment(ir, b->key) ? ir_offset(ir, b->next) : 0x10000;
        if (b->kind == IR_INTERP) continue;
        if (lo >= hi || hi > bytes) return "a block lies outside its segment";
        cover[n++] = (BartfileCover){ lo, hi - 1 };
    }
    qsort(cover + first, n - first, sizeof *cover, ascending);
    for (uint32_t k = first; k < n; k++) {
        if (kept > first && cover[k].offset <= cover[kept - 1].last + 1u) {
            if (cover[k].last > cover[kept - 1].last) cover[kept - 1].last = cover[k].last;
        } else cover[kept++] = cover[k];
    }
    *ncover = kept;
    function->cover = first;
    function->ncover = kept - first;
    return NULL;
}

static void checksums(const uint8_t *image, const BartfileCover *cover, uint32_t ncover, uint32_t *all, uint32_t *probe)
{
    uint32_t left = BARTFILE_PROBE_BYTES;
    *all = *probe = 0;
    for (uint32_t k = 0; k < ncover; k++) {
        uint32_t run = cover[k].last - cover[k].offset + 1u, part = run < left ? run : left;
        *all = cle_crc32(*all, image + cover[k].offset, run);
        *probe = cle_crc32(*probe, image + cover[k].offset, part);
        left -= part;
    }
}

static const char *build(const struct cle_file *c, const Ir *ir, const char *out)
{
    const uint8_t **image = calloc(c->nsegment, sizeof *image);
    for (uint32_t i = 0, at = 0; i < c->nsegment; at += cle_u32(c->segment + 4 * i++)) image[i] = c->image + at;
    int broken = dry ? 0 : qgen_emit(input[1], work, -1, true, image);
    free(image);
    if (broken) return "cannot write the code";
    CodeTable rows = { 0 };
    const char *why = dry ? NULL : read_code_table(&rows);
    if (why) return why;
    uint32_t nfunction = rows.nfunction;

    static char table[1 << 20];
    char *t = table;
    t += sprintf(t, "#include \"aot_gen.h\"\nAotFn *const frinc_fn[] = {");
    for (uint32_t i = 0; i < nfunction; i++) t += sprintf(t, "aot_f%u,", (unsigned)i);
    sprintf(t, "};\n");
    if (!write_work_text("frinc_tab.c", table)) return "cannot write into the working folder";

    char object[UNITS + 2][24];
    const char *objects[UNITS + 2];
    for (int i = 0; i < UNITS + 2; i++) {
        char source[24];
        snprintf(source, sizeof source, "aot_gen%d.c", i);
        snprintf(object[i], sizeof object[i], "frinc%d.o", i);
        objects[i] = object[i];
        start_compile(i < UNITS ? source : i == UNITS ? "frinc_tab.c" : FRINC_RUNTIME "/aot_rt.c", object[i], true);
    }
    size_t bank;
    uint8_t *code;
    if ((why = link_code("frinc_fn", 128, objects, UNITS + 2, &code, &bank)) || dry) return why;
    if (bank > 0x7fffffff) return "cannot read the linked code";
    uint32_t functions = cle_u32(code) - BARTFILE_ADDRESS;
    if (functions > bank || nfunction > (bank - functions) / 4) return "the linked code has no function table";

    int *first = calloc(ir->nblock + 1, sizeof *first), *owner = calloc(ir->nblock + 1, sizeof *owner);
    uint8_t *start = calloc(ir->nblock + 1, 1);
    if ((uint32_t)qgen_layout(ir, owner, start, first) != nfunction) return "the entry table does not fit the Translation IR";
    BartfileSegment *segment = calloc(c->nsegment, sizeof *segment);
    BartfileFunction *function = calloc(nfunction, sizeof *function);
    BartfileCover *cover = calloc(ir->nblock + 1, sizeof *cover);
    uint32_t ncover = 0, at = 0;
    for (uint32_t i = 0, base = 0, bytes; i < c->nsegment; i++, base += bytes) {
        bytes = cle_u32(c->segment + 4 * i);
        uint32_t from = ncover, begin = at;
        for (; at < nfunction && ir_segment(ir, ir->block[first[at]].key) == i + 1; at++) {
            why = add_covers(ir, first[at], first[at + 1], bytes, cover, &ncover, &function[at]);
            if (why) return why;
            function[at].address = cle_u32(code + functions + 4 * at);
            checksums(c->image + base, cover + function[at].cover, function[at].ncover, &function[at].crc, &function[at].probe);
        }
        segment[i] = (BartfileSegment){ .size = bytes, .cover = from, .ncover = ncover - from, .function = begin, .nfunction = at - begin };
        checksums(c->image + base, cover + from, ncover - from, &segment[i].crc, &segment[i].probe);
    }
    free(first);
    free(owner);
    free(start);

    uint32_t nslot;
    unsigned shift;
    BartfileSlot *slot = build_slot_hash(&rows, &nslot, &shift);

    BartfileHeader head = { BARTFILE_MAGIC, BARTFILE_FORMAT, 0, 0, c->program_crc, FRINC_FIRMWARE,
                            c->nsegment, ncover, nslot, nfunction, BARTFILE_ADDRESS, c->layout == CLE_LAYOUT_FLAT32, (uint32_t)bank };
    size_t total = sizeof head + c->nsegment * sizeof *segment + ncover * sizeof *cover + nslot * sizeof *slot +
                   nfunction * sizeof *function + bank;
    uint8_t *file = malloc(total), *w = file + sizeof head;
    head.size = (uint32_t)total;
    put(&w, segment, c->nsegment * sizeof *segment);
    put(&w, cover, ncover * sizeof *cover);
    put(&w, slot, nslot * sizeof *slot);
    put(&w, function, nfunction * sizeof *function);
    put(&w, code, bank);
    memcpy(file, &head, sizeof head);
    head.crc = cle_crc32(0, file + BARTFILE_CRC_START, total - BARTFILE_CRC_START);
    memcpy(file, &head, sizeof head);
    bool ok = write_file(out, file, total);
    free(file);
    free(slot);
    free(cover);
    free(segment);
    free(function);
    free(code);
    code_table_free(&rows);
    return ok ? NULL : "cannot write the Bartfile";
}

int frinc(int argc, char **argv)
{
    int status = cli_parse(&cli, argc, argv);
    if (status != CLI_CONTINUE) return status;
    double started = cli_clock();
    if (backend && strcmp(backend, "c")) return cli_fail(&cli, backend, "--backend takes c");
    if (jobs && (limit = atoi(jobs)) < 1) return cli_fail(&cli, jobs, "-j takes a number from 1");
    if (!work) work = ".";
    struct stat folder;
    if (stat(work, &folder) || !S_ISDIR(folder.st_mode)) return cli_fail(&cli, work, "the working folder does not exist");
    char name[FILENAME_MAX], error[512];
    if (!output) {
        if (!cli_output_name(name, sizeof name, input[0], true, ".bart")) return cli_fail(&cli, input[0], "no output name, use -o");
        output = name;
    }
    size_t size;
    uint8_t *data = read_file(input[0], &size);
    if (!data) return cli_fail(&cli, input[0], "cannot read the input");
    struct cle_file c;
    const char *why = cle_file_read(data, size, &c);
    if (why) return cli_fail(&cli, input[0], why);
    Ir *ir = ir_read(input[1], error, sizeof error);
    if (!ir) return cli_fail(&cli, input[1], error);
    if (!ir->has_cle || ir->cle_crc != c.crc) return cli_fail(&cli, input[1], "the Translation IR was not made from this CLE file");
    if (ir->segments != c.nsegment || (ir->addressing == IR_FLAT32) != (c.layout == CLE_LAYOUT_FLAT32))
        return cli_fail(&cli, input[1], "the Translation IR does not fit the CLE file");
    why = c.layout == CLE_LAYOUT_REAL_MODE ? build_kernel_module(&c, ir, input[1], dry, output) : build(&c, ir, output);
    ir_free(ir);
    free(data);
    if (why) return cli_fail(&cli, input[1], why);
    cli_report_elapsed(&cli, verbose, output, started);
    return 0;
}
