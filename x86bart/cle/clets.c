#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cle.h"
#include "cli.h"
#include "file.h"
#include "publish.h"

enum { ENTRIES = 512 };
static uint32_t entry[ENTRIES], nentry, program_crc;
static const char *input, *output, *format, *member;
static bool verbose;
static double started;

static const CliOption option[] = {
    { "-o", &output, NULL },
    { "--format", &format, NULL },
    { "--member", &member, NULL },
    { "-v", NULL, &verbose },
    { 0 },
};
static const Cli cli = {
    .tool = "clets",
    .usage = "clets [options] FILE",
    .help = "Read a Guest program and write its CLE file.\n"
            "Unpacks LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE,\n"
            "EXEPACK, SLR and ProPack. Reads the code segments of a Windows NE\n"
            "program and the 32-bit code objects of LE, W3, PMW1, the compressed\n"
            "LE of PMODE/W, and CauseWay 3P, compressed or not.\n"
            "\n"
            "  -o FILE          write the CLE file to FILE\n"
            "  --format KIND    take FILE as com, exe, driver, kernel, boot, le or rom,\n"
            "                   whatever its name.\n"
            "                   A driver is flat code that a program loads at offset 0.\n"
            "                   A DOS kernel is read only with --format kernel,\n"
            "                   IO.SYS only with --format boot.\n"
            "                   A DOS program that also holds LE, W3, PMW1 or 3P is\n"
            "                   read as a DOS program without --format le.\n"
            "  --member NAME    take the driver NAME out of a Dynamix resource file.\n"
            "                   NAME is CHUNK, or FILE:CHUNK in a RESOURCE volume.\n"
            "  -v               print how long it took and the file written\n"
            "  --help           print this help\n",
    .option = option,
    .input = &input,
    .inputs = 1,
};

static void add_entry(uint32_t e)
{
    for (uint32_t i = 0; i < nentry; i++)
        if (entry[i] == e) return;
    if (nentry < ENTRIES) entry[nentry++] = e;
}

static bool add_driver_entries(const uint8_t *data, size_t size, bool mz)
{
    uint32_t root[ENTRIES];
    char error[CLE_ERROR];
    const int roots = cle_driver(data, size, mz, root, ENTRIES, error);
    for (int i = 0; i < roots; i++) add_entry(root[i]);
    return roots > 0;
}

