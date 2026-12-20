#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cle.h"
#include "file.h"
#include "publish.h"

static uint32_t entry[8], nentry;

static int fail(const char *input, const char *what)
{
    fprintf(stderr, "clets: %s: %s\n", input, what);
    return 1;
}

static void add(uint32_t e)
{
    for (uint32_t i = 0; i < nentry; i++)
        if (entry[i] == e) return;
    entry[nentry++] = e;
}

static int ascending(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static int save(const char *path, uint32_t origin, const uint8_t *image, size_t size,
                const uint32_t *fixup, size_t nfixup)
{
    bool piped = !strcmp(path, "-");
    Publish p = { .file = stdout };
    if (!piped && !publish_open(&p, path)) return fail(path, "cannot open the output");
    int bad = cle_file_write(p.file, origin, image, (uint32_t)size, fixup, (uint32_t)nfixup, entry, nentry);
    if (piped ? !fclose(stdout) && !bad : publish_close(&p, !bad)) return 0;
    return fail(path, "cannot write the output");
}

static int usage(void)
{
    fprintf(stderr, "usage: clets IN -o OUT [--format com|exe]\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *input = NULL, *output = NULL, *format = NULL;
    for (int i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
        if (!strcmp(argv[i], "-o") && more && !output) output = argv[++i];
        else if (!strcmp(argv[i], "--format") && more && !format) format = argv[++i];
        else if (!input) input = argv[i];
        else return usage();
    }
    if (!input || !output || (format && strcmp(format, "com") && strcmp(format, "exe"))) return usage();
    size_t size;
    uint8_t *data = strcmp(input, "-") ? read_file(input, &size) : read_stream(stdin, &size);
    if (!data) return fail(input, "cannot read the input");
    if (format && !strcmp(format, "com")) {
        if (!size || size > 0xff00) return fail(input, "a flat COM file is 1..65280 bytes");
        add(0x100);
        return save(output, 0x100, data, size, NULL, 0);
    }
    if (format && (size < 2 || memcmp(data, "MZ", 2))) return fail(input, "expected an MZ file");
    const char *dot = strrchr(input, '.');
    unsigned base = !format && dot && !strcasecmp(dot, ".com") ? CLE_COM : 0;
    uint16_t roots[2];
    char error[CLE_ERROR], first[CLE_ERROR];

    if (!cle_driver(data, size, roots, error)) {
        add(roots[0]);
        add(roots[1]);
        return save(output, 0, data, size, NULL, 0);
    }
    static const unsigned attempt[] = { 0, CLE_SHORT_FINAL_PAGE, CLE_DOS_PRIMARY,
                                        CLE_SHORT_FINAL_PAGE | CLE_DOS_PRIMARY };
    struct cle_program program;
    for (int i = 0; i < 4; i++) {
        if (!cle_read(data, size, base | attempt[i], &program, error)) {
            struct cle_image *m = &program.image;
            uint32_t origin = program.mz ? 0 : 0x100, at = (m->cs * 16u + m->ip) & 0xfffff;
            if (at < origin || at - origin >= m->size || m->size > 0x100000)
                return fail(input, "entry outside the image");
            if (m->nfixup) qsort(m->fixup, m->nfixup, sizeof *m->fixup, ascending);
            for (size_t k = 0, from = 0; k < m->nfixup; from = m->fixup[k++] + 2u)
                if (m->fixup[k] < from || m->fixup[k] + 2ull > m->size)
                    return fail(input, "fixups overlap or lie outside the image");
            add((uint32_t)m->cs << 16 | m->ip);
            if (program.mz && !cle_driver(m->data, m->size, roots, error)) {
                add(roots[0]);
                add(roots[1]);
            }
            return save(output, origin, m->data, m->size, m->fixup, m->nfixup);
        }
        if (!i) memcpy(first, error, sizeof first);
    }
    return fail(input, first);
}
