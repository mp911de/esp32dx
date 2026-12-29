#include <stdbool.h>
#include <strings.h>
#include "internal.h"

enum { NAME = 13, VOLUME = NAME + 4, CHUNK = 8, PACKED = 5, STORED = 0, LZW = 2, CLEAR = 256, WIDEST = 12 };

static bool volume_file(const uint8_t **data, size_t *size, const char *name, size_t length)
{
    for (size_t at = 0; *size - at >= VOLUME;) {
        const char *here = (const char *)*data + at;
        const uint32_t bytes = cle_u32(*data + at + NAME);
        if (bytes > *size - at - VOLUME) return false;
        if (length < NAME && !here[length] && !strncasecmp(here, name, length)) {
            *data += at + VOLUME;
            *size = bytes;
            return true;
        }
        at += VOLUME + (size_t)bytes;
    }
    return false;
}

static bool unpack(const uint8_t *data, size_t size, uint8_t *out, size_t want)
{
    uint16_t before[1 << WIDEST];
    uint8_t last[1 << WIDEST], text[1 << WIDEST];
    unsigned next = CLEAR + 1, bits = 9, group = 0;
    int previous = -1;
    size_t done = 0;
    uint8_t head = 0;
    for (unsigned i = 0; i < CLEAR; i++) last[i] = (uint8_t)i;
    for (size_t at = 0; done < want;) {
        unsigned code = 0, n = 0;
        if (at + bits > size * 8) return false;
        for (unsigned i = 0; i < bits; i++, at++) code |= (unsigned)(data[at >> 3] >> (at & 7) & 1) << i;
        group = (group + bits) % (bits * 8);
        if (code == CLEAR) {
            if (group) at += bits * 8 - group;
            next = CLEAR + 1;
            bits = 9;
            group = 0;
            previous = -1;
            continue;
        }
        if (code > next || (code == next && previous < 0)) return false;
        unsigned from = code;
        if (code == next) {
            text[n++] = head;
            from = (unsigned)previous;
        }
        for (; from > CLEAR; from = before[from]) text[n++] = last[from];
        head = text[n++] = last[from];
        if (n > want - done) return false;
        for (unsigned i = n; i;) out[done++] = text[--i];
        if (previous >= 0 && next < 1 << WIDEST) {
            before[next] = (uint16_t)previous;
            last[next++] = head;
            if (next == 1u << bits && bits < WIDEST) {
                bits++;
                group = 0;
            }
        }
        previous = (int)code;
    }
    return true;
}

int cle_dynamix(const uint8_t *data, size_t size, const char *member, uint8_t **out, size_t *bytes, char error[CLE_ERROR])
{
    const char *colon = strchr(member, ':'), *chunk = colon ? colon + 1 : member;
    if (colon && !volume_file(&data, &size, member, (size_t)(colon - member))) return cle_fail(error, "the resource volume does not hold this file");
    if (strlen(chunk) != 3) return cle_fail(error, "a member is CHUNK or FILE:CHUNK with a chunk name of three letters");
    if (size < CHUNK || data[3] != ':') return cle_fail(error, "expected a Dynamix resource file");
    for (size_t at = CHUNK; size - at >= CHUNK + PACKED;) {
        const uint8_t *here = data + at;
        const uint32_t length = cle_u32(here + 4) & 0x7fffffff;
        if (length > size - at - CHUNK || length < PACKED) return cle_fail(error, "truncated Dynamix chunk");
        at += CHUNK + (size_t)length;
        if (strncasecmp((const char *)here, chunk, 3) || here[3] != ':') continue;
        const uint8_t *packed = here + CHUNK + PACKED;
        const uint8_t method = here[CHUNK];
        *bytes = cle_u32(here + CHUNK + 1);
        if (!*bytes || *bytes > 0x10000 || (method == STORED && *bytes > length - PACKED)) return cle_fail(error, "a Dynamix code chunk is 1..65536 bytes");
        *out = cle_alloc(*bytes);
        if (method == STORED) memcpy(*out, packed, *bytes);
        else if (method != LZW || !unpack(packed, length - PACKED, *out, *bytes)) {
            free(*out);
            return cle_fail(error, "cannot unpack the Dynamix chunk");
        }
        return 0;
    }
    return cle_fail(error, "no such Dynamix chunk");
}
