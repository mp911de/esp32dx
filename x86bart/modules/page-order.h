#pragma once

enum { PAGE_ORDER_PAGES = 1 << (BARTFILE_LINEAR_BITS - 12), PAGE_ORDER_TABLES = PAGE_ORDER_PAGES / 1024, PAGE_ORDER_USED = 0x60, PAGE_ORDER_REST = 1 << 20, PAGE_ORDER_MOST = 1 << 24 };
static struct {
    u32 gen, top, cr3, moves, tried, rest, pages, table[PAGE_ORDER_TABLES + 1];
    bool ready, changed, split;
} page_order;

static bool page_order_is_table(u32 page)
{
    for (u32 i = 0; page && i <= PAGE_ORDER_TABLES; i++) if (page_order.table[i] == page) return true;
    return false;
}

static noinline void page_order_invalidate(void)
{
    for (u32 i = 0; i <= PAGE_ORDER_TABLES; i++) {
        const u32 page = page_order.table[i];
        page_order.table[i] = 0;
        program_unwatch(page);
    }
    page_order.changed = true;
}

static noinline void page_order_note_write(u32 from, u32 to)
{
    const u32 first = from % 4096 / 4, last = (to - 1) % 4096 / 4, lo = (program_open_ram.lo >> 12) % PAGE_ORDER_PAGES, n = (program_open_ram.bytes + 3) >> 12;
    bool changed = page_order.table[PAGE_ORDER_TABLES] == from >> 12 && last >= page_order.top * PAGE_ORDER_TABLES && first < (page_order.top + 1) * PAGE_ORDER_TABLES;
    for (u32 i = 0; i < PAGE_ORDER_TABLES; i++) changed |= page_order.table[i] == from >> 12 && i * 1024 + last >= lo && i * 1024 + first < lo + n;
    if (changed) page_order_invalidate();
    else page_order.split = true;
}

static u32 page_order_mapped_page(CPUI386 *cpu, u32 page)
{
    enum { OPEN = 7, READ = 0x20 };
    const u32 table = page_order.table[page >> 10];
    if (!table) return 0;
    const u32 pde = ((const u32 *)(cpu->phys_mem + (page_order.table[PAGE_ORDER_TABLES] << 12)))[page_order.top * PAGE_ORDER_TABLES + (page >> 10)];
    const u32 pte = ((const u32 *)(cpu->phys_mem + (table << 12)))[page & 1023], at = cpui386_phys_to_host(pte & ~4095u);
    if ((pte & OPEN) != OPEN || at >> 12 < BART_MOVE_FROM || at >> 12 >= BART_MOVE_PAGES || at >= (u32)cpu->phys_mem_size || bart_page_is_watched(at)) return 0;
    return at | (pde & READ ? pte & PAGE_ORDER_USED : 0);
}

static void page_order_watch_tables(CPUI386 *cpu)
{
    enum { OPEN = 7, LARGE = 0x80 };
    const u32 root = cpui386_phys_to_host(cpu->cr3 & ~4095u);
    page_order_invalidate();
    if (root < (u32)cpu->phys_mem_size) {
        page_order.table[PAGE_ORDER_TABLES] = root >> 12;
        for (u32 i = 0; i < PAGE_ORDER_TABLES; i++) {
            const u32 pde = ((const u32 *)(cpu->phys_mem + root))[page_order.top * PAGE_ORDER_TABLES + i], at = cpui386_phys_to_host(pde & ~4095u);
            if ((pde & (OPEN | LARGE)) == OPEN && at < (u32)cpu->phys_mem_size) page_order.table[i] = at >> 12;
        }
    }
    for (u32 i = 0; i <= PAGE_ORDER_TABLES; i++) if (page_order.table[i]) program_watch(cpu, page_order.table[i]);
}

static u32 page_order_count_free_frames(const CPUI386 *cpu, u32 from, u32 most)
{
    u32 n = 0;
    while (n < most && from + n < BART_MOVE_PAGES && from + n < (u32)cpu->phys_mem_size >> 12 && !bart_page_is_watched((from + n) << 12)) n++;
    return n;
}

static bool page_order_move_frame(CPUI386 *cpu, u32 page, u32 to, u32 placed, u32 n)
{
    const u32 is = page_order_mapped_page(cpu, page), at = is >> 12;
    if ((is & PAGE_ORDER_USED) != PAGE_ORDER_USED) return false;
    if (at == to) return true;
    if (bart_page_moves_off || at - placed < n || to < BART_MOVE_FROM || !page_order_count_free_frames(cpu, to, 1)) return false;
    bart_page_swap(cpu, at, to);
    return true;
}

