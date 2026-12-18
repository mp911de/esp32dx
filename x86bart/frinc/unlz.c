#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unlz.h"

#define IMAGE_LIMIT 0x100000u
#define RELOCATION_LIMIT 0x10000u
#define RELOCATION_TABLE 0x158u

typedef struct {
    const uint8_t *data;
    size_t size, at;
    unsigned word, left;
    bool short_read;
} Stream;

typedef struct {
    uint32_t segment, offset;
} Relocation;

static unsigned byte(Stream *s)
{
    if (s->at >= s->size) { s->short_read = true; return 0; }
    return s->data[s->at++];
}

static unsigned word(Stream *s)
{
    unsigned low = byte(s);
    return low | byte(s) << 8;
}

static void load(Stream *s)
{
    s->word = word(s);
    s->left = 16;
}

static unsigned bit(Stream *s)
{
    unsigned value = s->word & 1;
    s->word >>= 1;
    if (!--s->left) load(s);
    return value;
}

static unsigned at16(const uint8_t *data, size_t at)
{
    return data[at] | (unsigned)data[at + 1] << 8;
}

static const char *relocations(const uint8_t *module, size_t size, size_t header, Relocation *list, size_t *count)
{
    Stream s = { .data = module, .size = size, .at = header + RELOCATION_TABLE };
    uint32_t segment = 0, offset = 0;
    *count = 0;
    for (;;) {
        unsigned span = byte(&s);
        if (!span) {
            span = word(&s);
            if (s.short_read) return "truncated relocation table";
            if (!span) {
                segment += 0xfff;
                if (segment > 0xffff) return "relocation segment out of range";
                continue;
            }
            if (span == 1) return NULL;
        }
        if (s.short_read) return "truncated relocation table";
        offset += span;
        segment += (offset & ~0xfu) >> 4;
        offset &= 0xf;
        if (segment > 0xffff || *count == RELOCATION_LIMIT) return "relocation table out of range";
        list[(*count)++] = (Relocation){ segment, offset };
    }
}

static const char *expand(const uint8_t *module, size_t size, uint8_t *out, size_t *length)
{
    Stream s = { .data = module, .size = size };
    size_t n = 0;
    load(&s);
    for (;;) {
        if (s.short_read) return "truncated compressed stream";
        unsigned run;
        int span;
        if (bit(&s)) {
            unsigned literal = byte(&s);
            if (s.short_read) return "truncated compressed stream";
            if (n == IMAGE_LIMIT) return "image too large";
            out[n++] = (uint8_t)literal;
            continue;
        }
        if (!bit(&s)) {
            run = bit(&s) * 2;
            run += bit(&s);
            run += 2;
            span = (int)byte(&s) - 0x100;
        } else {
            unsigned low = byte(&s), high = byte(&s);
            span = (int)(low | (high & ~7u) << 5 | 0xe000) - 0x10000;
            run = (high & 7) + 2;
            if (run == 2) {
                run = byte(&s);
                if (s.short_read) return "truncated compressed stream";
                if (!run) break;
                if (run == 1) continue;
                run++;
            }
        }
        if (s.short_read) return "truncated compressed stream";
        if ((size_t)-span > n) return "match distance before the start";
        if (run > IMAGE_LIMIT - n) return "image too large";
        for (unsigned i = 0; i < run; i++, n++) out[n] = out[n - (size_t)-span];
    }
    *length = n;
    return NULL;
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *data = NULL;
    size_t length = 0, got;
    do {
        data = realloc(data, length + 65536);
        if (!data) abort();
        got = fread(data + length, 1, 65536, f);
        length += got;
    } while (got && length < 16 * IMAGE_LIMIT);
    bool broken = ferror(f) || got;
    fclose(f);
    if (broken) { free(data); errno = EIO; return NULL; }
    *size = length;
    return data;
}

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
    uint8_t *out = malloc(IMAGE_LIMIT);
    Relocation *list = malloc(RELOCATION_LIMIT * sizeof *list);
    if (!out || !list) abort();
    const char *error = NULL;
    size_t length = 0, count = 0, module = 0, header = 0;
    unsigned entry_ip = 0, entry_cs = 0, stack_sp = 0, stack_ss = 0;
    if (size < 32 || memcmp(data, "MZ", 2) || memcmp(data + 28, "LZ91", 4)) error = "not an LZEXE 0.91 executable";
    if (!error) {
        module = (size_t)at16(data, 8) * 16;
        header = (size_t)at16(data, 22) * 16;
        if (module >= size || header + 16 > size - module) error = "header outside the file";
    }
    if (!error) {
        const uint8_t *m = data + module;
        entry_ip = at16(m, header);
        entry_cs = at16(m, header + 2);
        stack_sp = at16(m, header + 4);
        stack_ss = at16(m, header + 6);
        error = relocations(m, size - module, header, list, &count);
        if (!error) error = expand(m, size - module, out, &length);
    }
    int status = 1;
    if (!error) {
        FILE *f = fopen(image_path, "wb");
        bool written = f && fwrite(out, 1, length, f) == length;
        if (f && fclose(f)) written = false;
        FILE *r = written ? fopen(relocation_path, "w") : NULL;
        if (r) {
            fprintf(r, "entry %x %x\nstack %x %x\n", entry_cs, entry_ip, stack_ss, stack_sp);
            for (size_t i = 0; i < count; i++) fprintf(r, "%x %x\n", list[i].segment, list[i].offset);
            written = !ferror(r);
            if (fclose(r)) written = false;
        }
        if (written && r) {
            fprintf(stderr, "unpacked %zx bytes, %zu relocations, entry %x:%x stack %x:%x\n",
                    length, count, entry_cs, entry_ip, stack_ss, stack_sp);
            status = 0;
        } else {
            fail(input, "cannot write the output");
        }
    } else {
        fail(input, error);
    }
    free(list);
    free(out);
    free(data);
    return status;
}
