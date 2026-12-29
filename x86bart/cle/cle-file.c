#include "cle.h"

uint32_t cle_crc32(uint32_t crc, const uint8_t *data, size_t size)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0);
            table[i] = c;
        }
    crc = ~crc;
    while (size--) crc = crc >> 8 ^ table[(crc ^ *data++) & 255];
    return ~crc;
}

static void put(FILE *f, uint32_t *crc, const uint8_t *data, size_t size)
{
    fwrite(data, 1, size, f);
    *crc = cle_crc32(*crc, data, size);
}

static void put32(FILE *f, uint32_t *crc, uint32_t v)
{
    put(f, crc, (uint8_t[]){ (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }, 4);
}

int cle_file_write(FILE *f, uint32_t origin, const uint8_t *image, uint32_t size,
                   const uint32_t *fixup, uint32_t nfixup, const uint32_t *entry, uint32_t nentry,
                   uint32_t program_crc, enum cle_layout layout, const uint32_t *segment, uint32_t nsegment)
{
    uint32_t crc = 0;
    put32(f, &crc, layout == CLE_LAYOUT_REAL_MODE ? origin : CLE_SEGMENTED | (layout == CLE_LAYOUT_FLAT32 ? CLE_FLAT32 : 0) | nsegment);
    put32(f, &crc, size);
    put32(f, &crc, nfixup);
    put32(f, &crc, nentry);
    for (uint32_t i = 0; i < nsegment; i++) put32(f, &crc, segment[i]);
    put(f, &crc, image, size);
    for (size_t i = 0; i < (layout == CLE_LAYOUT_FLAT32 ? 2 : 1) * (size_t)nfixup; i++) put32(f, &crc, fixup[i]);
    for (size_t i = 0; i < (layout == CLE_LAYOUT_FLAT32 ? 2 : 1) * (size_t)nentry; i++) put32(f, &crc, entry[i]);
    put32(f, &crc, program_crc);
    put32(f, &crc, crc);
    return ferror(f);
}

const char *cle_file_read(const uint8_t *data, size_t size, struct cle_file *out)
{
    if (size < CLE_HEADER + 9) return "too short";
    size_t end = size - 4;
    uint32_t crc = cle_u32(data + end);
    if (cle_crc32(0, data, end) != crc) return "checksum differs";
    struct cle_file c = { .origin = cle_u32(data), .size = cle_u32(data + 4),
                          .nfixup = cle_u32(data + 8), .nentry = cle_u32(data + 12),
                          .program_crc = cle_u32(data + end - 4), .crc = crc };
    c.layout = !(c.origin & CLE_SEGMENTED) ? CLE_LAYOUT_REAL_MODE
               : c.origin & CLE_FLAT32 ? CLE_LAYOUT_FLAT32 : CLE_LAYOUT_SEGMENTS16;
    if (c.layout != CLE_LAYOUT_REAL_MODE) {
        c.nsegment = c.origin & 0xffff;
        if (!c.nsegment || (c.origin & ~CLE_FLAT32) != (CLE_SEGMENTED | c.nsegment))
            return "segment count is not valid";
        c.origin = 0;
    }
    const unsigned each = c.layout == CLE_LAYOUT_FLAT32 ? 2 : 1;
    uint64_t body = CLE_HEADER + (uint64_t)c.size + 4 * (c.nsegment + each * ((uint64_t)c.nfixup + c.nentry));
    if (c.nentry && body == end) return "made by an older clets without the program CRC, make it again";
    if (!c.nentry || body + 4 != end) return "sizes do not fit the file";
    c.segment = data + CLE_HEADER;
    if (c.layout != CLE_LAYOUT_REAL_MODE) {
        uint64_t sum = 0;
        for (uint32_t i = 0; i < c.nsegment; i++) {
            uint32_t bytes = cle_u32(c.segment + 4 * i);
            if (c.layout == CLE_LAYOUT_FLAT32 && bytes > CLE_FLAT32_SEGMENT) return "segment larger than 640 KiB";
            if (c.layout == CLE_LAYOUT_SEGMENTS16 && bytes > 0x10000) return "segment larger than 64 KiB";
            sum += bytes;
        }
        if (!c.size || sum != c.size) return "segment sizes do not add up to the image";
    } else if (!c.size || c.origin > 0xffff || c.size > 0x100000) return "image does not fit real mode";
    c.image = c.segment + 4 * (size_t)c.nsegment;
    c.fixup = c.image + c.size;
    c.entry = c.fixup + 4 * each * (size_t)c.nfixup;
    uint64_t from = 0;
    for (uint32_t i = 0; i < c.nfixup; i++) {
        uint32_t at = cle_u32(c.fixup + 4 * each * (size_t)i);
        unsigned width = c.layout == CLE_LAYOUT_FLAT32 ? CLE_SITE_WIDTH(cle_u32(c.fixup + 8 * (size_t)i + 4)) : c.layout == CLE_LAYOUT_REAL_MODE ? 2 : 1;
        if (!width || width > 4) return "fixup width is not valid";
        if (at < from || (uint64_t)at + width > c.size) return "fixup outside the image or out of order";
        from = (uint64_t)at + width;
    }
    for (uint32_t i = 0; i < c.nentry && c.layout == CLE_LAYOUT_FLAT32; i++) {
        uint32_t number = cle_u32(c.entry + 8 * (size_t)i), at = cle_u32(c.entry + 8 * (size_t)i + 4);
        if (!number || number > c.nsegment || at >= cle_u32(c.segment + 4 * (size_t)(number - 1)))
            return "entry outside its segment";
    }
    for (uint32_t i = 0; i < c.nentry && c.layout != CLE_LAYOUT_FLAT32; i++) {
        uint32_t e = cle_u32(c.entry + 4 * i), at = ((e >> 16) * 16 + (e & 0xffff)) & 0xfffff;
        if (c.layout == CLE_LAYOUT_SEGMENTS16) {
            if (!(e >> 16) || e >> 16 > c.nsegment || (e & 0xffff) >= cle_u32(c.segment + 4 * ((e >> 16) - 1)))
                return "entry outside its segment";
        } else if (at < c.origin || at - c.origin >= c.size) return "entry outside the image";
    }
    *out = c;
    return NULL;
}
