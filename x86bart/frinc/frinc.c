#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "bartfile-dos.h"
#include "cle.h"
#include "cli.h"
#include "direct.h"
#include "file.h"
#include "qgen.h"

enum {
#include "../modules/abi.h"
    , ABI_FUNCTIONS };
#define ABI(name) [name] = #name
static const char *const abi[] = { ABI(aot_read8), ABI(aot_read16), ABI(aot_read32),
                                   ABI(aot_modify8), ABI(aot_modify16), ABI(aot_modify32),
                                   ABI(aot_write8), ABI(aot_write16), ABI(aot_write32),
                                   ABI(aot_repeat), ABI(aot_port_read), ABI(aot_port_write), ABI(aot_set_flags), ABI(aot_interrupt), ABI(aot_system) };
_Static_assert(sizeof abi / sizeof *abi == ABI_FUNCTIONS && ABI_FUNCTIONS <= BARTFILE_ABI_SLOTS, "Runtime ABI table");
static const char *const target_flags[] = { "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f" };

static const char *input[2], *output, *work, *backend, *jobs, *most, *clock_name;
static bool verbose, dry, timer_clock;
static const CliOption option[] = { { "-o", &output, NULL }, { "-w", &work, NULL }, { "--backend", &backend, NULL },
                                    { "-j", &jobs, NULL }, { "--most", &most, NULL }, { "--clock", &clock_name, NULL }, { "-n", NULL, &dry }, { "-v", NULL, &verbose }, { 0 } };
