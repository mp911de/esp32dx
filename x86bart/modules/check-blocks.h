typedef struct {
    const char *name;
    u32 segment, base;
    bool flat;
} NeOrigin;
typedef struct {
    u8 *at;
    u32 size, before, after;
} NeStore;
static NeStore *ne_store;
static u32 ne_store_room;
static unsigned long long ne_checked, ne_mismatch;

static const u8 *ne_at(CPUI386 *cpu, u32 lin, u32 n) { return cpu->cpl ? bart_ne_page(cpu, lin, n) : le_page(cpu, lin, n); }

static void ne_note(AotState *s, u32 at, u32 size) {
    u8 *p = aot_fast_page(aot_cpu, at, size, 1);
    if (!p) return;
    if (ne_stores == ne_store_room) {
        ne_store_room = ne_store_room ? 2 * ne_store_room : 1024;
        ne_store = realloc(ne_store, ne_store_room * sizeof *ne_store);
        if (!ne_store) abort();
    }
    NeStore *e = &ne_store[ne_stores++];
    *e = (NeStore){ p, size };
    memcpy(&e->before, p, size);
}

static void ne_undo(u32 stores) {
    while (ne_stores > stores) {
        const NeStore *e = &ne_store[--ne_stores];
        memcpy(e->at, &e->before, e->size);
    }
}

static u32 ne_undefined(const u8 *p, u32 cl, u32 last, u32 undefined) {
    enum { ALL = OF | SF | ZF | AF | PF | CF };
    bool word = false;
    while (*p == 0x66 || *p == 0x67 || (*p & 0xe7) == 0x26 || (*p >= 0x64 && *p <= 0x65) || *p == 0xf0 || *p >= 0xf2 && *p <= 0xf3) word |= *p++ == 0x66;
    const u8 op = p[0], m = p[1], group = m >> 3 & 7;
    if ((op < 0x40 && (op & 7) < 6) || (op >= 0x80 && op <= 0x83)) {
        const u8 kind = op < 0x40 ? op >> 3 : group;
        return kind == 1 || kind == 4 || kind == 6 ? AF : 0;
    }
    if (op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9) return AF;
    if ((op >= 0x40 && op < 0x50) || ((op == 0xfe || op == 0xff) && group < 2)) return undefined & CF;
    if (op == 0x69 || op == 0x6b || (op == 0x0f && m == 0xaf)) return SF | ZF | AF | PF;
    const bool twice = op == 0x0f && (m == 0xa4 || m == 0xa5 || m == 0xac || m == 0xad);
    if (twice || op == 0xc0 || op == 0xc1 || (op >= 0xd0 && op <= 0xd3)) {
        const u32 bits = twice || op & 1 ? word ? 16 : 32 : 8;
        const u32 count = (twice ? m & 1 : op >= 0xd2) ? cl & 31 : op >= 0xd0 && !twice ? 1 : last & 31;
        if (!count) return undefined;
        if (!twice && group < 4) return (undefined & ~(OF | CF)) | (count > 1 ? OF : 0);
        return AF | (count > 1 ? OF : 0) | (count >= bits ? CF : 0) | (twice && count > bits ? ALL : 0);
    }
    if (op == 0xf6 || op == 0xf7) return group < 2 ? AF : group == 2 ? undefined : group == 3 ? 0 : group < 6 ? SF | ZF | AF | PF : ALL;
    if (op == 0x0f && (m == 0xa3 || m == 0xab || m == 0xb3 || m == 0xba || m == 0xbb)) return (undefined & ZF) | OF | SF | AF | PF;
    if (op == 0x0f && (m == 0xbc || m == 0xbd)) return ALL & ~ZF;
    if (op == 0x0f && (m == 0xb0 || m == 0xb1 || m == 0xc0 || m == 0xc1)) return 0;
    if (op == 0x27 || op == 0x2f) return OF;
    if (op == 0x37 || op == 0x3f) return OF | SF | ZF | PF;
    if (op == 0xd4 || op == 0xd5) return OF | AF | CF;
    if (op == 0xf5 || op == 0xf8 || op == 0xf9) return op == 0xf5 ? undefined : undefined & ~CF;
    if (op == 0x9e) return undefined & OF;
    return op == 0xa6 || op == 0xa7 || op == 0xae || op == 0xaf ? 0 : undefined;
}

