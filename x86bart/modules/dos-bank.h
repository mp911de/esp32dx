enum { BART_DOS_BANK = 7 };

static u32 bank_u32(const u16 *p) {
    return p[0] | ((u32)p[1] << 16);
}

static bool bank_valid(const BartHint *h) {
    static const u8 empty[32] = {0};
    return h->count == 1 && h->segs[0] == h->segs[HINT_BANK_SEGMENT] &&
           memcmp(h->segs + 1, empty, sizeof empty) && memcmp(h->segs + HINT_BANK_PROGRAM, empty, sizeof empty) &&
           h->segs[HINT_BANK_ORDINAL] < h->segs[HINT_BANK_COUNT] &&
           bank_u32(h->segs + HINT_BANK_FIRST) <= bank_u32(h->segs + HINT_BANK_LAST);
}

static bool bank_in_range(const BartHint *h, u32 key) {
    return bank_u32(h->segs + HINT_BANK_FIRST) <= key && key <= bank_u32(h->segs + HINT_BANK_LAST);
}

static bool bank_has_key(const char *path, u32 key) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    u32 h[16];
    bool found = false;
    if (!fseek(f, 80, SEEK_SET) && fread(h, sizeof h, 1, f) == 1 &&
        h[7] >= 14 && h[7] <= 30 && h[6] == (1u << (32 - h[7])) &&
        h[15] <= 0x300000 && h[9] - 0x4a000000u <= h[15] &&
        h[6] <= (h[15] - (h[9] - 0x4a000000u)) / sizeof(AotEntry)) {
        u32 index = key * 0x9e3779b1u >> h[7];
        u32 table = 80 + h[9] - 0x4a000000u;
        if (!fseek(f, table + index * sizeof(AotEntry), SEEK_SET)) {
            for (u32 n = 0; n < h[6]; n++) {
                AotEntry e;
                if (fread(&e, sizeof e, 1, f) != 1 || !e.key) break;
                if (e.key == key) {
                    found = e.fn > 0 && e.fn < h[5];
                    break;
                }
                if (++index == h[6]) {
                    if (fseek(f, table, SEEK_SET)) break;
                    index = 0;
                }
            }
        }
    }
    fclose(f);
    return found;
}
