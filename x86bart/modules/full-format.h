enum {
    BART_FULL_CONTRACT_BASE = 1,
    BART_FULL_CONTRACT_COPY_WORDS = 2,
    BART_FULL_CONTRACT_COMPARE_BYTES = 3,
    BART_FULL_CONTRACT_DECODED = 4
};
enum { BART_FULL_FEATURES_COMPARE_BYTES = 1, BART_FULL_FEATURES_DECODED = 2 };
static bool bart_full_contract_valid(u32 contract, u32 features) {
    switch (contract) {
    case BART_FULL_CONTRACT_BASE:
    case BART_FULL_CONTRACT_COPY_WORDS:
        return true;
    case BART_FULL_CONTRACT_COMPARE_BYTES:
        return features == BART_FULL_FEATURES_COMPARE_BYTES;
    case BART_FULL_CONTRACT_DECODED:
        return features == BART_FULL_FEATURES_DECODED;
    default:
        return false;
    }
}
static bool bart_full_valid(const u32 h[16], const u8 *p, size_t bytes) {
    u32 base = 0x4a000000, last = h[4];
    if (bytes < 256 || bytes > 0x300000 || h[0] != 0x54524142 ||
        h[1] != 3 || h[3] || !last || last > 65536 || last > bytes - 256 ||
        !bart_full_contract_valid(h[5], h[7]) ||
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