static const Cli cli = {
    .tool = "frinc",
    .usage = "frinc [options] FILE.cle FILE.ir",
    .help = "Build the Bartfile of a Guest program from its CLE file and its\n"
            "Translation IR. The two files must belong together.\n\n"
            "  -o FILE          write the Bartfile to FILE\n"
            "  -w DIR           working folder for the files in between,\n"
            "                   default the current folder. It must exist.\n"
            "  --backend=NAME   c (default, the cross compiler) or direct\n"
            "  --most=N         the direct back end may fill N times the size of the\n"
            "                   program, default 2\n"
            "  --clock=NAME     counted (default, the code counts Guest instructions) or\n"
            "                   timer (it only tests whether it was asked to leave)\n"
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

static bool work_path(char path[FILENAME_MAX], const char *name)
{
    return snprintf(path, FILENAME_MAX, "%s/%s", work, name) < FILENAME_MAX;
}

static FILE *work_open(const char *name, const char *mode)
{
    char path[FILENAME_MAX];
    return work_path(path, name) ? fopen(path, mode) : NULL;
}

static bool work_close(FILE *file)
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

static bool link_files(void)
{
    static char stubs[4096];
    char *s = stubs;
    s += sprintf(s, ".text\n");
    for (size_t i = 0; i < sizeof abi / sizeof *abi; i++)
        s += sprintf(s, ".globl %s\n%s:\n lui t0,0x4a000\n lw t0,%u(t0)\n jr t0\n", abi[i], abi[i],
                     (unsigned)(BARTFILE_ABI_OFFSET + 4 * i));
    return write_work_text("frinc_bind.S", stubs) &&
           write_work_text("frinc.ld", "SECTIONS {\n . = 0x4a000000;\n .header : { KEEP(*(.header)) }\n .text : { *(.text .text.*) }\n"
                                     " .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }\n"
                                     " .data : { *(.data .data.* .sdata .sdata.*) }\n .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }\n"
                                     " ASSERT(SIZEOF(.bss) == 0 && SIZEOF(.data) == 0, \"writable data\")\n ASSERT(!DEFINED(__clz_tab), \"library code that does not move\")\n}\n");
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
        if (b->kind == IR_INTERP || (!ir->segments && b->key == IR_BUILT)) continue;
        if (lo >= hi || hi > bytes) return "a block lies outside its segment";
        cover[n++] = (BartfileCover){ lo, hi - 1 };
        for (int j = 0; j < b->nop; j++) {
            const IrOp *o = &b->op[j];
            if (o->code != IR_OP_COVERS) continue;
            uint32_t from_key = (uint32_t)o->args[0].value, to_key = (uint32_t)o->args[1].value;
            lo = ir_offset(ir, from_key);
            hi = ir_segment(ir, to_key) == ir_segment(ir, from_key) ? ir_offset(ir, to_key) : 0x10000;
            if (ir_segment(ir, from_key) != ir_segment(ir, b->key) || lo >= hi || hi > bytes) return "a block lies outside its segment";
            cover[n++] = (BartfileCover){ lo, hi - 1 };
        }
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

static int64_t place(const struct cle_file *c, const Ir *ir, uint32_t key);

static uint8_t *live_bytes(const struct cle_file *c, const Ir *ir, size_t *nlive)
{
    uint8_t *live = calloc((size_t)c->size + 1, 1);
    *nlive = 0;
    for (int i = 0; i < ir->nblock; i++)
        for (int j = 0; j < ir->block[i].nop; j++) {
            const IrOp *o = &ir->block[i].op[j];
            if (o->code != IR_OP_FETCH && o->code != IR_OP_FETCH_TO) continue;
            const uint32_t at = (uint32_t)(place(c, ir, ir->block[i].key) + (int64_t)o->args[2].value), bytes = 1u << o->args[3].value / 2;
            for (uint32_t k = at; k < at + bytes && k < c->size; k++) {
                *nlive += !live[k];
                live[k] = 1;
            }
        }
    return live;
}

static void cut_live(const uint8_t *live, int64_t base, BartfileCover *cover, uint32_t *ncover, BartfileFunction *function)
{
    const uint32_t n = function->ncover;
    BartfileCover *was = malloc((n + 1) * sizeof *was);
    memcpy(was, cover + function->cover, n * sizeof *was);
    *ncover = function->cover;
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t at = was[i].offset; at <= was[i].last;) {
            if (live[base + at]) {
                at++;
                continue;
            }
            const uint32_t from = at;
            while (at <= was[i].last && !live[base + at]) at++;
            cover[(*ncover)++] = (BartfileCover){ from, at - 1 };
        }
    function->ncover = *ncover - function->cover;
    free(was);
}

static size_t count_covers(const Ir *ir)
{
    size_t n = 1;
    for (int i = 0; i < ir->nblock; i++) {
        n++;
        for (int j = 0; j < ir->block[i].nop; j++) n += ir->block[i].op[j].code == IR_OP_COVERS;
    }
    return n;
}

typedef struct {
    int function;
    uint32_t from, bytes;
} Range;

static int by_function(const void *a, const void *b)
{
    const Range *x = a, *y = b;
    if (x->function != y->function) return x->function < y->function ? -1 : 1;
    return x->from < y->from ? -1 : x->from > y->from;
}

static int64_t place(const struct cle_file *c, const Ir *ir, uint32_t key)
{
    if (c->layout == CLE_LAYOUT_REAL_MODE) return ((int64_t)ir_segment(ir, key) - ir->base) * 16 - c->origin;
    int64_t at = 0;
    for (uint32_t i = 1; i < ir_segment(ir, key); i++) at += cle_u32(c->segment + 4 * (i - 1));
    return at;
}

static void add_ranges(const struct cle_file *c, const Ir *ir, Stream *to, const int *owner)
{
    Range *range = calloc(count_covers(ir), sizeof *range);
    size_t n = 0;
    int before = 0;
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        bool joined = false;
        for (int j = 0; j < b->nop; j++) joined |= b->op[j].code == IR_OP_COVERS;
        for (int j = -1; joined && j < b->nop; j++) {
            if (j >= 0 && b->op[j].code != IR_OP_COVERS) continue;
            const uint32_t from = j < 0 ? b->key : (uint32_t)b->op[j].args[0].value, next = j < 0 ? b->next : (uint32_t)b->op[j].args[1].value;
            range[n++] = (Range){ owner[i], (uint32_t)(place(c, ir, from) + c->origin) + ir_offset(ir, from), next - from };
        }
    }
    qsort(range, n, sizeof *range, by_function);
    for (size_t i = 0; i < n; before = range[i++].function) {
        stream_number(to, (uint32_t)(range[i].function - before));
        stream_number(to, range[i].from);
        stream_number(to, range[i].bytes);
    }
    free(range);
}

