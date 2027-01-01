#include "internal.h"

static enum cle_unpack_result reject(struct cle_image *out, char error[CLE_ERROR], const char *what)
{
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}

static size_t find_table_load(const uint8_t *stub, size_t size)
{
    for (size_t at = 0; at + 5 <= size; at++)
        if (stub[at] == 0xbe && !memcmp(stub + at + 3, "\x0e\x1f", 2)) return at;
    return 0;
}

enum cle_unpack_result cle_unpack_exepack(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    size_t stub = in->cs * 16u;
    if (stub > in->size || in->size - stub < 20) return CLE_NOT_PACKED;
    const uint8_t *header = in->data + stub;
    if ((in->ip != 16 && in->ip != 18) || memcmp(header + in->ip - 2, "RB", 2)) return CLE_NOT_PACKED;
    size_t length = in->size - stub, table_load = find_table_load(header, length);
    unsigned entry_ip = cle_u16(header), entry_cs = cle_u16(header + 2);
    size_t stub_size = cle_u16(header + 6), size = cle_u16(header + 12) * 16u;
    const size_t skipped = in->ip == 18 ? cle_u16(header + 14) * 16u - 16u : 0;
    if (length != stub_size || !table_load)
        return reject(out, error, "unsupported EXEPACK decompressor");
    if (skipped >= stub || stub > size) return reject(out, error, "invalid EXEPACK segment bounds");
    stub -= skipped;
    size -= skipped;
    const uint8_t *image = in->data;
    out->data = cle_alloc(size);
    out->size = size;
    size_t source = stub, dest = size;
    while (source && image[source - 1] == 0xff && stub - source < 16) source--;
    for (;;) {
        if (source < 3) return reject(out, error, "missing final EXEPACK run");
        size_t count = cle_u16(image + source - 3);
        unsigned op = image[source - 1];
        source -= 3;
        if (count > dest || op < 0xb0 || op > 0xb3) return reject(out, error, "invalid EXEPACK run");
        dest -= count;
        size_t take = op & 2 ? count : 1;
        if (take > source) return reject(out, error, "truncated EXEPACK run");
        source -= take;
        if (dest < source) return reject(out, error, "EXEPACK run overwrites unread input");
        if (op & 2) memcpy(out->data + dest, image + source, count);
        else memset(out->data + dest, image[source], count);
        if (op & 1) break;
    }
    if (source != dest) return reject(out, error, "unsupported EXEPACK prefix");
    memcpy(out->data, image, source);
    size_t at = cle_u16(header + table_load + 1);
    if (at < table_load + 5) return reject(out, error, "invalid EXEPACK relocation table");
    for (uint32_t group = 0; group < 16; group++) {
        if (at + 2 > stub_size) return reject(out, error, "truncated EXEPACK relocation count");
        size_t count = cle_u16(header + at);
        at += 2;
        size_t end = at + count * 2;
        if (end > stub_size) return reject(out, error, "truncated EXEPACK relocations");
        for (; at < end; at += 2) cle_push(out, group * 65536u + cle_u16(header + at));
    }
    if (at != stub_size) return reject(out, error, "unexpected EXEPACK relocation trailer");
    out->cs = (uint16_t)entry_cs;
    out->ip = (uint16_t)entry_ip;
    return CLE_UNPACKED;
}
