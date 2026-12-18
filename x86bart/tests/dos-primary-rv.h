static bool bart_le_auth_kind(FILE *, const char *);
static bool bart_rv_call(const u8 *, u32, u32, u32 *, u8 *, u32);

static u8 *primary_packet;
static u32 primary_size, primary_pc;
static unsigned primary_completed, primary_refused;
static AotFn *primary_functions[MAX_FUNCTIONS];
static u8 primary_memory[4096 + AOT_RAM];

static u32 primary_step(AotState *s, u32 label) {
    u32 regs[32] = {0};
    u32 guest = 0x30001000;
    memcpy(primary_memory, s, 124);
    memcpy(primary_memory + 136, &guest, 4);
    memcpy(primary_memory + 4096, s->mem, AOT_RAM);
    regs[1] = 0xdead0000;
    regs[2] = 0x30000ff0;
    regs[10] = 0x30000000;
    regs[11] = label;
    if (!bart_rv_call(primary_packet + 80, primary_size, primary_pc, regs,
                      primary_memory, sizeof primary_memory)) {
        fprintf(stderr, "RV32I execution failed at %04x:%04x label %u\n",
                s->sel[1], s->eip, label);
        exit(EXIT_FAILURE);
    }
    memcpy(s, primary_memory, 124);
    memcpy(s->mem, primary_memory + 4096, AOT_RAM);
    if (regs[10] == AOT_LEAVE)
        primary_completed++;
    else if (regs[10] == AOT_INTERP)
        primary_refused++;
    else
        exit(EXIT_FAILURE);
    return regs[10];
}

static void primary_summary(void) {
    fprintf(stderr, "SIGNED RV32 completed=%u fallback=%u\n",
            primary_completed, primary_refused);
}

static bool primary_tables(Bart *module) {
    const u32 slot = 0x4a000000;
    u8 *payload = primary_packet + 80;
    const u32 *h = (const u32 *)payload;
    if (h[0] != 0x54524142 || h[1] != 1 || h[15] != primary_size ||
        !h[5] || h[5] > MAX_FUNCTIONS || h[8] >= h[5] ||
        h[3] >= h[4] || h[4] > AOT_RAM || h[7] < 14 || h[7] > 30 ||
        h[6] != (1u << (32 - h[7])))
        return false;
    const u32 sizes[] = {h[6] * 8, h[5] * 4, h[5] * 8, h[5] * 2, 4, h[4] - h[3]};
    for (unsigned j = 0; j < 6; j++) {
        u32 offset = h[9 + j] - slot;
        if (offset > primary_size || sizes[j] > primary_size - offset ||
            (j < 5 && (offset & (j == 3 ? 1u : 3u))))
            return false;
    }
    const u32 *functions = (const u32 *)(payload + (h[10] - slot));
    primary_pc = functions[0];
    if ((primary_pc & 3) || primary_pc - slot > primary_size - 4)
        return false;
    memcpy(module, h, 36);
    memcpy(&module->hint, payload + 128, sizeof module->hint);
    if (module->hint.segs[52] || !module->hint.count || module->hint.count > 51)
        return false;
    module->hash = (const AotEntry *)(payload + (h[9] - slot));
    module->fn = primary_functions;
    module->range = (const AotRange *)(payload + (h[11] - slot));
    module->segs = (const u16 *)(payload + (h[12] - slot));
    module->reloc = (const u32 *)(payload + (h[13] - slot));
    module->image = payload + (h[14] - slot);
    module->bytes = primary_size;
    for (unsigned i = 0; i < module->functions; i++) {
        if (functions[i] != primary_pc || module->range[i].lo < module->lo ||
            module->range[i].hi > module->hi ||
            module->range[i].lo >= module->range[i].hi)
            return false;
        primary_functions[i] = primary_step;
    }
    for (unsigned i = 0; i < module->slots; i++)
        if (module->hash[i].key && module->hash[i].fn >= module->functions)
            return false;
    unsigned words = (primary_size - (h[13] - slot)) / 4;
    for (unsigned i = 0; i < words; i++) {
        u32 pos = module->reloc[i];
        if (pos == 0x7fffffffu)
            return true;
        if (pos >= module->hi - module->lo - 1 ||
            (i && pos <= module->reloc[i - 1]))
            return false;
    }
    return false;
}

static void *bart_load(const char *path, size_t *bytes) {
    static Bart module;
    static bool registered;
    if (!registered) {
        atexit(primary_summary);
        registered = true;
    }
    free(primary_packet);
    primary_packet = NULL;
    if (!path)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (size >= 336 && size <= 80 + 0x300000 && !fseek(f, 0, SEEK_SET))
        primary_packet = malloc((size_t)size);
    bool ok = primary_packet && fread(primary_packet, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok)
        return NULL;
    FILE *signed_data = tmpfile();
    ok = signed_data && fwrite(primary_packet, 1, (size_t)size, signed_data) == (size_t)size &&
         !fseek(signed_data, 0, SEEK_SET) && bart_le_auth_kind(signed_data, "1");
    if (signed_data)
        fclose(signed_data);
    primary_size = (u32)size - 80;
    if (!ok || !primary_tables(&module))
        return NULL;
    *bytes = primary_size;
    return &module;
}