static void page_order_flush_tlb(CPUI386 *cpu)
{
    if (page_order.moves == bart_page_swap_count) return;
    page_order.moves = bart_page_swap_count;
    tlb_clear(cpu);
    ftlb_check(cpu);
}

static void page_order_extend_run(CPUI386 *cpu)
{
    u32 from = program_open_ram.lo >> 12, to = from + ((program_open_ram.bytes + 3) >> 12), at = (u32)((program_open_ram.at + program_open_ram.lo - (uintptr_t)cpu->phys_mem) >> 12);
    if (from == to) return;
    while (to % PAGE_ORDER_PAGES && page_order_move_frame(cpu, to % PAGE_ORDER_PAGES, at + to - from, at, to - from)) to++;
    while (from % PAGE_ORDER_PAGES && page_order_move_frame(cpu, (from - 1) % PAGE_ORDER_PAGES, at - 1, at, to - from)) from--, at--;
    program_open_ram.lo = from << 12;
    program_open_ram.bytes = ((to - from) << 12) - 3;
    page_order_flush_tlb(cpu);
}

static void page_order_make_contiguous(CPUI386 *cpu, u32 from, u32 n, u32 to)
{
    if (to < BART_MOVE_FROM || page_order_count_free_frames(cpu, to, n) < n) {
        u32 best = 0;
        for (u32 at = BART_MOVE_FROM, room; at < BART_MOVE_PAGES && best < n; at += room + 1) if ((room = page_order_count_free_frames(cpu, at, n)) > best) best = room, to = at;
        n = best;
    }
    for (u32 i = 0; i < n; i++) page_order_move_frame(cpu, from + i, to + i, 0, 0);
}

static void page_order_find_longest_run(CPUI386 *cpu)
{
    for (bool ordered = bart_page_moves_off;; ordered = true) {
        struct { u32 from, n, at; } open = { 0 }, whole = { 0 }, run = { 0 }, all = { 0 };
        for (u32 page = 0; page <= PAGE_ORDER_PAGES; page++) {
            const u32 is = page < PAGE_ORDER_PAGES ? page_order_mapped_page(cpu, page) : 0, at = is >> 12;
            if (is && !all.n++) all.from = page;
            if (!is) {
                if (all.n > whole.n) whole = all;
                all.n = 0;
            }
            const bool used = (is & PAGE_ORDER_USED) == PAGE_ORDER_USED;
            if (used && run.n && at == run.at + run.n) run.n++;
            else {
                if (run.n > open.n) open = run;
                run.from = page;
                run.at = at;
                run.n = used;
            }
        }
        page_order.pages = whole.n;
        program_open_ram.lo = page_order.top << BARTFILE_LINEAR_BITS | open.from << 12;
        program_open_ram.bytes = open.n ? (open.n << 12) - 3 : 0;
        program_open_ram.at = (uintptr_t)cpu->phys_mem + (open.at << 12) - program_open_ram.lo;
        if (ordered) return;
        page_order_make_contiguous(cpu, whole.from, whole.n, open.from - whole.from < whole.n ? open.at - (open.from - whole.from) : 0);
        if (page_order.moves == bart_page_swap_count) return;
        page_order_flush_tlb(cpu);
    }
}

static void page_order_reset(void)
{
    page_order_invalidate();
    page_order.ready = false;
    program_open_ram.bytes = 0;
    if (page_order.rest > PAGE_ORDER_REST) page_order.rest = PAGE_ORDER_REST;
}

static noinline void page_order_refresh(CPUI386 *cpu, u32 top)
{
    const u32 now = (u32)cpu->cycle;
    const bool same = page_order.ready && page_order.top == top && page_order.cr3 == cpu->cr3 && page_order.moves == bart_page_swap_count;
    if (same && page_order.gen == tlb_gen) return;
    if (page_order.ready && (!same || page_order.changed)) page_order_reset();
    if (page_order.ready) page_order_extend_run(cpu);
    page_order.gen = tlb_gen;
    if (page_order.ready && !page_order.split && (program_open_ram.bytes + 3) >> 12 >= page_order.pages) return;
    if (now - page_order.tried < page_order.rest) return;
    const u32 had = page_order.ready ? program_open_ram.bytes : 0;
    page_order.top = top;
    page_order.cr3 = cpu->cr3;
    page_order.moves = bart_page_swap_count;
    if (!page_order.ready) page_order_watch_tables(cpu);
    page_order_find_longest_run(cpu);
    page_order.rest = !page_order.ready || program_open_ram.bytes > had ? PAGE_ORDER_REST : page_order.rest < PAGE_ORDER_MOST ? 2 * page_order.rest : page_order.rest;
    page_order.tried = now;
    page_order.gen = tlb_gen;
    page_order.ready = true;
    page_order.changed = page_order.split = false;
}
