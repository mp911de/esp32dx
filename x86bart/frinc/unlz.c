#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "container.h"
#include "file.h"
#include "unlz.h"

static int fail(const char *path, const char *what)
{
    fprintf(stderr, "frinc unlz: %s: %s\n", path, what);
    return 1;
}

int unlz(const char *input, const char *image_path, const char *relocation_path)
{
    size_t size;
    uint8_t *data = read_file(input, &size);
    if (!data) return fail(input, strerror(errno));
    struct bc_image image;
    uint16_t stack[2];
    char error[BC_ERROR];
    int status = 1;
    if (bc_lzexe(data, size, &image, stack, error)) {
        fail(input, error);
    } else {
        FILE *r = write_file(image_path, image.data, image.size) ? fopen(relocation_path, "w") : NULL;
        bool written = r;
        if (r) {
            fprintf(r, "entry %x %x\nstack %x %x\n", image.cs, image.ip, stack[0], stack[1]);
            for (size_t i = 0; i < image.nfixup; i++)
                fprintf(r, "%x %x\n", image.fixup[i] >> 4, image.fixup[i] & 0xf);
            written = !ferror(r);
            if (fclose(r)) written = false;
        }
        if (written) {
            fprintf(stderr, "unpacked %zx bytes, %zu relocations, entry %x:%x stack %x:%x\n",
                    image.size, image.nfixup, image.cs, image.ip, stack[0], stack[1]);
            status = 0;
        } else {
            fail(input, "cannot write the output");
        }
    }
    bc_image_free(&image);
    free(data);
    return status;
}