static bool add_sites(const struct cle_file *c, const uint8_t *covered, Stream *stream)
{
    uint32_t before = 0;
    for (uint32_t segment = 0, start = 0, i = 0; segment < c->nsegment; segment++) {
        const uint32_t end = start + cle_u32(c->segment + 4 * segment);
        uint32_t count = 0, known = 0, anchor[IR_OBJECTS][3];
        for (; i < c->nfixup && cle_u32(c->fixup + 8 * (size_t)i) < end; i++) {
            const uint32_t at = cle_u32(c->fixup + 8 * (size_t)i), site = cle_u32(c->fixup + 8 * (size_t)i + 4), target = CLE_SITE_TARGET(site);
            if (!covered[at]) continue;
            if (CLE_SITE_WIDTH(site) != 4 || CLE_SITE_RELATIVE(site) || target >= IR_OBJECTS) return false;
            stream_number(&stream[BARTFILE_FIXUPS], (at - before) * IR_OBJECTS + target);
            before = at;
            if (known >> target & 1) continue;
            known |= 1u << target;
            memcpy(anchor[count++], (uint32_t[]){ target, at, cle_u32(c->image + at) }, sizeof *anchor);
        }
        stream_number(&stream[BARTFILE_TARGETS], count);
        for (uint32_t k = 0; k < count; k++) for (int j = 0; j < 3; j++) stream_number(&stream[BARTFILE_TARGETS], anchor[k][j]);
        start = end;
    }
    return true;
}

