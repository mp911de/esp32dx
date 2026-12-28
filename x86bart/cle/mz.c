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
    else if ((result = cle_unpack_diet(in->data, in->size, &mz, &out, error)) != CLE_NOT_PACKED) packer = CLE_DIET;
    else if (mz && (result = cle_unpack_upx(in->data, in->size, in->cs * 16u + in->ip, &out, error)) != CLE_NOT_PACKED) packer = CLE_UPX;
    else if ((result = cle_unpack_apack(in->data, in->size, !mz, &out, error)) != CLE_NOT_PACKED) packer = CLE_APACK;
    else if (plain && (result = cle_unpack_exepack(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_EXEPACK;
    else if (plain && (result = cle_unpack_slr(in, &out, error)) != CLE_NOT_PACKED) packer = CLE_SLR;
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
    unsigned overlay = cle_u16(data + 26);
    if ((flags & CLE_SHORT_FINAL_PAGE) && ((long long)pages - 1) * 512 < (long long)size && (long long)size < end) {
        out->short_by = (size_t)(end - (long long)size);
        end = (long long)size;
    }
    if (!pages || last > 511 || header < 28 || header >= end || end > (long long)size)
        return cle_fail(error, "invalid MZ image extent");
    if (nr && (table < 28 || table + 4ll * nr > header)) return cle_fail(error, "invalid MZ relocation table");
    if (overlay && !cle_diet_stream_at(data + header, (size_t)(end - header)))
        return cle_fail(error, "secondary MZ overlay has no standalone load address");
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

int cle_read(const uint8_t *data, size_t size, unsigned flags, struct cle_program *out, char error[CLE_ERROR])
{
    *out = (struct cle_program){0};
    if ((flags & CLE_DOS_PRIMARY) && (size < 64 || !is_mz(data, size))) return cle_fail(error, not_primary);
    if (!is_mz(data, size)) {
        if (!(flags & CLE_COM) || !size || size > 0xff00)
            return cle_fail(error, "expected a DOS MZ or a 1..65280 byte flat COM file");
        copy_image(&out->image, data, size);
        out->image.ip = 0x100;
    }
    out->mz = is_mz(data, size);
    int status = out->mz ? read_mz(data, size, flags, out, error) : remove_packers(out, error);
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

int cle_read_driver_entries(const uint8_t *data, size_t size, uint16_t roots[2], char error[CLE_ERROR])
{
    if (size < 18 || size > 65536 || memcmp(data, "\xff\xff\xff\xff", 4))
        return cle_fail(error, "expected a single flat DOS device header");
    for (int i = 0; i < 2; i++) {
        roots[i] = (uint16_t)cle_u16(data + 6 + 2 * i);
        if (roots[i] < 10 || roots[i] >= size) return cle_fail(error, "DOS driver entry outside the image");
    }
    return 0;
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