typedef enum { NE_RECORD, NE_ROLL_BACK, NE_INTERPRET, NE_COMPARE, NE_VERIFIED } NeVerifyStep;

static bool ne_delays(const u8 *code) {
    if (*code == 0x66) code++;
    return *code == 0xfb || *code == 0x17 || (*code == 0x8e && (code[1] >> 3 & 7) == SEG_SS);
}

static bool ne_verify(CPUI386 *cpu, const NeOrigin *o, const AotState *s, u32 ret, int clocks, u32 extra) {
    const int steps = clocks - (int)extra;
    const u32 ip = cpu->next_ip;
    const unsigned long cycle = cpu->cycle;
    bool ok = true, same;
    u32 undefined = 0, flags;
    for (NeVerifyStep step = NE_RECORD; step != NE_VERIFIED;) switch (step) {
    case NE_RECORD:
        for (u32 i = 0; i < ne_stores; i++) memcpy(&ne_store[i].after, ne_store[i].at, ne_store[i].size);
        step = NE_ROLL_BACK;
        break;
    case NE_ROLL_BACK:
        for (u32 i = ne_stores; i--;) memcpy(ne_store[i].at, &ne_store[i].before, ne_store[i].size);
        step = NE_INTERPRET;
        break;
    case NE_INTERPRET:
        for (int i = 0; ok && i < steps; i++) {
            const u8 *code = ne_at(cpu, cpu->seg[SEG_CS].base + cpu->next_ip, 1);
            const u32 cl = cpu->gprx[1].r32, at = cpu->next_ip;
            cpu->ifetch.paddr = 0;
            const unsigned long before = cpu->cycle;
            fast_alone = i + 1 == steps;
            do ok = aot_interpret(cpu, 1); while (ok && cpu->repeating);
            if (code && ne_delays(code) && cpu->cycle - before == 2) i++;
            if (code) undefined = ne_undefined(code, cl, code[cpu->next_ip - at - 1 & 15], undefined);
        }
        fast_alone = false;
        cpu->ifetch.paddr = 0;
        ftlb_check(cpu);
        refresh_flags(cpu);
        cpu->cc.mask = 0;
        step = NE_COMPARE;
        break;
    case NE_COMPARE:
        flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400);
        same = ok && cpu->cycle - cycle == (unsigned long)clocks && cpu->next_ip == s->eip && !((cpu->flags ^ flags) & ~undefined);
        for (int i = 0; same && i < 8; i++) same = cpu->gprx[i].r32 == s->r[i];
        for (int i = 0; same && i < 6; i++) same = (cpu->seg[i].sel & 0xffff) == (s->sel[i] & 0xffff) && cpu->seg[i].base == s->base[i];
        for (u32 i = 0; same && i < ne_stores; i++) same = !memcmp(ne_store[i].at, &ne_store[i].after, ne_store[i].size);
        if (steps > 0) ne_checked += steps;
        if (!same && ne_mismatch++ < 40) {
            fprintf(stderr, "BART mismatch %s segment %u+%x steps=%d clocks=%d ret=%u ok=%d cycles=%ld ip=%x/%x flags=%x/%x undefined=%x", o->name,
                    o->segment, o->flat ? ip - o->base : ip, steps, clocks, ret, ok, (long)(cpu->cycle - cycle), cpu->next_ip, s->eip, cpu->flags, flags, undefined);
            for (int i = 0; i < 8; i++)
                if (cpu->gprx[i].r32 != s->r[i]) fprintf(stderr, " r%d=%x/%x", i, cpu->gprx[i].r32, s->r[i]);
            for (u32 i = 0; i < ne_stores; i++)
                if (memcmp(ne_store[i].at, &ne_store[i].after, ne_store[i].size))
                    fprintf(stderr, " [%x]=%x/%x:%u", (u32)(ne_store[i].at - cpu->phys_mem), le_word(ne_store[i].at), ne_store[i].after, ne_store[i].size);
            fputc('\n', stderr);
        }
        step = NE_VERIFIED;
        break;
    case NE_VERIFIED:
        break;
    }
    return ok;
}