static const char *pack(const struct cle_file *c, const Ir *ir, uint8_t **out, const int *owner, const int *first, uint32_t nfunction, DirectMap *map, uint8_t *code, size_t bank,
                        bool tiles, size_t *written)
{
    size_t nlive;
    uint8_t *live = live_bytes(c, ir, &nlive);
    BartfileCover *cover = calloc(count_covers(ir) + nlive, sizeof *cover);
    uint8_t *covered = calloc((size_t)c->size + 1, 1);
    uint32_t *crc = calloc(nfunction, sizeof *crc);
    for (uint32_t f = 0, before = 0; f < nfunction; f++) {
        BartfileFunction function;
        uint32_t ncover = 0, probe;
        const uint32_t key = ir->block[first[f]].key;
        const int64_t base = place(c, ir, key), rest = (int64_t)c->size - base;
        const int64_t bytes = c->layout != CLE_LAYOUT_REAL_MODE ? cle_u32(c->segment + 4 * (ir_segment(ir, key) - 1)) : rest > 0x10000 ? 0x10000 : rest;
        const char *why = add_covers(ir, first[f], first[f + 1], bytes < 0 ? 0 : (uint32_t)bytes, cover, &ncover, &function);
        if (why) return why;
        if (ncover && base + (int64_t)cover[0].offset < 0) return "a block lies outside the program";
        for (uint32_t i = 0; tiles && i < ncover; i++, before = f) {
            stream_number(&map->stream[BARTFILE_COVERS], f - before);
            stream_number(&map->stream[BARTFILE_COVERS], (uint32_t)(base + c->origin) + cover[i].offset);
            stream_number(&map->stream[BARTFILE_COVERS], cover[i].last - cover[i].offset + 1u);
        }
        cut_live(live, base, cover, &ncover, &function);
        checksums(c->image + base, cover, ncover, &crc[f], &probe);
        for (uint32_t i = 0; i < ncover; i++) memset(covered + base + cover[i].offset, 1, cover[i].last - cover[i].offset + 1u);
    }
    if (c->layout == CLE_LAYOUT_FLAT32 && !add_sites(c, covered, map->stream)) return "a fixup inside translated code has no object base";
    for (uint32_t i = 0, before = 0; i < c->nfixup && c->layout != CLE_LAYOUT_FLAT32; i++) {
        const uint32_t at = cle_u32(c->fixup + 4 * i);
        if (!covered[at] && (c->layout != CLE_LAYOUT_REAL_MODE || !covered[at + 1])) continue;
        if (c->layout != CLE_LAYOUT_REAL_MODE) return "a fixup inside translated code has no target segment in the CLE file";
        stream_number(&map->stream[BARTFILE_FIXUPS], at + c->origin - before);
        before = at + c->origin;
    }
    if (!tiles) add_ranges(c, ir, &map->stream[BARTFILE_COVERS], owner);
    for (uint32_t at = 0, before = 0; at < c->size; at++) {
        if (!live[at]) continue;
        const uint32_t from = at;
        while (live[at]) at++;
        stream_number(&map->stream[BARTFILE_LIVE], from + c->origin - before);
        stream_number(&map->stream[BARTFILE_LIVE], at - from);
        before = at + c->origin;
    }

    BartfileHeader head = { .magic = BARTFILE_MAGIC, .format = BARTFILE_FORMAT, .program = c->program_crc, .firmware = FRINC_FIRMWARE,
                            .nsegment = c->layout != CLE_LAYOUT_REAL_MODE ? c->nsegment : 1, .nfunction = nfunction, .address = BARTFILE_ADDRESS, .bank = (uint32_t)bank };
    BartfileRow *row = calloc(head.nsegment, sizeof *row);
    row[0].size = c->origin + c->size;
    for (uint32_t i = 0, f = 0; i < c->nsegment; i++) {
        while (f < nfunction && ir_segment(ir, ir->block[first[f]].key) <= i) f++;
        row[i] = (BartfileRow){ cle_u32(c->segment + 4 * i), f };
    }
    BartfileDos dos = { .kind = (c->layout == CLE_LAYOUT_REAL_MODE ? BARTFILE_PARAGRAPH : c->layout == CLE_LAYOUT_FLAT32 ? BARTFILE_FLAT : BARTFILE_SELECTOR) | (map->timer_clock ? BARTFILE_TIMER_CLOCK : 0), .base = c->layout != CLE_LAYOUT_REAL_MODE ? 1 : ir->base, .nblock = map->nblock, .ninsn = map->ninsn };
    size_t total = sizeof head + sizeof dos + head.nsegment * sizeof *row + nfunction * sizeof *crc;
    for (int i = 0; i < BARTFILE_STREAMS; i++) total += dos.stream[i] = map->stream[i].size;
    const uint8_t even = 0;
    const size_t gap = total & 1;
    total += gap + bank;
    uint8_t *file = malloc(total), *w = file + sizeof head;
    head.size = (uint32_t)total;
    put(&w, &dos, sizeof dos);
    put(&w, row, head.nsegment * sizeof *row);
    put(&w, crc, nfunction * sizeof *crc);
    for (int i = 0; i < BARTFILE_STREAMS; i++) if (map->stream[i].size) put(&w, map->stream[i].data, map->stream[i].size);
    put(&w, &even, gap);
    put(&w, code, bank);
    memcpy(file, &head, sizeof head);
    head.crc = cle_crc32(0, file + BARTFILE_CRC_START, total - BARTFILE_CRC_START);
    memcpy(file, &head, sizeof head);
    *written = total;
    BartfileProgram back = { 0 };
    const char *why = bartfile_dos_read(file, total, &back);
    bartfile_dos_free(&back);
    if (why) return why;
    free(*out);
    *out = file;
    free(row);
    free(covered);
    free(live);
    free(cover);
    free(crc);
    free(code);
    return NULL;
}

