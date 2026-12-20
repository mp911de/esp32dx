#include "cle.h"
#include <stdlib.h>

int main(void)
{
    uint32_t size;
    while (fread(&size, sizeof(size), 1, stdin) == 1) {
        uint8_t *data = malloc(size ? size : 1);
        if (!data || fread(data, 1, size, stdin) != size) return 1;
        struct cle_file c = {0};
        if (cle_file_read(data, size, &c)) puts("rejected");
        else printf("%u %u %u %u %zu %zu %zu\n", c.origin, c.size, c.nfixup, c.nentry,
                    (size_t)c.image - (size_t)data, (size_t)c.fixup - (size_t)data,
                    (size_t)c.entry - (size_t)data);
        free(data);
    }
    return ferror(stdin) || ferror(stdout);
}
