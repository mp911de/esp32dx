#include <stdbool.h>
#include "internal.h"

static const char not_primary[] = "expected an MZ DOS primary with an NE, LE or W3 header";

static bool is_mz(const uint8_t *data, size_t size)
{
    return size >= 2 && !memcmp(data, "MZ", 2);
}

static bool signature(const uint8_t *data, size_t size, size_t at, const char *names)
{
    if (at > size || size - at < 2) return false;
    for (; *names; names += 2)
        if (!memcmp(data + at, names, 2)) return true;
    return false;
}

void cle_image_free(struct cle_image *image)
{
    free(image->data);
    free(image->fixup);
    *image = (struct cle_image){0};
}

void cle_free(struct cle_program *program)
{
    cle_image_free(&program->image);
    *program = (struct cle_program){0};
}

static void copy_image(struct cle_image *out, const uint8_t *data, size_t size)
{
    out->data = cle_alloc(size);
    if (size) memcpy(out->data, data, size);
    out->size = size;
}

enum layer { LAYER_COM, LAYER_MZ, LAYER_NESTED_MZ, LAYER_DONE };

static enum layer outer_layer(const struct cle_program *program)
{
    return !program->mz ? LAYER_COM : program->npacker ? LAYER_NESTED_MZ : LAYER_MZ;
}