static const char *build_direct_within(const struct cle_file *c, Ir *ir, uint8_t **out, long room, long spare, size_t *written, long *grown)
{
    static const char *const source[] = { "direct.S", "direct_help.c", "direct_pure.c", FRINC_RUNTIME "/aot_rt.c" };
    enum { SOURCES = sizeof source / sizeof *source };
    int *first = calloc(ir->nblock + 1, sizeof *first), *owner = calloc(ir->nblock + 1, sizeof *owner);
    uint8_t *start = calloc(ir->nblock + 1, 1);
    const uint32_t nfunction = (uint32_t)qgen_layout(ir, owner, start, first);
    if (!nfunction || nfunction > 0xffff) return "the number of functions is not valid";
    DirectMap map = { .timer_clock = timer_clock };
    const uint8_t **image = calloc(c->nsegment + 1, sizeof *image);
    for (uint32_t i = 0, at = 0; i < c->nsegment; at += cle_u32(c->segment + 4 * i++)) image[i] = c->image + at;
    const char *why = dry ? NULL : direct_emit(ir, image, owner, work, room, spare, &map);
    free(image);
    if (why) return why;
    if (!link_files()) return "cannot write into the working folder";

    char object[SOURCES][24];
    char *link[SOURCES + 16] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-nostdlib",
                                 "-Wl,-T,frinc.ld,--gc-sections,-e,enter,--no-relax", "-o", "frinc.elf" };
    int n = 7;
    for (int i = 0; i < SOURCES; i++) {
        snprintf(object[i], sizeof object[i], "direct%d.o", i);
        char *compile[40] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-Os", "-fno-strict-aliasing", "-g0", "-std=gnu17", "-w",
                              "-fno-jump-tables", "-ffunction-sections", "-fdata-sections", "-I", ".", "-I", FRINC_RUNTIME, "-c", (char *)source[i], "-o", object[i] };
        static char *const keep[] = { "-ffixed-a4", "-ffixed-a6", "-ffixed-a7", "-ffixed-t0", "-ffixed-t2", "-ffixed-t3", "-ffixed-t4", "-ffixed-t5", "-ffixed-t6" };
        if (i == 2) memcpy(compile + 19, keep, sizeof keep);
        start_job(compile);
        link[n++] = object[i];
    }
    if (finish()) return "the compiler failed";
    link[n++] = "frinc_bind.S";
    link[n++] = "-lgcc";
    start_job(link);
    if (finish()) return "the linker failed";
    char *copy[] = { "riscv32-esp-elf-objcopy", "-O", "binary", "-R", ".bodies", "-R", ".charge", "frinc.elf", "frinc.bin", NULL };
    char *sizes[] = { "riscv32-esp-elf-objcopy", "-O", "binary", "-j", ".bodies", "frinc.elf", "frinc.bodies", NULL };
    char *counts[] = { "riscv32-esp-elf-objcopy", "-O", "binary", "-j", ".charge", "frinc.elf", "frinc.charge", NULL };
    start_job(copy);
    start_job(sizes);
    if (timer_clock) start_job(counts);
    if (finish()) return "objcopy failed";
    if (dry) return NULL;

    char path[FILENAME_MAX];
    size_t bank, size;
    snprintf(path, sizeof path, "%s/frinc.bin", work);
    uint8_t *code = read_file(path, &bank);
    snprintf(path, sizeof path, "%s/frinc.bodies", work);
    uint8_t *body = read_file(path, &size);
    if (!code || !body || bank < 128 || bank > 0x7fffffff || size != 4 * ((size_t)map.nbody + 1)) return "cannot read the linked code";
    for (uint32_t i = 0; i < map.nbody; i++) stream_number(&map.stream[BARTFILE_BODY_SIZES], cle_u32(body + 4 * i + 4) - cle_u32(body + 4 * i));

    why = pack(c, ir, out, owner, first, nfunction, &map, code, bank, false, written);
    *grown = map.grown;
    free(body);
    free(start);
    free(owner);
    free(first);
    return why;
}

enum { UNITS = 16, BANK_MOST = 0x1c0000, SYMBOL_TABLE = 2 };

