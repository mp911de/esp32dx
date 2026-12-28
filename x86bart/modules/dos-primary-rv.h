static bool bart_file_sealed(FILE *, unsigned);
#include "bartfile.h"
#include "rv32.h"

enum { PRIMARY_IRQ = 0x47000000, PRIMARY_GUEST = 0x48000000, PRIMARY_CALLS = 0x50000000, PRIMARY_BYTES = 0x110000 };
static u8 *primary_packet;
static RvOp *primary_ops;
static u32 primary_size, primary_entry[MAX_FUNCTIONS];
static char primary_path[96];
static unsigned primary_completed, primary_refused;
static AotFn *primary_functions[MAX_FUNCTIONS];
static u32 primary_state[16384];

static bool primary_call(BartRv *m, u32 pc) {
    AotState *s = m->context;
    u32 *x = m->x, *a = x + 11, r = 0;
    s->df = (s32)primary_state[29];
    s->steps = (s32)primary_state[28];
    s->fault = primary_state[37];
    switch (pc - PRIMARY_CALLS < 4 * BARTFILE_ABI_SLOTS ? (pc - PRIMARY_CALLS) / 4 : BARTFILE_ABI_SLOTS) {
    case 0: r = aot_code_store(s, a[0], a[1]); break;
    case 1: r = aot_invalidate_if_range_hits_code(s, a[0], a[1]); break;
    case 2: r = aot_ld8(s, a[0]); break;
    case 3: r = aot_ld16(s, a[0]); break;
    case 4: r = aot_ld32(s, a[0]); break;
    case 5: r = aot_load_for_update8(s, a[0]); break;
    case 6: r = aot_load_for_update16(s, a[0]); break;
    case 7: r = aot_load_for_update32(s, a[0]); break;
    case 8: aot_st8(s, a[0], a[1]); break;
    case 9: aot_st16(s, a[0], a[1]); break;
    case 10: aot_st32(s, a[0], a[1]); break;
    case 11: r = aot_lods(s, a[0], a[1], a[2], a[3]); break;
    case 12: r = aot_movs(s, a[0], a[1], a[2], a[3], a[4], a[5]); break;
    case 13: {
        u32 *sp = (u32 *)rv_at(m, x[2], 12, false);
        u32 *pa = sp ? (u32 *)rv_at(m, sp[1], 4, true) : NULL, *pb = sp ? (u32 *)rv_at(m, sp[2], 4, true) : NULL;
        if (!pa || !pb) return false;
        r = aot_scan(s, a[0], a[1], a[2], a[3], a[4], a[5], a[6], sp[0], pa, pb);
        break;
    }
    case 14: r = aot_stos(s, a[0], a[1], a[2], a[3], a[4]); break;
    default: return false;
    }
    primary_state[37] = s->fault;
    primary_state[38] = s->done;
    x[10] = r;
    return true;
}

static u32 primary_run_entry(AotState *s, u32 label) {
    CPUI386 *cpu = s->cpu;
    const AotEntry *e = aot_search((s->sel[1] - s->rs) << 16 | s->eip);
    BartRv m = {
        .payload = primary_packet + 80, .size = primary_size, .ops = primary_ops,
        .areas = 3,
        .area = {{RV_RAM, sizeof(primary_state), (u8 *)primary_state, true},
                 {PRIMARY_GUEST, PRIMARY_BYTES, s->mem, true},
                 {PRIMARY_IRQ, 1, (u8 *)&cpu->intr, false}},
        .context = s, .call = primary_call, .allow_misaligned = true,
    };
    memcpy(primary_state, s, 124);
    primary_state[124 / 4] = PRIMARY_IRQ;
    primary_state[128 / 4] = s->idt0;
    primary_state[132 / 4] = s->flags_mask;
    primary_state[136 / 4] = PRIMARY_GUEST;
    primary_state[144 / 4] = s->vm;
    primary_state[148 / 4] = s->fault;
    primary_state[152 / 4] = s->done;
    primary_state[156 / 4] = s->code_lo;
    primary_state[160 / 4] = s->code_n;
    primary_state[164 / 4] = s->extra;
    m.x[1] = RV_END;
    m.x[2] = RV_RAM + sizeof(primary_state);
    m.x[10] = RV_RAM;
    m.x[11] = label;
    if (!e || e->label != label || !bart_rv_run(&m, primary_entry[e->fn], 0x7fffffff)) {
        printf("RV32 execution failed at %04x:%04x label %u pc=%x\n",
               s->sel[1], s->eip, label, m.pc);
        exit(EXIT_FAILURE);
    }
    memcpy(s, primary_state, 124);
    s->irq = &cpu->intr;
    s->fault = primary_state[37];
    s->done = primary_state[38];
    s->extra = primary_state[41];
    if (m.x[10] == AOT_INTERP)
        primary_refused++;
    else if (m.x[10] <= AOT_FAULT)
        primary_completed++;
    else
        exit(EXIT_FAILURE);
    return m.x[10];
}

