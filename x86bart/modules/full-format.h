enum { BART_FULL_CONTRACT_DECODED = 4 };
static bool bart_full_valid(const u32 h[16], const u8 *p, size_t bytes) {
    u32 base = 0x4a000000, last = h[4];
    if (bytes < 256 || bytes > 0x300000 || h[0] != 0x54524142 ||
        h[1] != 3 || h[3] || !last || last > 65536 || last > bytes - 256 ||
        (h[5] != 1 && h[5] != 2 && !(h[5] == 3 && h[7] == 1) &&
         !(h[5] == BART_FULL_CONTRACT_DECODED && h[7] == 2)) ||
        h[6] < base + 256 || h[6] >= h[14] || h[6] % 2 ||
        h[14] != base + bytes - last || h[15] != bytes ||
        p[4] != 1 || p[5] || (p[122] | (u32)p[123]<<8) != last - 1 ||
        p[126] != 16 || p[127]) return false;
    for (unsigned i = 0; i < 3; i++) {
        unsigned pos = p[68+i*2] | (unsigned)p[69+i*2]<<8;
        if (pos+16 > last) return false;
    }
    return true;
}