static bool function_sizes(const uint8_t *elf, size_t size, uint32_t *bytes, uint32_t nfunction)
{
    const uint32_t sections = size >= 52 ? cle_u32(elf + 32) : 0;
    const uint32_t nsection = sections ? elf[48] | (uint32_t)elf[49] << 8 : 0;
    if (!nsection || sections + 40ull * nsection > size) return false;
    for (const uint8_t *h = elf + sections; h < elf + sections + 40 * nsection; h += 40) {
        const uint32_t from = cle_u32(h + 16), length = cle_u32(h + 20), names = cle_u32(h + 24);
        if (cle_u32(h + 4) != SYMBOL_TABLE) continue;
        if (from + (uint64_t)length > size || names >= nsection) return false;
        const uint32_t text = cle_u32(elf + sections + 40 * names + 16);
        for (const uint8_t *s = elf + from; s + 16 <= elf + from + length; s += 16) {
            const uint64_t name = text + (uint64_t)cle_u32(s);
            unsigned f;
            if (name < size && memchr(elf + name, 0, size - name) && sscanf((const char *)elf + name, "aot_f%u", &f) == 1 && f < nfunction) bytes[f] = cle_u32(s + 8);
        }
        return true;
    }
    return false;
}

static const char *leave_out(uint8_t *left, uint32_t nfunction, size_t excess)
{
    char path[FILENAME_MAX];
    size_t size;
    uint8_t *elf = work_path(path, "frinc.elf") ? read_file(path, &size) : NULL;
    uint32_t *bytes = calloc(nfunction, sizeof *bytes);
    const char *why = elf && bytes && function_sizes(elf, size, bytes, nfunction) ? NULL : "cannot read the sizes of the functions";
    for (size_t saved = 0; !why && saved < excess;) {
        uint32_t largest = 0;
        for (uint32_t f = 1; f < nfunction; f++) if (bytes[f] > bytes[largest]) largest = f;
        if (!bytes[largest]) why = "the program does not fit into a Bank";
        saved += bytes[largest];
        bytes[largest] = 0;
        left[largest] = 1;
    }
    free(bytes);
    free(elf);
    return why;
}

static const char *build_compiled(const struct cle_file *c, Ir *ir, uint8_t **out, size_t *written)
{
    int *first = calloc(ir->nblock + 1, sizeof *first), *owner = calloc(ir->nblock + 1, sizeof *owner);
    uint8_t *start = calloc(ir->nblock + 1, 1);
    const uint32_t nfunction = (uint32_t)qgen_layout(ir, owner, start, first);
    if (!nfunction || nfunction > 0xffff) return "the number of functions is not valid";
    uint8_t *left = calloc(nfunction, 1);
    const uint8_t **image = calloc(c->nsegment + 1, sizeof *image);
    for (uint32_t i = 0, at = 0; i < c->nsegment; at += cle_u32(c->segment + 4 * i++)) image[i] = c->image + at;
    const char *why = dry ? NULL : compiled_emit(ir, image, owner, start, first, work);
    free(image);
    if (why) return why;
    if (!link_files()) return "cannot write into the working folder";

    char source[UNITS][16], object[UNITS + 2][16];
    char *link[UNITS + 16] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-nostdlib", "-Wl,-T,frinc.ld,--gc-sections,-e,enter", "-o", "frinc.elf", "tiles.S" };
    int n = 8;
    for (int i = 0; i < UNITS + 2; i++) {
        if (i < UNITS) snprintf(source[i], sizeof source[i], "aot_gen%d.c", i);
        snprintf(object[i], sizeof object[i], "frinc%d.o", i);
        char *compile[] = { "riscv32-esp-elf-gcc", (char *)target_flags[0], (char *)target_flags[1], "-Os", "-mcmodel=medany", "-fno-strict-aliasing", "-g0", "-std=gnu17", "-w",
                            "-ffunction-sections", "-fdata-sections", "-I", ".", "-I", FRINC_RUNTIME, "-DAOT_BANK", "-c", i < UNITS ? source[i] : i == UNITS ? "divide.c" : FRINC_RUNTIME "/aot_rt.c",
                            "-o", object[i], ir->segments && ir->addressing != IR_FLAT32 ? "-DAOT_SELECTORS" : NULL, NULL };
        start_job(compile);
        link[n++] = object[i];
    }
    if (finish()) return "the compiler failed";
    link[n++] = "frinc_bind.S";
    link[n++] = "-lgcc";
    char *copy[] = { "riscv32-esp-elf-objcopy", "-O", "binary", "frinc.elf", "frinc.bin", NULL };
    char path[FILENAME_MAX];
    if (!work_path(path, "frinc.bin")) return "the working folder is too long";
    for (;;) {
        DirectMap map = { 0 };
        size_t bank;
        if (!dry && (why = compiled_enter(ir, owner, start, first, left, work, &map))) return why;
        start_job(link);
        if (finish()) return "the linker failed";
        start_job(copy);
        if (finish()) return "objcopy failed";
        if (dry) return NULL;
        uint8_t *code = read_file(path, &bank);
        if (!code) return "cannot read the linked code";
        if (bank <= BANK_MOST) {
            uint32_t n_left = 0;
            for (uint32_t f = 0; f < nfunction; f++) n_left += left[f];
            if (n_left) fprintf(stderr, "frinc: %u of %u functions stay with the interpreter, the Bank is full\n", (unsigned)n_left, (unsigned)nfunction);
            why = pack(c, ir, out, owner, first, nfunction, &map, code, bank, true, written);
            break;
        }
        free(code);
        for (int i = 0; i < BARTFILE_STREAMS; i++) free(map.stream[i].data);
        if ((why = leave_out(left, nfunction, bank - BANK_MOST))) return why;
    }
    free(left);
    free(start);
    free(owner);
    free(first);
    return why;
}