static void primary_append_sites(void) {
    const char *path = getenv("BART_RV_SITES");
    FILE *f = path && primary_ops ? fopen(path, "a") : NULL;
    for (u32 i = 0; f && i < primary_size / 2; i++)
        if (primary_ops[i].known)
            fprintf(f, "%s %x\n", primary_path, 2 * i);
    if (f)
        fclose(f);
}

static void primary_summary(void) {
    primary_append_sites();
    fprintf(stderr, "MODULE RV32 completed=%u fallback=%u\n",
            primary_completed, primary_refused);
}

static bool primary_bind_tables(Bart *module) {
    const u32 slot = 0x4a000000;
    u8 *payload = primary_packet + 80;
    const u32 *h = (const u32 *)payload;
    if (h[0] != 0x54524142 || h[1] != 1 || h[15] != primary_size ||
        !h[5] || h[5] > MAX_FUNCTIONS || h[8] >= h[5] ||
        h[3] >= h[4] || h[4] > PRIMARY_BYTES || h[7] < 14 || h[7] > 30 ||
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
    memcpy(module, h, 36);
    memcpy(&module->hint, payload + 128, sizeof module->hint);
    if (module->hint.segs[HINT_MODE] > BART_HMA || !module->hint.count || module->hint.count > 51)
        return false;
    module->hash = (const AotEntry *)(payload + (h[9] - slot));
    module->fn = primary_functions;
    module->range = (const AotRange *)(payload + (h[11] - slot));
    module->segs = (const u16 *)(payload + (h[12] - slot));
    module->reloc = (const u32 *)(payload + (h[13] - slot));
    module->image = payload + (h[14] - slot);
    module->bytes = primary_size;
    for (unsigned i = 0; i < module->functions; i++) {
        primary_entry[i] = functions[i];
        if ((functions[i] & 1) || functions[i] - slot > primary_size - 4 || module->range[i].lo < module->lo ||
            module->range[i].hi > module->hi ||
            module->range[i].lo >= module->range[i].hi)
            return false;
        primary_functions[i] = primary_run_entry;
    }
    for (unsigned i = 0; i < module->slots; i++)
        if (module->hash[i].key && module->hash[i].fn >= module->functions)
            return false;
    unsigned words = (primary_size - (h[13] - slot)) / 4;
    for (unsigned i = 0; i < words; i++) {
        u32 pos = AOT_AT(module->reloc[i]);
        if (pos == 0x7fffffffu)
            return true;
        if (pos >= module->hi - module->lo ||
            (i && pos <= AOT_AT(module->reloc[i - 1])))
            return false;
    }
    return false;
}

static void bart_unload(void) {
    static bool registered;
    if (!registered) {
        atexit(primary_summary);
        registered = true;
    }
    primary_append_sites();
    free(primary_packet);
    free(primary_ops);
    primary_packet = NULL;
    primary_ops = NULL;
}

static void *bart_load(const char *path, size_t *bytes) {
    static Bart module;
    bart_unload();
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
         bart_file_sealed(signed_data, 1);
    if (signed_data)
        fclose(signed_data);
    primary_size = (u32)size - 80;
    snprintf(primary_path, sizeof(primary_path), "%s", path);
    if (!ok || !primary_bind_tables(&module))
        return NULL;
    primary_ops = calloc(primary_size / 2 + 1, sizeof(*primary_ops));
    for (u32 i = 0; i < BARTFILE_ABI_SLOTS; i++) {
        const u32 to = PRIMARY_CALLS + 4 * i;
        memcpy(primary_packet + 80 + BARTFILE_ABI_OFFSET + 4 * i, &to, 4);
    }
    *bytes = primary_size;
    return &module;
}
