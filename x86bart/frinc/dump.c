#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    for (uint32_t i = 0; i < c->nfixup; i++) printf("  %05x\n", (unsigned)cle_u32(c->fixup + 4 * i));
    printf("\nImage\n");
    print_image(c->image, c->size);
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
    const char *error = cle_file_read(data, size, &file);
    if (error) {
        status = cli_fail(&cli, input, error);
    } else {
        print_cle(&file, verbose);
        status = fflush(stdout) || ferror(stdout) ? cli_fail(&cli, input, "cannot write the output") : 0;
    }
    free(data);
    return status;
}