enum { FAST_SHARE = 4 };

static const char *build_direct(const struct cle_file *c, Ir *ir, uint8_t **out, size_t *written, long times)
{
    const long most = times * (long)c->size;
    long grown = 0;
    const char *why = build_direct_within(c, ir, out, 0, 0, written, &grown);
    const long quick = (long)c->size / FAST_SHARE;
    for (long room = most - (long)*written; !why && !dry && room > 0; room = grown - ((long)*written - most)) {
        why = build_direct_within(c, ir, out, room < quick ? room : quick, room, written, &grown);
        if ((long)*written <= most) return why;
    }
    return why || dry || !grown ? why : build_direct_within(c, ir, out, 0, 0, written, &grown);
}

int frinc(int argc, char **argv)
{
    int status = cli_parse(&cli, argc, argv);
    if (status != CLI_CONTINUE) return status;
    double started = cli_clock();
    const bool direct = backend && !strcmp(backend, "direct");
    if (backend && !direct && strcmp(backend, "c")) return cli_fail(&cli, backend, "--backend takes c or direct");
    timer_clock = clock_name && !strcmp(clock_name, "timer");
    if (clock_name && !timer_clock && strcmp(clock_name, "counted")) return cli_fail(&cli, clock_name, "--clock takes counted or timer");
    if (timer_clock && !direct) return cli_fail(&cli, clock_name, "--clock=timer needs --backend=direct");
    if (jobs && (limit = atoi(jobs)) < 1) return cli_fail(&cli, jobs, "-j takes a number from 1");
    const int times = most ? atoi(most) : 2;
    if (times < 1) return cli_fail(&cli, most, "--most takes a number from 1");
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
    uint8_t *file = NULL;
    size_t written = 0;
    why = direct ? build_direct(&c, ir, &file, &written, times) : build_compiled(&c, ir, &file, &written);
    if (!why && !dry && !write_file(output, file, written)) why = "cannot write the Bartfile";
    free(file);
    ir_free(ir);
    free(data);
    if (why) return cli_fail(&cli, input[1], why);
    cli_report_elapsed(&cli, verbose, output, started);
    return 0;
}
