#include <stdbool.h>
#include "internal.h"

enum { FAR_RUN = 4, NEAR_RUN = 8 };

static bool behind_code(const uint8_t *data, unsigned at)
{
    const uint8_t *p = data + at;
    return *p == 0xc3 || *p == 0xcb || p[-1] == 0xc3 || p[-1] == 0xcb || p[-1] == 0xcf || p[-1] == 0x90 || !p[-1] ||
           p[-2] == 0xeb || p[-3] == 0xc2 || p[-3] == 0xca || p[-3] == 0xe9;
}

static unsigned table_at(const uint8_t *data, size_t size, size_t at, unsigned stride)
{
    unsigned n = 0, code = 0;
    for (; at + stride <= size; at += stride, n++) {
        const unsigned to = cle_u16(data + at);
        if (to <= 3 || to + 2 > size || !cle_u16(data + to) || (stride == 4 && cle_u16(data + at + 2))) break;
        const bool good = behind_code(data, to);
        if (stride == 2 && !good) break;
        code += good;
    }
    return n >= (stride == 4 ? FAR_RUN : NEAR_RUN) && 2 * code >= n ? n : 0;
}

uint32_t cle_flat(const uint8_t *data, size_t size, uint32_t *entry, uint32_t most)
{
    uint32_t n = 0;
    for (size_t at = 0; at + 4 <= size;) {
        unsigned stride = 4, count = table_at(data, size, at, stride);
        if (!count) count = table_at(data, size, at, stride = 2);
        if (!count) {
            at++;
            continue;
        }
        for (; count; count--, at += stride) {
            const uint32_t to = cle_u16(data + at);
            uint32_t k = 0;
            while (k < n && entry[k] != to) k++;
            if (k == n && n < most) entry[n++] = to;
        }
    }
    return n;
}

int cle_rom(const uint8_t *data, size_t size, size_t *from, uint32_t *entry, uint32_t most, char error[CLE_ERROR])
{
    enum { WINDOW = 0x10000, BLOCK = 512, OPTION_ENTRY = 3 };
    static const uint16_t fixed[] = { 0xe05b, 0xe2c3, 0xe3fe, 0xe6f2, 0xe739, 0xe82e, 0xe987, 0xec59, 0xef57, 0xefd2,
                                      0xf065, 0xf841, 0xf84d, 0xf859, 0xfe6e, 0xfea5, 0xff53, 0xff54, 0xfff0 };
    uint32_t n = 0;
    *from = 0;
    if (size > BLOCK && size <= WINDOW && data[0] == 0x55 && data[1] == 0xaa) {
        entry[n++] = OPTION_ENTRY;
        return (int)n;
    }
    if (size < WINDOW || size % WINDOW || data[size - 16] != 0xea) return cle_fail(error, "expected an option ROM or a system ROM of whole 64 KiB");
    *from = size - WINDOW;
    for (; n < sizeof fixed / sizeof *fixed && n < most; n++) entry[n] = fixed[n];
    return (int)n;
}
