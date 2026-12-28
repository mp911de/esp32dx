#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "cle.h"
#include "file.h"

enum { CUT_RECORD, CUT_INSIDE, FLIP_HEADER, FLIP_CRC, FLIP_TABLE, FLIP_IMAGE, APPEND, APPEND_SIGNED, KINDS };
static const char *const name[] = { "cut at a record boundary", "cut inside a record", "one bit in the header",
    "one bit in the checksum", "one bit in a table", "one bit in the image", "bytes appended", "own checksum appended" };
static unsigned long tried[KINDS], taken[KINDS];
static uint32_t random_state = 1;

static uint32_t rnd(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void attempt(int kind, const uint8_t *data, size_t size, const char *path, size_t where)
{
    struct cle_file c;
    tried[kind]++;
    if (cle_file_read(data, size, &c)) return;
    if (!taken[kind]++) printf("first accepted: %s, %s at %zu\n", name[kind], path, where);
}

int main(int argc, char **argv)
{
    enum { FUZZ, PRINT_SEEDS } mode = argc > 1 && !strcmp(argv[1], "--seeds") ? PRINT_SEEDS : FUZZ;
    if (mode == PRINT_SEEDS) { argc--; argv++; }
    if (argc > 2 && !strcmp(argv[1], "--seed")) {
        random_state = strtoul(argv[2], NULL, 10);
        argc -= 2;
        argv += 2;
    }
    for (int a = 1; a < argc; a++) {
        size_t n;
        uint8_t *d = read_file(argv[a], &n);
        if (!d || !(d = realloc(d, n + 64))) return 1;
        struct cle_file c;
        const char *reason = cle_file_read(d, n, &c);
        if (reason) return printf("%s: %s\n", argv[a], reason), 1;
        size_t table = CLE_HEADER + c.size;
        if (mode == PRINT_SEEDS) {
            printf("%u\n", random_state);
            size_t skipped_draws = 200 + (n > 4096 ? 8 * (n - CLE_HEADER - 4) : 0);
            for (size_t i = 0; i < skipped_draws; i++) rnd();
            free(d);
            continue;
        }
        for (size_t i = 0; i <= CLE_HEADER; i += 4) attempt(CUT_RECORD, d, i, argv[a], i);
        for (size_t i = table; i < n; i += 4) attempt(CUT_RECORD, d, i, argv[a], i);
        for (int i = 0; i < 200; i++) {
            size_t at = rnd() % n;
            if (at > CLE_HEADER && (at < table || (at - table) & 3)) attempt(CUT_INSIDE, d, at, argv[a], at);
        }
        for (size_t i = 1; i < CLE_HEADER; i++)
            if (i & 3) attempt(CUT_INSIDE, d, i, argv[a], i);
        for (size_t bit = 0; bit < 8 * n; bit++) {
            size_t at = bit / 8;
            int kind = at < CLE_HEADER ? FLIP_HEADER : at < table ? FLIP_IMAGE : at < n - 4 ? FLIP_TABLE : FLIP_CRC;
            if (kind == FLIP_IMAGE && n > 4096 && rnd() % (8 * n / 2000 + 1)) continue;
            if (kind == FLIP_TABLE && n > 4096 && rnd() % (8 * (n - table) / 2000 + 1)) continue;
            d[at] ^= (uint8_t)(1 << bit % 8);
            attempt(kind, d, n, argv[a], bit);
            d[at] ^= (uint8_t)(1 << bit % 8);
        }
        for (int fill = 0; fill < 256; fill += 255)
            for (size_t e = 1; e <= 32; e++) {
                memset(d + n, fill, e);
                attempt(APPEND, d, n + e, argv[a], e);
            }
        memcpy(d + n, "\x1c\xdf\x44\x21", 4);
        attempt(APPEND_SIGNED, d, n + 4, argv[a], 4);
        free(d);
    }
    if (mode == PRINT_SEEDS) return argc < 2;
    unsigned long all = 0;
    for (int k = 0; k < KINDS; k++) {
        printf("%-26s accepted %lu of %lu\n", name[k], taken[k], tried[k]);
        all += taken[k];
    }
    printf("%d files\n", argc - 1);
    return all || argc < 2;
}
