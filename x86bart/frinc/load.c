#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cle.h"
#include "file.h"
#include "load.h"

#define BASE 0x2000

static int fail(const char *path, const char *what)
{
    fprintf(stderr, "frinc: %s: %s\n", path, what);
    return 1;
}

static int named_com(const char *path)
{
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    const char *dot = strrchr(name, '.');
    return dot && dot != name && (!strcasecmp(dot, ".com") || !strcasecmp(dot, ".exe"));
}

int export_loaded_image(const char *input, const char *image_path, const char *layout_path, int nflag, char **flag)
{
    unsigned flags = named_com(input) ? CLE_COM : 0;
    for (int i = 0; i < nflag; i++) {
        if (!strcmp(flag[i], "--short-final-page")) flags |= CLE_SHORT_FINAL_PAGE;
        else if (!strcmp(flag[i], "--dos-primary")) flags |= CLE_DOS_PRIMARY;
        else return fail(flag[i], "unknown option");
    }
    size_t size;
    uint8_t *data = read_file(input, &size);
    if (!data) return fail(input, strerror(errno));
    struct cle_program program;
    struct cle_start start;
    char error[CLE_ERROR];
    int status = 1;
    int rejected = cle_read(data, size, flags, &program, error) || cle_place(&program, BASE, &start, error);
    if (program.short_by)
        fprintf(stderr, "MZ final page short by %zu bytes, translating through EOF\n", program.short_by);
    if (program.trailing)
        fprintf(stderr, "MZ root ends at %zu, %zu trailing bytes excluded\n", program.root_end, program.trailing);
    if (rejected) {
        fail(input, error);
    } else {
        FILE *f = write_file(image_path, program.image.data, program.image.size) ? fopen(layout_path, "w") : NULL;
        if (f) {
            fprintf(f, "lo %x\nentry %x %x\n", (unsigned)start.lo, start.cs, start.ip);
            for (size_t i = 0; i < program.image.nfixup; i++) fprintf(f, "%x\n", (unsigned)program.image.fixup[i]);
            status = ferror(f) != 0;
            if (fclose(f)) status = 1;
        }
        if (status) fail(input, "cannot write the output");
    }
    cle_free(&program);
    free(data);
    return status;
}

int print_driver_entries(const char *input, bool mz)
{
    size_t size;
    uint8_t *data = read_file(input, &size);
    if (!data) return fail(input, strerror(errno));
    enum { ENTRIES = 0x10000 / 18 * 2 + 2 };
    uint32_t roots[ENTRIES];
    char error[CLE_ERROR];
    const int count = cle_driver(data, size, mz, roots, ENTRIES, error);
    const int status = count < 0 ? fail(input, error) : 0;
    for (int i = 0; i < count; i++) printf("%x%c", roots[i], i + 1 < count ? ' ' : '\n');
    free(data);
    return status;
}

int print_members(const char *input)
{
    size_t size;
    uint8_t *data = read_file(input, &size);
    if (!data) return fail(input, strerror(errno));
    struct cle_member member;
    for (size_t from = 0; cle_next_member(data, size, from, &member); from = member.offset + 1)
        printf("%zu %zu %u %u %u\n", member.offset, member.size, member.cs, member.ip, member.nfixup);
    free(data);
    return 0;
}