static int remove_packer(struct cle_program *program, enum layer *layer, char error[CLE_ERROR])
{
    const struct cle_image *in = &program->image;
    struct cle_image out = {0};
    bool mz = *layer != LAYER_COM, nested = *layer == LAYER_NESTED_MZ, plain = mz && !in->nfixup;
    enum cle_packer packer;
    enum cle_unpack_result result;
    if (nested && cle_is_pklite_image(in)) return cle_fail(error, "PKLITE program inside another packer is unsupported");
    if (nested && (result = cle_unpack_lzexe_image(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_LZEXE;
    else if (nested && (result = cle_unpack_wwpack(in->data, in->size, in->cs, in->ip, &out, error)) != CLE_NOT_PACKED) packer = CLE_WWPACK;
    else if (nested && (result = cle_unpack_ainexe_image(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_AINEXE;
    else if (nested && (result = cle_unpack_ucexe_image(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_UCEXE;
    else if (!mz && (result = cle_unpack_pklite_com(in->data, in->size, &out, error)) != CLE_NOT_PACKED) packer = CLE_PKLITE;
    else if ((result = cle_unpack_diet(in->data, in->size, &mz, &out, error)) != CLE_NOT_PACKED) packer = CLE_DIET;
    else if (mz && (result = cle_unpack_upx(in->data, in->size, in->cs * 16u + in->ip, &out, error)) != CLE_NOT_PACKED) packer = CLE_UPX;
    else if ((result = cle_unpack_apack(in->data, in->size, !mz, &out, error)) != CLE_NOT_PACKED) packer = CLE_APACK;
    else if (plain && (result = cle_unpack_exepack(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_EXEPACK;
    else if (plain && (result = cle_unpack_slr(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_SLR;
    else if (plain && (result = cle_unpack_propack(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_PROPACK;
    else {
        *layer = LAYER_DONE;
        return 0;
    }
    if (result == CLE_UNPACKED && program->npacker == CLE_PACKERS) {
        cle_fail(error, "too many packers inside each other");
        result = CLE_UNPACK_REJECTED;
    }
    if (result == CLE_UNPACK_REJECTED) {
        cle_image_free(&out);
        return -1;
    }
    cle_image_free(&program->image);
    program->image = out;
    program->mz = mz;
    program->packer[program->npacker++] = packer;
    *layer = outer_layer(program);
    return 0;
}

static int remove_packers(struct cle_program *program, char error[CLE_ERROR])
{
    enum layer layer = outer_layer(program);
    int status = 0;
    while (!status && layer != LAYER_DONE) status = remove_packer(program, &layer, error);
    return status;
}

static int read_mz(const uint8_t *data, size_t size, unsigned flags, struct cle_program *out, char error[CLE_ERROR])
{
    if (size < 28) return cle_fail(error, "truncated MZ header");
    unsigned last = cle_u16(data + 2), pages = cle_u16(data + 4), nr = cle_u16(data + 6);
    long long header = cle_u16(data + 8) * 16ll;
    long long end = ((long long)pages - 1) * 512 + (last ? last : 512);
    unsigned ip = cle_u16(data + 20), cs = cle_u16(data + 22), table = cle_u16(data + 24);
    if ((flags & CLE_SHORT_FINAL_PAGE) && ((long long)pages - 1) * 512 < (long long)size && (long long)size < end) {
        out->short_by = (size_t)(end - (long long)size);
        end = (long long)size;
    }
    if (!pages || last > 511 || header < 28 || header >= end || end > (long long)size)
        return cle_fail(error, "invalid MZ image extent");
    if (nr && (table < 28 || table + 4ll * nr > header)) return cle_fail(error, "invalid MZ relocation table");
    if (flags & CLE_DOS_PRIMARY) {
        uint32_t extra = cle_u32(data + 60);
        if (table < 64 || header < 64 || header > (long long)extra || !signature(data, size, extra, "NELEW3"))
            return cle_fail(error, not_primary);
        if ((long long)extra < end) end = extra;
    } else if (header >= 64) {
        uint32_t extra = cle_u32(data + 60);
        if (extra && signature(data, size, extra, "NEPELELXW3"))
            return cle_fail(error, "extended executable headers are unsupported");
    }
    if (end < (long long)size) {
        out->root_end = (size_t)end;
        out->trailing = size - (size_t)end;
    }
    struct cle_image *image = &out->image;
    if (size >= 32 && !memcmp(data + 28, "LZ91", 4)) {
        uint16_t stack[2];
        if (cle_lzexe(data, (size_t)end, image, stack, error)) return -1;
        out->packer[out->npacker++] = CLE_LZEXE;
    } else if (size >= 36 && (!memcmp(data + 30, "PKLITE", 6) || !memcmp(data + 30, "PKlite", 6))) {
        if (cle_unpack_pklite(data, (size_t)end, (size_t)header, image, error) != CLE_UNPACKED) return -1;
        out->packer[out->npacker++] = CLE_PKLITE;
    } else if (!nr && size >= 32 && !memcmp(data + 28, "WWP ", 4)) {
        if (cle_unpack_wwpack(data + header, (size_t)(end - header), cs, ip, image, error) != CLE_UNPACKED) return -1;
        out->packer[out->npacker++] = CLE_WWPACK;
    } else if (size >= 36 && !memcmp(data + 32, "AIN2", 4)) {
        if (cle_unpack_ainexe(data + header, (size_t)(end - header), image, error) != CLE_UNPACKED) return -1;
        out->packer[out->npacker++] = CLE_AINEXE;
    } else if (size >= 32 && !memcmp(data + 28, "UC2X", 4)) {
        if (cle_unpack_ucexe(data + header, (size_t)(end - header), cs, image, error) != CLE_UNPACKED) return -1;
        out->packer[out->npacker++] = CLE_UCEXE;
    } else {
        copy_image(image, data + header, (size_t)(end - header));
        image->cs = (uint16_t)cs;
        image->ip = (uint16_t)ip;
        for (unsigned i = 0; i < nr; i++) {
            const uint8_t *record = data + table + 4 * i;
            cle_push(image, cle_u16(record + 2) * 16u + cle_u16(record));
        }
    }
    return remove_packers(out, error);
}

static int read_converted(struct cle_program *program, char error[CLE_ERROR])
{
    enum { PROGRAM = 16 };
    const struct cle_image *in = &program->image;
    const uint8_t *file = in->data + PROGRAM;
    if (in->size < PROGRAM + 28 || in->data[0] != 0xe9 || !is_mz(file, in->size - PROGRAM)) return 0;
    const size_t loader = 3u + cle_u16(in->data + 1), last = cle_u16(file + 2);
    const size_t end = PROGRAM + cle_u16(file + 4) * 512u - (last ? 512 - last : 0);
    if (loader < end || loader - end >= 16 || loader + 4 > in->size || memcmp(in->data + loader, "\xe8\0\0\x5b", 4)) return 0;
    struct cle_program inner = {0};
    if (read_mz(file, end - PROGRAM, 0, &inner, error)) {
        cle_image_free(&inner.image);
        return -1;
    }
    cle_image_free(&program->image);
    program->image = inner.image;
    program->mz = true;
    for (size_t i = 0; i < inner.npacker && program->npacker < CLE_PACKERS; i++) program->packer[program->npacker++] = inner.packer[i];
    return 0;
}

int cle_read(const uint8_t *data, size_t size, unsigned flags, struct cle_program *out, char error[CLE_ERROR])
{
    *out = (struct cle_program){0};
    if ((flags & CLE_DOS_PRIMARY) && (size < 64 || !is_mz(data, size))) return cle_fail(error, not_primary);
    if (!is_mz(data, size)) {
        if (size >= 8 && !memcmp(data, "SZDD\x88\xf0\x27\x33", 8))
            return cle_fail(error, "compressed by Microsoft COMPRESS, not a program");
        if (!(flags & CLE_COM) || !size || size > 0xff00)
            return cle_fail(error, "expected a DOS MZ or a 1..65280 byte flat COM file");
        copy_image(&out->image, data, size);
        out->image.ip = 0x100;
    }
    out->mz = is_mz(data, size);
    int status = out->mz ? read_mz(data, size, flags, out, error) : remove_packers(out, error);
    if (!status && !out->mz) status = read_converted(out, error);
    if (status) cle_image_free(&out->image);
    return status ? -1 : 0;
}

static int ascending(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

int cle_place(struct cle_program *program, uint16_t segment, struct cle_start *out, char error[CLE_ERROR])
{
    struct cle_image *image = &program->image;
    if (!program->mz) {
        *out = (struct cle_start){ segment * 16u + 0x100, segment, image->ip };
        return 0;
    }
    uint16_t cs = (uint16_t)(segment + image->cs);
    long long entry = ((long long)cs - segment) * 16 + image->ip;
    if (entry < 0 || entry >= (long long)image->size || segment * 16u + image->size > CLE_CONVENTIONAL)
        return cle_fail(error, "entry or image outside supported conventional memory");
    if (image->nfixup) qsort(image->fixup, image->nfixup, sizeof *image->fixup, ascending);
    size_t free_from = 0;
    for (size_t i = 0; i < image->nfixup; i++) {
        size_t at = image->fixup[i];
        if (at < free_from || at + 2 > image->size)
            return cle_fail(error, "out-of-range or overlapping DOS relocations");
        free_from = at + 2;
        unsigned value = cle_u16(image->data + at) + segment;
        image->data[at] = (uint8_t)value;
        image->data[at + 1] = (uint8_t)(value >> 8);
    }
    *out = (struct cle_start){ segment * 16u, cs, image->ip };
    return 0;
}

int cle_driver(const uint8_t *data, size_t size, bool mz, uint32_t *entry, uint32_t most, char error[CLE_ERROR])
{
    enum { HEADER = 18, LAST = 0xffff };
    uint32_t n = 0;
    for (unsigned at = 0, next;; at = next) {
        if (at + HEADER > size) return cle_fail(error, "expected a DOS device header");
        next = cle_u16(data + at);
        if (next == LAST ? !mz && cle_u16(data + at + 2) != LAST : next < at + HEADER) return cle_fail(error, "expected a DOS device header");
        for (unsigned i = 0; i < 2; i++) {
            const unsigned root = cle_u16(data + at + 6 + 2 * i);
            if (root < 10 || root >= size) return cle_fail(error, "DOS driver entry outside the image");
            if (n < most) entry[n++] = root;
        }
        if (next == LAST) return (int)n;
    }
}

int cle_kernel(const uint8_t *data, size_t size, uint16_t *origin, uint16_t *entry, char error[CLE_ERROR])
{
    enum { HEADER = 5 };
    if (size < HEADER || data[0] != 0xe9) return cle_fail(error, "expected a DOS kernel: a near jump, then its origin");
    unsigned target = (3 + cle_u16(data + 1)) & 0xffff, base = cle_u16(data + 3);
    if (target < HEADER || target >= size) return cle_fail(error, "DOS kernel entry outside the image");
    if (base & 15) return cle_fail(error, "DOS kernel origin not on a paragraph");
    if (base + size > 0x10000) return cle_fail(error, "DOS kernel does not fit its segment at its origin");
    *origin = (uint16_t)base;
    *entry = (uint16_t)(base + target);
    return 0;
}

static bool member_at(const uint8_t *data, size_t size, size_t offset, struct cle_member *out)
{
    if (!offset || offset + 28 > size || memcmp(data + offset, "MZ", 2)) return false;
    const uint8_t *image = data + offset;
    size_t length = size - offset;
    unsigned last = cle_u16(image + 2), pages = cle_u16(image + 4), count = cle_u16(image + 6);
    long long header = cle_u16(image + 8) * 16ll;
    if (last > 511) return false;
    long long total = pages * 512ll - (512 - last) % 512;
    if (header < 28 || header >= total || total > (long long)length || cle_u16(image + 10) > cle_u16(image + 12))
        return false;
    unsigned ip = cle_u16(image + 20), cs = cle_u16(image + 22), table = cle_u16(image + 24);
    if (count && (table < 28 || table + count * 4ll > header)) return false;
    long long body = total - header;
    if (cs * 16ll + ip >= body) return false;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *record = image + table + 4 * i;
        if (cle_u16(record + 2) * 16ll + cle_u16(record) + 2 > body) return false;
    }
    *out = (struct cle_member){ offset, (size_t)total, (uint16_t)cs, (uint16_t)ip, (uint16_t)count };
    return true;
}

int cle_next_member(const uint8_t *data, size_t size, size_t from, struct cle_member *out)
{
    for (size_t at = from; at + 2 <= size; at++)
        if (member_at(data, size, at, out)) return 1;
    return 0;
}

enum { BOOT_SEGMENTS = 16, FAR_CALL = 0x9a, FAR_JUMP = 0xea, INDIRECT = 0xff, FAR_CALL_AT = 0x1e, FAR_JUMP_AT = 0x2e, CS_PREFIX = 0x2e };

struct boot {
    const uint8_t *data;
    size_t size;
    unsigned base, nsegment, segment[BOOT_SEGMENTS];
    uint32_t *entry, n, most;
};

static unsigned boot_segment_at(const struct boot *b, size_t at)
{
    unsigned best = 0;
    for (unsigned i = 0; i < b->nsegment; i++)
        if (b->segment[i] * 16u <= at && b->segment[i] > best) best = b->segment[i];
    return best;
}

static bool boot_known(const struct boot *b, unsigned segment)
{
    for (unsigned i = 0; i < b->nsegment; i++)
        if (b->segment[i] == segment) return true;
    return false;
}

static void boot_entry(struct boot *b, unsigned segment, unsigned offset)
{
    const uint32_t e = (uint32_t)segment << 16 | offset;
    if (segment * 16u + offset >= b->size) return;
    for (uint32_t i = 0; i < b->n; i++)
        if (b->entry[i] == e) return;
    if (b->n < b->most) b->entry[b->n++] = e;
}

static bool boot_segment(struct boot *b, unsigned linked)
{
    const unsigned segment = linked - b->base;
    if (linked < b->base || segment * 16u >= b->size || boot_known(b, segment) || b->nsegment == BOOT_SEGMENTS) return false;
    b->segment[b->nsegment++] = segment;
    return true;
}

static bool boot_find_segment(struct boot *b)
{
    const uint8_t *d = b->data;
    for (size_t at = 0; at + 5 <= b->size; at++) {
        if (d[at] == 0xb8 && d[at + 3] == 0x8e && (d[at + 4] == 0xd8 || d[at + 4] == 0xc0 || d[at + 4] == 0xd0) && boot_segment(b, cle_u16(d + at + 1))) return true;
        if (d[at] != CS_PREFIX || d[at + 1] != INDIRECT || (d[at + 2] != FAR_CALL_AT && d[at + 2] != FAR_JUMP_AT)) continue;
        const size_t cell = boot_segment_at(b, at) * 16u + cle_u16(d + at + 3);
        if (cell + 4 <= b->size && cle_u16(d + cell) && boot_segment(b, cle_u16(d + cell + 2))) return true;
    }
    return false;
}

static void boot_pointer(struct boot *b, size_t at)
{
    if (at + 4 > b->size) return;
    const unsigned linked = cle_u16(b->data + at + 2);
    if (linked >= b->base && boot_known(b, linked - b->base) && cle_u16(b->data + at)) boot_entry(b, linked - b->base, cle_u16(b->data + at));
}

static bool boot_header(const struct boot *b, size_t at)
{
    enum { HEADER = 18 };
    return at + HEADER <= b->size && cle_u16(b->data + at + 2) == b->base && cle_u16(b->data + at) > at &&
           cle_u16(b->data + at + 6) >= HEADER && cle_u16(b->data + at + 8) >= HEADER;
}

static unsigned boot_end(const struct boot *b, unsigned segment)
{
    size_t end = b->size;
    for (unsigned i = 0; i < b->nsegment; i++)
        if (b->segment[i] > segment && b->segment[i] * 16u < end) end = b->segment[i] * 16u;
    return (unsigned)(end - segment * 16u < 0x10000 ? end - segment * 16u : 0x10000);
}

static void boot_stub(struct boot *b, unsigned segment, unsigned stub)
{
    enum { CALL = 0xe8, SIZE = 5 };
    const uint8_t *d = b->data + segment * 16u;
    const unsigned end = boot_end(b, segment);
    if (stub + SIZE > end || d[stub] != CALL) return;
    const unsigned target = (stub + 3 + cle_u16(d + stub + 1)) & 0xffff;
    for (unsigned at = 0; at + SIZE <= end; at++)
        if (d[at] == CALL && ((at + 3 + cle_u16(d + at + 1)) & 0xffff) == target) boot_entry(b, segment, at);
}

static unsigned boot_table(const struct boot *b, unsigned segment, unsigned stub)
{
    enum { MOST = 64 };
    const uint8_t *d = b->data + segment * 16u;
    const unsigned end = boot_end(b, segment), at = cle_u16(b->data + stub + 3), count = at < end ? d[at] : 0;
    if (!count || count > MOST || at + 1 + 2 * count > end) return 0;
    for (unsigned i = 0; i < count; i++)
        if (!cle_u16(d + at + 1 + 2 * i) || cle_u16(d + at + 1 + 2 * i) >= end) return 0;
    return count;
}

static void boot_tables(struct boot *b, const uint16_t *stub, unsigned nstub)
{
    for (unsigned k = 0; k < b->nsegment; k++) {
        const uint8_t *d = b->data + b->segment[k] * 16u;
        unsigned good = 0;
        while (good < nstub && boot_table(b, b->segment[k], stub[good])) good++;
        for (unsigned i = 0; good == nstub && i < nstub; i++)
            for (unsigned j = 0; j < boot_table(b, b->segment[k], stub[i]); j++) boot_entry(b, b->segment[k], cle_u16(d + cle_u16(b->data + stub[i] + 3) + 1 + 2 * j));
    }
}

int cle_boot(const uint8_t *data, size_t size, size_t *from, uint32_t *entry, uint32_t most, char error[CLE_ERROR])
{
    enum { HEADER = 10, STUBS = 32 };
    uint16_t stub[STUBS];
    unsigned nstub = 0;
    size_t at = 3;
    if (size < HEADER || data[0] != 0xe9) return cle_fail(error, "expected a DOS boot file: a loader, then an image that starts with a near and a far jump");
    for (; at + HEADER <= size; at++)
        if (data[at] == 0xe9 && data[at + 5] == FAR_JUMP && 3u + cle_u16(data + at + 1) < size - at && cle_u16(data + at + 8) && cle_u16(data + at + 6) < size - at) break;
    if (at + HEADER > size) return cle_fail(error, "expected a DOS boot file: a loader, then an image that starts with a near and a far jump");
    struct boot b = { .data = data + at, .size = size - at, .base = cle_u16(data + at + 8), .nsegment = 1, .entry = entry, .most = most };
    const uint8_t *d = b.data;
    boot_entry(&b, 0, 0);
    while (boot_find_segment(&b)) ;
    for (size_t i = 0; i + 5 <= b.size; i++) {
        const unsigned segment = boot_segment_at(&b, i);
        if (d[i] == FAR_CALL || d[i] == FAR_JUMP) boot_pointer(&b, i + 1);
        if (d[i] == INDIRECT && (d[i + 1] == FAR_CALL_AT || d[i + 1] == FAR_JUMP_AT))
            for (unsigned k = 0; k < b.nsegment; k++)
                if (!i || d[i - 1] != CS_PREFIX || b.segment[k] == segment) boot_pointer(&b, b.segment[k] * 16u + cle_u16(d + i + 2));
        if (i + 10 <= b.size && d[i] == 0xc7 && d[i + 1] == 0x06 && d[i + 6] == 0x8c && d[i + 7] == 0x0e && cle_u16(d + i + 8) == cle_u16(d + i + 2) + 2u)
            boot_entry(&b, segment, cle_u16(d + i + 4));
        if (boot_header(&b, i) && boot_header(&b, cle_u16(d + i)))
            for (size_t h = i; boot_header(&b, h); h = cle_u16(d + h)) {
                const unsigned run = cle_u16(d + h + 8);
                for (unsigned k = 6; k <= 8; k += 2) boot_entry(&b, 0, cle_u16(d + h + k));
                boot_stub(&b, 0, run);
                unsigned k = 0;
                while (k < nstub && stub[k] != run) k++;
                if (k == nstub && nstub < STUBS && run + 5 <= b.size && d[run] == 0xe8) stub[nstub++] = (uint16_t)run;
            }
        if (i + 18 <= b.size && d[i] == 0xeb && d[i + 1] == 0x10 && d[i + 6] == 0x4b && d[i + 7] == 0x42 && d[i + 9] == 0xeb) {
            boot_entry(&b, segment, (unsigned)i - segment * 16u);
            boot_stub(&b, segment, (unsigned)i - segment * 16u + 18);
        }
    }
    if (nstub) boot_tables(&b, stub, nstub);
    qsort(entry, b.n, sizeof *entry, ascending);
    *from = at;
    return (int)b.n;
}
