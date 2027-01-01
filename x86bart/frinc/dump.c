#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bartfile-dos.h"
#include "cle.h"
#include "cli.h"
#include "file.h"

static void print_image(const uint8_t *image, uint32_t size)
{
    for (uint32_t at = 0; at < size; at += 16) {
        printf("  %05x ", (unsigned)at);
        for (uint32_t i = at; i < size && i < at + 16; i++) printf(" %02x", image[i]);
        putchar('\n');
    }
}

static void print_cle(const struct cle_file *c, bool verbose)
{
    printf("Program CRC-32: %08x\n", (unsigned)c->program_crc);
    if (c->layout != CLE_LAYOUT_REAL_MODE)
        printf("Number of segments: %u%s\n", (unsigned)c->nsegment, c->layout == CLE_LAYOUT_FLAT32 ? ", flat 32-bit" : "");
    else printf("Origin: 0x%x\n", (unsigned)c->origin);
    printf("Image size: %u\n", (unsigned)c->size);
    printf("Number of fixups: %u\n", (unsigned)c->nfixup);
    printf("Number of entries: %u\n", (unsigned)c->nentry);
    printf("\nEntries, segment:offset\n");
    for (uint32_t i = 0; i < c->nentry && c->layout == CLE_LAYOUT_FLAT32; i++) {
        const uint8_t *e = c->entry + 8 * (size_t)i;
        printf("  %04x:%08x\n", (unsigned)cle_u32(e), (unsigned)cle_u32(e + 4));
    }
    for (uint32_t i = 0; i < c->nentry && c->layout != CLE_LAYOUT_FLAT32; i++) {
        uint32_t e = cle_u32(c->entry + 4 * i);
        printf("  %04x:%04x\n", (unsigned)(e >> 16), (unsigned)(e & 0xffff));
    }
    if (c->layout != CLE_LAYOUT_REAL_MODE) printf("\nSegments, number and size\n");
    for (uint32_t i = 0; i < c->nsegment; i++)
        if (cle_u32(c->segment + 4 * i)) 
            printf("  %4u %*u\n", (unsigned)i + 1, c->layout == CLE_LAYOUT_FLAT32 ? 6 : 5, (unsigned)cle_u32(c->segment + 4 * i));
    if (!verbose) return;
    if (c->nfixup) printf("\nFixups, image offsets\n");
    for (uint32_t i = 0; i < c->nfixup; i++) {
        const uint8_t *fixup = c->fixup + (c->layout == CLE_LAYOUT_FLAT32 ? 8 : 4) * (size_t)i;
        printf("  %05x", (unsigned)cle_u32(fixup));
        if (c->layout == CLE_LAYOUT_FLAT32) printf(" object %u, %u bytes%s", (unsigned)CLE_SITE_TARGET(cle_u32(fixup + 4)), (unsigned)CLE_SITE_WIDTH(cle_u32(fixup + 4)), CLE_SITE_RELATIVE(cle_u32(fixup + 4)) ? ", relative" : "");
        putchar('\n');
    }
    printf("\nImage\n");
    print_image(c->image, c->size);
}

