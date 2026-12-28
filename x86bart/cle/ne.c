#include <stdlib.h>
#include <string.h>
#include "cle.h"
#include <stdbool.h>
#include "internal.h"

enum { NE_DATA = 1, NE_ITERATED = 8, NE_RELOCATIONS = 0x100, NE_HUGE = 0x2000, NE_MOVABLE = 0xff, NE_END = 0xffff };

static int fail(struct cle_segments *n, char error[CLE_ERROR], const char *reason)
{
    cle_segments_free(n);
    snprintf(error, CLE_ERROR, "%s", reason);
    return 1;
}

static int append(uint32_t **list, uint32_t *count, uint32_t value)
{
    if (!(*count & (*count + 1))) {
        uint32_t *more = realloc(*list, (2 * (size_t)*count + 2) * sizeof **list);
        if (!more) return 1;
        *list = more;
    }
    (*list)[(*count)++] = value;
    return 0;
}

static int ascending(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static uint32_t sort_and_deduplicate(uint32_t *list, uint32_t count)
{
    if (!count) return 0;
    qsort(list, count, sizeof *list, ascending);
    uint32_t kept = 1;
    for (uint32_t i = 1; i < count; i++)
        if (list[i] != list[kept - 1]) list[kept++] = list[i];
    return kept;
}

static const uint8_t *entry_by_ordinal(const uint8_t *table, size_t size, unsigned ordinal, unsigned *segment)
{
    for (size_t at = 0, number = 1; at + 2 <= size && table[at];) {
        unsigned count = table[at], kind = table[at + 1], each = kind == NE_MOVABLE ? 6 : kind ? 3 : 0;
        at += 2;
        if (at + (size_t)count * each > size) return NULL;
        if (kind && ordinal >= number && ordinal < number + count) {
            const uint8_t *row = table + at + (ordinal - number) * each;
            *segment = kind == NE_MOVABLE ? row[3] : kind;
            return row + (kind == NE_MOVABLE ? 4 : 1);
        }
        number += count;
        at += (size_t)count * each;
    }
    return NULL;
}

int cle_read_ne(const uint8_t *data, size_t size, struct cle_segments *out, char error[CLE_ERROR])
{
    struct cle_segments n = { .layout = CLE_LAYOUT_SEGMENTS16 };
    if (size < 64 || memcmp(data, "MZ", 2)) return fail(&n, error, "expected an NE program");
    size_t ne = cle_u32(data + 60);
    if (ne > size || size - ne < 64 || memcmp(data + ne, "NE", 2)) return fail(&n, error, "expected an NE program");
    const uint8_t *h = data + ne;
    unsigned count = cle_u16(h + 28), shift = cle_u16(h + 50);
    size_t rows = ne + cle_u16(h + 34), entries = ne + cle_u16(h + 4), entries_size = cle_u16(h + 6);
    if (shift > 15 || rows + 8 * (size_t)count > size || entries + entries_size > size)
        return fail(&n, error, "NE header points outside the file");
    n.segment = calloc(count + 1u, sizeof *n.segment);
    if (!n.segment) return fail(&n, error, "out of memory");
    n.nsegment = count;
    uint32_t *target = NULL, ntarget = 0;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *row = data + rows + 8 * i;
        unsigned flags = cle_u16(row + 4);
        size_t at = (size_t)cle_u16(row) << shift, length = cle_u16(row + 2) ? cle_u16(row + 2) : 0x10000;
        if (flags & (NE_DATA | NE_ITERATED | NE_HUGE) || !at) continue;
        if (at > size || size - at < length) return free(target), fail(&n, error, "NE segment outside the file");
        const uint8_t *image = data + at, *table = image + length;
        size_t room = cle_u16(row + 6) ? cle_u16(row + 6) : 0x10000;
        if (room < length) room = length;
        unsigned records = 0;
        if (flags & NE_RELOCATIONS) {
            if (size - at - length < 2 || (size - at - length - 2) / 8 < cle_u16(table))
                return free(target), fail(&n, error, "NE relocations outside the file");
            records = cle_u16(table);
        }
        uint32_t fixups = n.nfixup, targets = ntarget;
        enum { ACCEPTED, REJECTED, OUT_OF_MEMORY } state = ACCEPTED;
        for (unsigned k = 0; k < records && state == ACCEPTED; k++) {
            const uint8_t *r = table + 2 + 8 * k;
            unsigned kind = r[0], to = r[1] & 3, pos = cle_u16(r + 2);
            unsigned width = to == 3 ? (cle_u16(r + 4) < 5 ? 3 : 2) : kind == 0 ? 1 : kind == 3 ? 4 : 2;
            bool once = to == 3 || r[1] & 4 || kind == 0;
            if (to != 3 && kind != 0 && kind != 2 && kind != 3 && kind != 5) state = REJECTED;
            for (unsigned steps = 0; state == ACCEPTED && pos != NE_END; steps++) {
                if (pos + width > room || steps >= room) state = REJECTED;
                for (unsigned b = 0; state == ACCEPTED && b < width && pos + b < length; b++)
                    if (append(&n.fixup, &n.nfixup, n.size + pos + b)) state = OUT_OF_MEMORY;
                if (once) break;
                if (state == ACCEPTED) pos = (pos < length ? image[pos] : 0) | (pos + 1 < length ? image[pos + 1] : 0) << 8;
            }
            if (to || kind != 3) continue;
            unsigned segment = r[4];
            const uint8_t *offset = r + 6;
            if (segment == NE_MOVABLE) offset = entry_by_ordinal(data + entries, entries_size, cle_u16(r + 6), &segment);
            if (offset && segment && append(&target, &ntarget, segment << 16 | cle_u16(offset))) state = OUT_OF_MEMORY;
        }
        uint8_t *more = state == ACCEPTED ? realloc(n.image, n.size + length) : NULL;
        if (state == ACCEPTED && !more) state = OUT_OF_MEMORY;
        if (state == OUT_OF_MEMORY) return free(target), fail(&n, error, "out of memory");
        if (state == REJECTED) {
            n.nfixup = fixups;
            ntarget = targets;
            continue;
        }
        n.image = more;
        memcpy(more + n.size, image, length);
        n.segment[i] = (uint32_t)length;
        n.size += (uint32_t)length;
    }
    if (!n.size) return free(target), fail(&n, error, "NE program has no code segment that can be read");
    for (uint32_t i = 0; i < ntarget; i++)
        if (target[i] >> 16 <= count && (target[i] & 0xffff) < n.segment[(target[i] >> 16) - 1] &&
            append(&n.entry, &n.nentry, target[i]))
            return free(target), fail(&n, error, "out of memory");
    free(target);
    for (size_t at = 0; at + 2 <= entries_size && data[entries + at];) {
        const uint8_t *bundle = data + entries + at;
        unsigned members = bundle[0], kind = bundle[1], each = kind == NE_MOVABLE ? 6 : kind ? 3 : 0;
        at += 2 + (size_t)members * each;
        if (at > entries_size) return fail(&n, error, "NE entry table is cut off");
        for (unsigned k = 0; kind && k < members; k++) {
            const uint8_t *row = bundle + 2 + k * each;
            unsigned segment = kind == NE_MOVABLE ? row[3] : kind, offset = cle_u16(row + (kind == NE_MOVABLE ? 4 : 1));
            if (!segment || segment > count || offset >= n.segment[segment - 1]) continue;
            uint32_t start = 0;
            for (unsigned i = 0; i + 1 < segment; i++) start += n.segment[i];
            const uint8_t *code = n.image + start + offset;
            bool prolog = n.segment[segment - 1] - offset >= 3 && code[2] == 0x90 &&
                          ((code[0] == 0x1e && code[1] == 0x58) || (code[0] == 0x8c && code[1] == 0xd8));
            for (unsigned b = 0; prolog && b < 3; b++)
                if (append(&n.fixup, &n.nfixup, start + offset + b)) return fail(&n, error, "out of memory");
            if (append(&n.entry, &n.nentry, segment << 16 | offset)) return fail(&n, error, "out of memory");
        }
    }
    unsigned cs = cle_u16(h + 22), ip = cle_u16(h + 20);
    if (cs && cs <= count && ip < n.segment[cs - 1] && append(&n.entry, &n.nentry, cs << 16 | ip))
        return fail(&n, error, "out of memory");
    n.nfixup = sort_and_deduplicate(n.fixup, n.nfixup);
    n.nentry = sort_and_deduplicate(n.entry, n.nentry);
    if (!n.nentry) return fail(&n, error, "NE program has no entry in a code segment");
    *out = n;
    return 0;
}

void cle_segments_free(struct cle_segments *n)
{
    free(n->image);
    free(n->segment);
    free(n->fixup);
    free(n->entry);
    *n = (struct cle_segments){ 0 };
}