static int ascending(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static int write_cle(uint32_t origin, const uint8_t *image, size_t size, const uint32_t *fixup, size_t nfixup,
                     const uint32_t *list, uint32_t nlist, enum cle_layout layout, const uint32_t *segment, uint32_t nsegment)
{
    bool piped = !strcmp(output, "-");
    Publish p = { .file = stdout };
    if (!piped && !publish_open(&p, output)) return cli_fail(&cli, output, "cannot open the output");
    int bad = cle_file_write(p.file, origin, image, (uint32_t)size, fixup, (uint32_t)nfixup, list, nlist,
                             program_crc, layout, segment, nsegment);
    if (!(piped ? !fclose(stdout) && !bad : publish_close(&p, !bad)))
        return cli_fail(&cli, output, "cannot write the output");
    cli_report_elapsed(&cli, verbose, output, started);
    return 0;
}

static int save(uint32_t origin, const uint8_t *image, size_t size, const uint32_t *fixup, size_t nfixup)
{
    return write_cle(origin, image, size, fixup, nfixup, entry, nentry, CLE_LAYOUT_REAL_MODE, NULL, 0);
}

static int save_segments(const struct cle_segments *s)
{
    return write_cle(0, s->image, s->size, s->fixup, s->nfixup, s->entry, s->nentry, s->layout, s->segment, s->nsegment);
}

static int convert(int argc, char **argv)
{
    input = output = format = member = NULL;
    verbose = false;
    nentry = 0;
    int status = cli_parse(&cli, argc, argv);
    if (status != CLI_CONTINUE) return status;
    started = cli_clock();
    if (format && strcmp(format, "com") && strcmp(format, "exe") && strcmp(format, "driver") && strcmp(format, "kernel") && strcmp(format, "boot") && strcmp(format, "le") && strcmp(format, "rom"))
        return cli_fail(&cli, input, "--format takes com, exe, driver, kernel, boot, le or rom");
    char name[FILENAME_MAX];
    if (!output) {
        if (!strcmp(input, "-")) return cli_fail(&cli, input, "standard input needs -o");
        if (!cli_output_name(name, sizeof name, input, false, ".cle")) return cli_fail(&cli, input, "no output name, use -o");
        output = name;
    }
    size_t size;
    uint8_t *data = strcmp(input, "-") ? read_file(input, &size) : read_stream(stdin, &size);
    if (!data) return cli_fail(&cli, input, "cannot read the input");
    char error[CLE_ERROR], first[CLE_ERROR];
    if (member && cle_dynamix(data, size, member, &data, &size, error)) return cli_fail(&cli, input, error);
    program_crc = cle_crc32(0, data, size);
    if (member || (format && !strcmp(format, "driver"))) {
        if (!size || size > 0x10000) return cli_fail(&cli, input, "a driver is 1..65536 bytes");
        add_entry(0);
        nentry += cle_flat(data, size, entry + 1, ENTRIES - 1);
        return save(0, data, size, NULL, 0);
    }
    if (format && !strcmp(format, "com")) {
        if (!size || size > 0xff00) return cli_fail(&cli, input, "a flat COM file is 1..65280 bytes");
        add_entry(0x100);
        return save(0x100, data, size, NULL, 0);
    }
    if (format && (!strcmp(format, "rom") || !strcmp(format, "boot"))) {
        size_t from;
        const int roots = (*format == 'b' ? cle_boot : cle_rom)(data, size, &from, entry, ENTRIES, error);
        if (roots < 0) return cli_fail(&cli, input, error);
        nentry = (uint32_t)roots;
        return save(0, data + from, size - from, NULL, 0);
    }
    if (format && !strcmp(format, "kernel")) {
        uint16_t origin, start;
        if (cle_kernel(data, size, &origin, &start, error)) return cli_fail(&cli, input, error);
        add_entry(start);
        return save(origin, data, size, NULL, 0);
    }
    struct cle_segments segments;
    const uint8_t *header = size >= 64 && !memcmp(data, "MZ", 2) && cle_u32(data + 60) <= size - 2
                                ? data + cle_u32(data + 60) : NULL;
    bool is_ne = header && !memcmp(header, "NE", 2);
    bool is_le = format ? !strcmp(format, "le") : !header && size >= 2 && !memcmp(data, "LE", 2);
    if (is_le || (!format && is_ne)) {
        if ((is_le ? cle_le : cle_read_ne)(data, size, &segments, error)) return cli_fail(&cli, input, error);
        return save_segments(&segments);
    }
    if (format && (size < 2 || memcmp(data, "MZ", 2))) return cli_fail(&cli, input, "expected an MZ file");
    const char *dot = strrchr(input, '.');
    unsigned base = !format && dot && !strcasecmp(dot, ".com") ? CLE_COM : 0;
    if (!base && size <= 0x10000 && add_driver_entries(data, size, false)) return save(0, data, size, NULL, 0);
    if (!format && dot && !strcasecmp(dot, ".exe")) base = CLE_COM;
    enum attempt { STRICT, SHORT_FINAL_PAGE, DOS_PRIMARY, SHORT_DOS_PRIMARY, ATTEMPTS };
    static const unsigned flags[ATTEMPTS] = {
        [SHORT_FINAL_PAGE] = CLE_SHORT_FINAL_PAGE,
        [DOS_PRIMARY] = CLE_DOS_PRIMARY,
        [SHORT_DOS_PRIMARY] = CLE_SHORT_FINAL_PAGE | CLE_DOS_PRIMARY,
    };
    struct cle_program program;
    for (enum attempt attempt = STRICT; attempt < ATTEMPTS; attempt++) {
        if (!cle_read(data, size, base | flags[attempt], &program, error)) {
            struct cle_image *m = &program.image;
            uint32_t origin = program.mz ? 0 : 0x100, at = (m->cs * 16u + m->ip) & 0xfffff;
            if (at < origin || at - origin >= m->size || m->size > 0x100000)
                return cli_fail(&cli, input, "entry outside the image");
            if (m->nfixup) qsort(m->fixup, m->nfixup, sizeof *m->fixup, ascending);
            for (size_t k = 0, from = 0; k < m->nfixup; from = m->fixup[k++] + 2u)
                if (m->fixup[k] < from || m->fixup[k] + 2ull > m->size)
                    return cli_fail(&cli, input, "fixups overlap or lie outside the image");
            add_entry((uint32_t)m->cs << 16 | m->ip);
            if (program.mz) add_driver_entries(m->data, m->size, true);
            return save(origin, m->data, m->size, m->fixup, m->nfixup);
        }
        if (attempt == STRICT) memcpy(first, error, sizeof first);
    }
    return cli_fail(&cli, input, first);
}

int main(int argc, char **argv)
{
    return argc == 2 && !strcmp(argv[1], "each") ? cli_batch(argv[0], convert) : convert(argc, argv);
}