static void print_program(const BartfileProgram *p, bool verbose)
{
    static const char *const stream[BARTFILE_STREAMS] = {
        [BARTFILE_BODY_LENGTHS] = "Usual instruction lengths", [BARTFILE_BODY_SIZES] = "Sizes of shared routines",
        [BARTFILE_BODY_CONSTANTS] = "Constants of shared routines", [BARTFILE_EXPECTED] = "Usual length marks",
        [BARTFILE_LENGTHS] = "Other instruction lengths", [BARTFILE_STARTS] = "Block and function starts",
        [BARTFILE_COVERS] = "Further code ranges", [BARTFILE_FIXUPS] = "Fixups in code", [BARTFILE_TARGETS] = "Target segments of fixups",
        [BARTFILE_LIVE] = "Operands read from Guest memory" };
    static const char *const kind[BARTFILE_KINDS] = { "paragraph", "selector", "flat" };
    printf("Program CRC-32: %08x\n", (unsigned)p->head.program);
    printf("Firmware: %.*s\n", BARTFILE_FIRMWARE_SIZE, p->head.firmware);
    printf("Address kind: %s\n", kind[p->dos.kind]);
    printf("Clock: %s\n", p->timer_clock ? "timer" : "counted");
    if (p->dos.kind == BARTFILE_PARAGRAPH) printf("Load segment: %04x\n", (unsigned)p->dos.base);
    printf("Code range: %05x to %05x\n", (unsigned)p->low, (unsigned)p->high);
    printf("Number of functions: %u\n", (unsigned)p->head.nfunction);
    printf("Number of blocks: %u\n", (unsigned)p->dos.nblock);
    printf("Number of instructions: %u\n", (unsigned)p->dos.ninsn);
    printf("\nSegments, number, size and first function\n");
    for (uint32_t i = 0; i < p->head.nsegment; i++) printf("  %4u %6u %u\n", (unsigned)i + 1, (unsigned)cle_u32(p->row + 8 * i), (unsigned)cle_u32(p->row + 8 * i + 4));
    printf("\nBytes\n  %7u Header\n  %7u Function checksums\n", (unsigned)(p->crc - p->row + sizeof p->head + sizeof p->dos), 4 * (unsigned)p->head.nfunction);
    for (int i = 0; i < BARTFILE_STREAMS; i++) printf("  %7u %s\n", (unsigned)p->dos.stream[i], stream[i]);
    const uint32_t *w = p->word;
    printf("  %7u Bank header and jump table\n  %7u Code\n  %7u Shared routines\n  %7u Entry and exit code, loop versions, shared runs, built loop\n", (unsigned)w[BARTFILE_CODE],
           (unsigned)(w[BARTFILE_BODIES] - w[BARTFILE_CODE]), (unsigned)(w[BARTFILE_STUBS] - w[BARTFILE_BODIES]), (unsigned)(p->head.bank - w[BARTFILE_STUBS]));
    printf("  %7u Total\n", (unsigned)p->head.size);
    if (!verbose) return;
    printf("\nBlocks, segment:offset, Bank offset and function\n");
    BartfileWalk walk = bartfile_dos_walk(p);
    for (BartfileBlock b; bartfile_dos_next(p, &walk, &b);) {
        if (b.inner) continue;
        printf("  %04x:%0*x %06x %u%s\n", (unsigned)bartfile_dos_segment(p, b.key), p->dos.kind >= BARTFILE_FLAT ? 5 : 4, (unsigned)bartfile_dos_offset(p, b.key), (unsigned)b.bank, (unsigned)b.function,
               b.interpreted ? " interpreted" : "");
    }
    if (p->nfixup) printf("\nFixups, program offsets and target segments\n");
    BartfileReader r;
    const uint8_t *target = p->stream[BARTFILE_TARGETS];
    for (uint32_t at = bartfile_dos_fixup(p, 0, &r); bartfile_dos_fixups(&r, &at);) {
        uint32_t segment = 0;
        if (r.flat) {
            printf("  %05x object %u\n", (unsigned)at, (unsigned)r.n);
            continue;
        }
        for (unsigned shift = 0; p->head.nsegment > 1; shift += 7) {
            segment |= (uint32_t)(*target & 127) << shift;
            if (*target++ < 128) break;
        }
        printf("  %05x %u\n", (unsigned)at, (unsigned)segment + 1);
    }
}

int main(int argc, char **argv)
{
    const char *input = NULL;
    bool verbose = false;
    const CliOption option[] = { { "--verbose", NULL, &verbose }, { 0 } };
    const Cli cli = {
        .tool = "frinc-dump",
        .usage = "frinc-dump [options] FILE",
        .help = "Print what is in a CLE file or a Bartfile.\n\n"
                "  --verbose        print the bytes as well\n"
                "  --help           print this help\n",
        .option = option,
        .input = &input,
        .inputs = 1,
    };
    int status = cli_parse(&cli, argc, argv);
    if (status != CLI_CONTINUE) return status;
    size_t size;
    uint8_t *data = strcmp(input, "-") ? read_file(input, &size) : read_stream(stdin, &size);
    if (!data) return cli_fail(&cli, input, strerror(errno));
    struct cle_file file;
    BartfileProgram program = { 0 };
    const bool bart = size >= 4 && cle_u32(data) == BARTFILE_MAGIC;
    const char *error = bart ? bartfile_dos_read(data, size, &program) : cle_file_read(data, size, &file);
    if (error) {
        status = cli_fail(&cli, input, error);
    } else {
        if (bart) print_program(&program, verbose);
        else print_cle(&file, verbose);
        status = fflush(stdout) || ferror(stdout) ? cli_fail(&cli, input, "cannot write the output") : 0;
    }
    bartfile_dos_free(&program);
    free(data);
    return status;
}
