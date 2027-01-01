#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "direct-internal.h"
#include "qgen.h"

enum { ARENA = 1 << 22 };

typedef struct ArenaChunk {
    struct ArenaChunk *next;
    _Alignas(16) char data[];
} ArenaChunk;

typedef struct FreeOps {
    struct FreeOps *next;
} FreeOps;

static FreeOps *free_ops[32];
static char error[512];
static jmp_buf stop;
static ArenaChunk *arena_chunks;
static char *arena;
static size_t left;

_Noreturn void give_up(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(error, sizeof error, format, args);
    va_end(args);
    longjmp(stop, 1);
}

static void *arena_add_chunk(size_t size)
{
    ArenaChunk *c = calloc(1, sizeof *c + size);
    if (!c) give_up("out of memory");
    c->next = arena_chunks;
    arena_chunks = c;
    return c->data;
}

static void arena_release(void)
{
    for (ArenaChunk *next; arena_chunks; arena_chunks = next) {
        next = arena_chunks->next;
        free(arena_chunks);
    }
    left = 0;
    memset(free_ops, 0, sizeof free_ops);
    lower_reset();
    trace_reset();
}

void *take(size_t size)
{
    size = (size + 15) & ~(size_t)15;
    if (size > ARENA / 4) return arena_add_chunk(size);
    if (size > left) {
        arena = arena_add_chunk(ARENA);
        left = ARENA;
    }
    left -= size;
    return arena + left;
}

void *xrealloc(void *old, size_t size)
{
    void *now = realloc(old, size);
    if (!now) give_up("out of memory");
    return now;
}

static int free_ops_class(int room) { return 31 - __builtin_clz((unsigned)room / 8 + 1); }

void ops_recycle(const Ops *list)
{
    if (!list->room) return;
    FreeOps *now = (FreeOps *)list->op, **to = &free_ops[free_ops_class(list->room)];
    now->next = *to;
    *to = now;
}

void push(Ops *list, Op op)
{
    if (list->n == list->room) {
        FreeOps **from = &free_ops[free_ops_class(list->room * 2 + 8)];
        Op *more = (Op *)*from;
        if (more) *from = (*from)->next;
        else more = take((size_t)(list->room * 2 + 8) * sizeof *more);
        if (list->n) memcpy(more, list->op, (size_t)list->n * sizeof *more);
        ops_recycle(list);
        list->op = more;
        list->room = list->room * 2 + 8;
    }
    list->op[list->n++] = op;
}

void stream_byte(Stream *s, unsigned byte)
{
    if (s->size == s->room) {
        s->room = s->room * 2 + 256;
        s->data = realloc(s->data, s->room);
        if (!s->data) abort();
    }
    s->data[s->size++] = (uint8_t)byte;
}

void stream_number(Stream *s, uint32_t v)
{
    for (; v > 127; v >>= 7) stream_byte(s, (v & 127) | 128);
    stream_byte(s, v);
}

typedef struct {
    Stream *to;
    unsigned bits, fill, width;
} Packed;

static void pack(Packed *p, unsigned v)
{
    p->bits |= v << p->fill;
    p->fill += p->width;
    if (p->fill < 8) return;
    stream_byte(p->to, p->bits);
    p->bits = p->fill = 0;
}

static void pack_end(Packed *p)
{
    if (p->fill) stream_byte(p->to, p->bits);
}

typedef struct {
    int symbol, order, slot;
    long count;
} Call;

typedef struct {
    int instructions, body, head;
} Unit;

static FILE *out;
static Call *call;
static int ncall, roomcall;

static Call *called(int symbol)
{
    for (int i = 0; i < ncall; i++) if (call[i].symbol == symbol) return &call[i];
    if (ncall == roomcall) {
        roomcall = 2 * roomcall + 1024;
        Call *more = take((size_t)roomcall * sizeof *more);
        if (ncall) memcpy(more, call, (size_t)ncall * sizeof *more);
        call = more;
    }
    call[ncall] = (Call){ .symbol = symbol, .order = ncall };
    return &call[ncall++];
}

static int most_called(const void *a, const void *b)
{
    const Call *x = a, *y = b;
    return x->count != y->count ? (x->count < y->count ? 1 : -1) : x->order - y->order;
}

static void print_call(int symbol)
{
    char name[48];
    const Call *c = called(symbol);
    if (c->slot) fprintf(out, "cm.jalt %d\n", c->slot);
    else fprintf(out, "jal ra,%s\n", symbol_name(symbol, name));
}

static const char *const wide_reg[] = { "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8" };
static const struct { const char *reg; int at; } word_reg[] = { { "t6", 36 }, { "t5", 40 }, { "t4", 48 }, { "a7", 52 }, { "s9", 60 }, { "t3", 64 }, { "s10", AT_STEPS } };
static const char *const kept_reg[] = { "a6", "a7", "t3", "t4", "t5", "t6", "a1", "a2", "a3", "a5", "t0", "t2", "ra" };
_Static_assert(sizeof ((BartfileWords *)0)->saved == 4 * (sizeof kept_reg / sizeof *kept_reg) && sizeof ((BartfileWords *)0)->cells == 4 * CELLS, "working words");
static const char *const saved_reg[] = { "ra", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11" };
enum { KEPT = sizeof kept_reg / sizeof *kept_reg, SAVED = sizeof saved_reg / sizeof *saved_reg, KEPT_BY_STATE = 6 };

static int object_in(int at)
{
    for (uint32_t i = 0; i < IR_OBJECTS; i++)
        for (uint32_t base = IR_ES_BASE; base <= IR_GS_BASE; base++)
            if (at == state_offset(base) && fixed_register(base) && fixed_register(base) == fixed_register(IR_OBJECT0 + i)) return (int)i;
    return -1;
}

static void print_window(void);

static void state_registers(bool store)
{
    const char *const save = full_registers ? "sw" : "sh", *const load = full_registers ? "lw" : "lhu";
    for (int i = 0; i < GPRS; i++) fprintf(out, "%s %s,%d(s0)\n", store ? save : load, wide_reg[i], 4 * i);
    for (size_t i = 0; i < sizeof word_reg / sizeof *word_reg; i++) {
        if (full_registers && word_reg[i].at == state_offset(IR_DS_BASE)) {
            if (!store) fprintf(out, "lw t3,%d(s0)\n", BARTFILE_WORDS_MASK);
            continue;
        }
        const int object = full_registers ? object_in(word_reg[i].at) : -1;
        if (object < 0) fprintf(out, "%s %s,%d(s0)\n", store ? "sw" : "lw", word_reg[i].reg, word_reg[i].at);
        else if (!store) fprintf(out, "lw %s,%d(s0)\n", word_reg[i].reg, state_offset(IR_OBJECT0 + (uint32_t)object));
    }
    if (store) return;
    print_window();
    fprintf(out, "li a4,0xffff\n");
}

static void kept_registers(const char *op, int from)
{
    for (int i = from; i < KEPT; i++) fprintf(out, "%s %s,%d(s0)\n", op, kept_reg[i], AT_SAVE + 4 * i);
}

static void saved_registers(const char *op)
{
    for (int i = 0; i < SAVED; i++) fprintf(out, "%s %s,%d(sp)\n", op, saved_reg[i], 4 * i);
}

enum { DATA_SEGMENTS = 1 << IR_ES | 1 << IR_DS };

static unsigned repeat_code(const Helper *h) { return h->string | (unsigned)h->size << 8 | (unsigned)h->segment << 12 | (unsigned)h->equal << 16; }

static void print_flat(int segment, const char *state)
{
    fprintf(out, "lw a2,%d(%s)\nxor a2,a2,a4\nor a3,a3,a2\nlw a2,%d(%s)\nor a3,a3,a2\n", AT_OK + 24 * segment + 20, state, state_offset(IR_ES_BASE + (uint32_t)segment), state);
}

static void print_segment_check(bool handlers)
{
    fprintf(out, "li a3,0\nli a4,%d\n", FLAT_OK);
    for (int i = 0; i < 6; i++) if (flat_segments >> i & 1) print_flat(i, "a0");
    fprintf(out, "sw a3,%d(a0)\nbeqz a3,1f\nli a5,0\n", BARTFILE_AWAY);
    for (int i = 0; i < 6; i++) {
        if (!(flat_segments >> i & 1)) continue;
        fprintf(out, "li a3,0\n");
        print_flat(i, "a0");
        fprintf(out, "snez a3,a3\nslli a3,a3,%d\nor a5,a5,a3\n", i);
    }
    fprintf(out, "andi a2,a5,%d\nbeqz a2,4f\nlhu a3,0(a1)\nli a4,%d\nbeq a3,a4,4f\nli a4,%d\nandi a2,a5,%d\nbeq a3,a4,5f\nli a4,%d\nbne a3,a4,2f\nandi a2,a5,%d\n5:\nbnez a2,2f\n4:\n",
            DATA_SEGMENTS, BARTFILE_NO_DATA, BARTFILE_ONLY_ES, 1 << IR_ES, BARTFILE_ONLY_DS, 1 << IR_DS);
    fprintf(out, "andi a2,a5,%d\nbeqz a2,1f\n", 1 << STACK);
    if (handlers) fprintf(out, "lla a2,handlers\nsub a3,a1,a2\n3:\nlw a4,0(a2)\nbeqz a4,2f\nlw a5,4(a2)\naddi a2,a2,8\nsub a4,a3,a4\nbgeu a4,a5,3b\nj 1f\n");
    fprintf(out, "2:\naddi a1,a1,1\nsw a1,%d(a0)\nli a0,2\nret\n1:\n", BARTFILE_PC);
}

static void print_own_stack(void)
{
    char name[48];
    for (int kind = 0; kind < MEMORY_ROUTINES; kind++) {
        const int symbol = SYM_MEMORY + (1 + STACK) * MEMORY_ROUTINES + kind;
        if (!memory_used[symbol]) continue;
        symbol_name(symbol, name);
        fprintf(out, "%s_r:\nmv t0,ra\n%s:\nlw t1,%d(s0)\nbgeu a0,t1,interp\nlw t1,%d(s0)\nadd a0,a0,t1\n", name, name,
                AT_OK + 24 * STACK + 12 * (kind > 2) + 4 * (kind % 3), state_offset(IR_SS_BASE));
        fprintf(out, "j %s\n", symbol_name(SYM_MEMORY + kind, name));
    }
    for (int store = 0; store < 2; store++) {
        if (!near_stack_used[store]) continue;
        fprintf(out, "%s:\nlw t2,%d(s0)\nbgeu a0,t2,9f\nsub t2,t2,a0\nbgeu t1,t2,9f\nlw t2,%d(s0)\nadd a0,a0,t2\nj near_%s\n9:\nlw t2,%d(s0)\nli a0,0\njr t0\n",
                symbol_name(SYM_NEAR_STACK + store, name), AT_OK + 24 * STACK + 12 * store + 8, state_offset(IR_SS_BASE), store ? "store" : "load", BARTFILE_OPEN);
    }
}

static void print_window(void)
{
    if (paged) fprintf(out, "lw a6,%d(s0)\n", BARTFILE_PAGES);
    else fprintf(out, "lw t2,%d(s0)\nlw a6,%d(s0)\n", full_registers ? BARTFILE_OPEN : BARTFILE_STORE_FROM, full_registers ? BARTFILE_OPEN_BYTES : BARTFILE_STORE_TO);
}

static void print_plain(const char *value, int at)
{
    fprintf(out, "andi t1,%s,0xff\nli t2,0x01010101\nmul t1,t1,t2\nlw t2,%d(a0)\nxor t1,t1,t2\nand t1,t1,a6\nxor t1,t1,t2\nsw t1,%d(a0)\n", value, at, at);
}

static void print_marks(bool wide)
{
    fprintf(out, "li a0,1\n");
    for (int i = 0; i <= wide; i++) {
        if (i) fprintf(out, "addi t2,t1,1\n");
        fprintf(out, "srli t2,%s,%d\nadd t2,t2,a6\nsb a0,%d(t2)\n", i ? "t2" : "t1", BARTFILE_WINDOW_PIECE, BARTFILE_WINDOW_MARKS);
    }
    fprintf(out, "slli t1,t1,2\n");
}

static void print_video(int kind, bool cell)
{
    const bool load = kind < 6, wide = kind % 3 == 1;
    fprintf(out, "lui t1,0xa0\nsub t1,a0,t1\n");
    if (full_registers && !load && !cell) fprintf(out, "v_%d:\n", kind);
    fprintf(out, "lw a6,%d(s0)\n", BARTFILE_VIDEO);
    if (kind == 6) {
        fprintf(out, "lw t2,%d(a6)\nbgeu t1,t2,4f\n", BARTFILE_WINDOW_ONE);
        print_marks(false);
        fprintf(out, "lw a0,%d(a6)\nadd a0,a0,t1\n", BARTFILE_WINDOW_SPOT);
        print_window();
        fprintf(out, "%s\njr t0\n4:\n", cell ? "sub a0,a0,s11" : "sb a1,0(a0)");
    }
    fprintf(out, "lw t2,%d(a6)\nbgeu t1,t2,3f\n", (load ? BARTFILE_WINDOW_READ : BARTFILE_WINDOW_WRITE) + 4 * wide);
    if (load) {
        fprintf(out, "slli t1,t1,2\nlw t2,%d(a6)\nadd t1,t1,t2\nlw t2,%d(t1)\nsw t2,%d(a6)\nlw t2,%d(a6)\nadd t1,t1,t2\nlbu a0,0(t1)\n",
                BARTFILE_WINDOW_CELLS, 4 * wide, BARTFILE_WINDOW_LATCH, BARTFILE_WINDOW_PLANE);
        if (wide) fprintf(out, "lbu t2,4(t1)\nslli t2,t2,8\nor a0,a0,t2\n");
        if (cell) fprintf(out, "sw a0,%d(s0)\n", AT_CELL_VALUE);
    } else {
        print_marks(wide);
        fprintf(out, "lw a0,%d(a6)\nadd a0,a0,t1\nlw a6,%d(a6)\n", BARTFILE_WINDOW_CELLS, BARTFILE_WINDOW_MASK);
        print_plain("a1", 0);
        if (wide) {
            fprintf(out, "srli t1,a1,8\n");
            print_plain("t1", 4);
        }
    }
    print_window();
    if (cell) fprintf(out, "addi a0,s0,%d\nsub a0,a0,s11\n", AT_CELL_VALUE);
    fprintf(out, "jr t0\n3:\n");
    if (kind == 6) fprintf(out, "lw t2,%d(a6)\nbltu t1,t2,x_masked\n", BARTFILE_WINDOW_MASKED);
}

static void print_byte(int kind)
{
    char name[48];
    symbol_name(SYM_MEMORY + kind, name);
    fprintf(out, "b_%s:\nsrli t1,a0,17\naddi t1,t1,-5\nbnez t1,i_%s\nlui t1,0xa0\nsub t1,a0,t1\nlw a6,%d(s0)\nlw t2,%d(a6)\nbgeu t1,t2,1f\n", name, name, BARTFILE_VIDEO, BARTFILE_WINDOW_READ);
    fprintf(out, "slli t1,t1,2\nlw t2,%d(a6)\nadd t1,t1,t2\nlw t2,0(t1)\nsw t2,%d(a6)\nlw t2,%d(a6)\nadd t1,t1,t2\nlbu a0,0(t1)\n", BARTFILE_WINDOW_CELLS, BARTFILE_WINDOW_LATCH, BARTFILE_WINDOW_PLANE);
    print_window();
    fprintf(out, "jr %d(t0)\n1:\n", LOADED_BYTES);
    print_window();
    fprintf(out, "j i_%s\n", name);
}

static void print_drawn(void)
{
    fprintf(out, "x_drawn:\nbge a2,a1,1f\nmv a5,a1\nmv a1,a2\nmv a2,a5\n1:\nadd a2,a2,a3\nlw a3,%d(s0)\nlw a5,%d(a3)\nbgez a1,1f\nli a1,0\n1:\nbltu a2,a5,1f\naddi a2,a5,-1\n1:\n", BARTFILE_VIDEO, BARTFILE_WINDOW_ONE);
    fprintf(out, "srli a1,a1,%d\nslli a1,a1,2\nsrli a2,a2,%d\nadd a1,a1,a3\nadd a2,a2,a3\nli a5,0x01010101\n2:\nsw a5,%d(a1)\naddi a1,a1,4\nbgeu a2,a1,2b\njr t0\n", BARTFILE_WINDOW_PIECE + 2, BARTFILE_WINDOW_PIECE, BARTFILE_WINDOW_MARKS);
}

static void print_spread(const char *to, const char *from)
{
    fprintf(out, "mul %s,%s,a0\nand %s,%s,a4\nslli t0,%s,8\nsub %s,t0,%s\n", to, from, to, to, to, to, to);
}

static void print_masked(void)
{
    fprintf(out, "x_masked:\n");
    print_marks(false);
    fprintf(out, "lw a0,%d(a6)\nadd a0,a0,t1\nlw t2,%d(a6)\nli a4,0x01010101\nbnez t2,1f\n", BARTFILE_WINDOW_CELLS, BARTFILE_WINDOW_COLORS);
    fprintf(out, "andi t1,a1,0xff\nmul t1,t1,a4\nlw t2,%d(a6)\nlw a4,%d(a6)\nnot t2,t2\nand t1,t1,t2\nor t1,t1,a4\n2:\n", BARTFILE_WINDOW_SET_MASK, BARTFILE_WINDOW_SET_VALUE);
    fprintf(out, "lw t2,%d(a6)\nlw a4,%d(a6)\nxor t1,t1,t2\nand t1,t1,a4\nxor t1,t1,t2\n", BARTFILE_WINDOW_LATCH, BARTFILE_WINDOW_BITS);
    fprintf(out, "lw a4,%d(a6)\naddi t2,a4,1\nbeqz t2,3f\nlw t2,0(a0)\nxor t1,t1,t2\nand t1,t1,a4\nxor t1,t1,t2\n3:\nsw t1,0(a0)\nli a4,0xffff\n", BARTFILE_WINDOW_MASK);
    print_window();
    fprintf(out, "addi a0,s0,%d\nsub a0,a0,s11\njr t0\n", AT_CELL_VALUE);
    fprintf(out, "1:\nandi t1,a1,15\nli t2,0x204081\nmul t1,t1,t2\nand t1,t1,a4\nslli t2,t1,8\nsub t1,t2,t1\nj 2b\n");
}

static void print_graphics(void)
{
    fprintf(out, "x_mask:\nandi t2,t2,15\nsb t2,%d(a6)\nli t1,0x204081\nmul t1,t1,t2\nli a0,0x01010101\nand t1,t1,a0\nslli a0,t1,8\nsub t1,a0,t1\nsw t1,%d(a6)\n",
            BARTFILE_WINDOW_SEQUENCER + BARTFILE_SEQUENCER_MASK, BARTFILE_WINDOW_MASK);
    fprintf(out, "srli t1,t2,1\nsrli a0,t2,3\nsub t1,t1,a0\nlw a0,%d(a6)\nadd t1,t1,a0\nsw t1,%d(a6)\n", BARTFILE_WINDOW_CELLS, BARTFILE_WINDOW_SPOT);
    fprintf(out, "addi t1,t2,-1\nand t1,t1,t2\nseqz t1,t1\nsnez a0,t2\nand t1,t1,a0\nneg t1,t1\nsw t1,%d(a6)\nlw a0,%d(a6)\nand t1,t1,a0\nsw t1,%d(a6)\n",
            BARTFILE_WINDOW_SINGLE, BARTFILE_WINDOW_WRITE, BARTFILE_WINDOW_ONE);
    print_window();
    fprintf(out, "jr t0\n");
    fprintf(out, "x_bits:\nsb t2,%d(a6)\nli t1,0x01010101\nmul t1,t1,t2\nlw t2,%d(a6)\nand t1,t1,t2\nsw t1,%d(a6)\nlw a0,%d(a6)\nbnez a0,1f\naddi a0,t1,1\nbeqz a0,1f\n",
            BARTFILE_WINDOW_GRAPHICS + BARTFILE_GRAPHICS_BITS, BARTFILE_WINDOW_OPEN_BITS, BARTFILE_WINDOW_BITS, BARTFILE_WINDOW_WRITE);
    print_window();
    fprintf(out, "jr t0\n");
    fprintf(out, "x_set:\nandi t2,t2,15\nadd t1,t1,a6\nsb t2,%d(t1)\nlbu t1,%d(a6)\nlbu t2,%d(a6)\nand t2,t2,t1\nli a0,0x204081\nli a4,0x01010101\nsw t0,%d(s0)\n",
            BARTFILE_WINDOW_GRAPHICS, BARTFILE_WINDOW_GRAPHICS + 1, BARTFILE_WINDOW_GRAPHICS, AT_CELL_VALUE);
    print_spread("t1", "t1");
    print_spread("t2", "t2");
    fprintf(out, "lw t0,%d(s0)\nli a4,0xffff\nsw t1,%d(a6)\nsw t2,%d(a6)\nlw t1,%d(a6)\n1:\nlw a0,%d(a6)\nnot t1,t1\nor t1,t1,a0\nlw t2,%d(a6)\nbeqz t1,2f\nli t2,0\n",
            AT_CELL_VALUE, BARTFILE_WINDOW_SET_MASK, BARTFILE_WINDOW_SET_VALUE, BARTFILE_WINDOW_BITS, BARTFILE_WINDOW_SET_MASK, BARTFILE_WINDOW_PLAIN);
    fprintf(out, "2:\nsw t2,%d(a6)\nsnez t1,t2\nsub t1,t2,t1\nsw t1,%d(a6)\nlw t1,%d(a6)\nand t1,t1,t2\nsw t1,%d(a6)\n",
            BARTFILE_WINDOW_WRITE, BARTFILE_WINDOW_WRITE + 4, BARTFILE_WINDOW_SINGLE, BARTFILE_WINDOW_ONE);
    print_window();
    fprintf(out, "jr t0\n");
}

static void print_patched(int kind, const char *store, bool cell)
{
    if (full_registers) fprintf(out, "lw t1,0(a6)\nbne t1,t2,5f\n");
    fprintf(out, "andi t1,a0,%d\nslli t1,t1,2\nadd t1,t1,s0\nlw t1,%d(t1)\n", BARTFILE_PATCHES - 1, BARTFILE_PATCHED);
    if (kind > 6) fprintf(out, "lui t2,0x%x\nor t2,t2,a0\n", (kind - 6u) << 18);
    fprintf(out, "bne t1,%s,5f\n", kind > 6 ? "t2" : "a0");
    if (full_registers) fprintf(out, "lw t1,8(a6)\nadd a0,a0,t1\n");
    print_window();
    if (cell && full_registers) fprintf(out, "sub a0,a0,s11\n");
    if (!cell) fprintf(out, "%s%s,0(a0)\n", full_registers ? "" : "add a0,a0,s11\n", store);
    fprintf(out, "jr t0\n5:\n");
}

static const char *const page_access[] = { "lbu a0", "lhu a0", "lw a0", "lbu a0", "lhu a0", "lw a0", "sb a1", "sh a1", "sw a1" };

static void print_fill(int own, const char *miss, const char *end)
{
    fprintf(out, "slli t2,a0,10\nsrli t2,t2,18\nandi t2,t2,-16\nlw a6,%d(s0)\nadd a6,a6,t2\nlw t1,%d(a6)\nsrli t2,a0,12\nbne t1,t2,%s\n", BARTFILE_PAGES, own, miss);
    fprintf(out, "lw t1,8(a6)\nlw t2,%d(s0)\nsrli a6,a0,9\nandi a6,a6,-8\nadd a6,a6,t2\nsw t1,%d(a6)\nsw a6,%d(s0)\nli a6,0\nadd a0,a0,t1\n%s", BARTFILE_OPEN, own, BARTFILE_FILLED, end);
}

static const char region_check[] = "xor t1,a0,s11\nsrli t1,t1,%d\nbnez t1,%s\n";

static void print_near(bool store)
{
    fprintf(out, "near_%s:\nadd t2,a0,t1\nxor t2,t2,a0\nsrli t2,t2,12\nbnez t2,9f\nlw t2,%d(s0)\nbnez a6,8f\n", store ? "store" : "load", BARTFILE_OPEN);
    if (store) fprintf(out, "srli t1,a0,17\naddi t1,t1,-5\nbeqz t1,9f\n");
    fprintf(out, region_check, BARTFILE_LINEAR_BITS, "9f");
    fprintf(out, "srli t1,a0,9\nandi t1,t1,-8\nadd t1,t1,t2\nlw t1,%d(t1)\nbeqz t1,1f\nadd a0,a0,t1\njr t0\n1:\n", 4 * store);
    print_fill(4 * store, "2f", "jr t0\n");
    fprintf(out, "8:\nsub a0,a0,t2\nadd t1,t1,a0\nbgeu a0,a6,9f\nbgeu t1,a6,9f\nadd a0,a0,t2\nadd a0,a0,s11\njr t0\n2:\nli a6,0\n9:\nlw t2,%d(s0)\nli a0,0\njr t0\n", BARTFILE_OPEN);
}

static void print_linear(int kind, bool cell)
{
    const int last = (1 << kind % 3) - 1, own = 4 * (kind > 5);
    char way[8], other[16], miss[16], end[64];
    snprintf(way, sizeof way, "%c%d", cell ? 'i' : 'd', kind);
    snprintf(other, sizeof other, "r_%s", way);
    if (cell) snprintf(end, sizeof end, "sub a0,a0,s11\njr t0\n");
    else snprintf(end, sizeof end, "%s,0(a0)\njr t0\n", page_access[kind]);
    fprintf(out, "t_%s:\n", way);
    if (last == 1) fprintf(out, "andi t1,a0,1\nbnez t1,%s\n", other);
    if (kind == 6 || kind == 7) fprintf(out, "srli t1,a0,17\naddi t1,t1,-5\nbeqz t1,r_%s\n", way);
    if (last == 3) fprintf(out, "and t1,a0,t3\nbne t1,s11,%s\n", other);
    else fprintf(out, region_check, BARTFILE_LINEAR_BITS, other);
    fprintf(out, "srli t1,a0,9\nandi t1,t1,-8\nadd t1,t1,t2\nlw t1,%d(t1)\nbeqz t1,1f\nadd a0,a0,t1\n%s1:\n", own, end);
    if (own) {
        fprintf(out, "srli t1,a0,9\nandi t1,t1,-8\nadd t1,t1,t2\nlw a6,0(t1)\nbeqz a6,1f\nandi t1,a0,%d\nslli t1,t1,2\nadd t1,t1,s0\nlw t1,%d(t1)\n", BARTFILE_PATCHES - 1, BARTFILE_PATCHED);
        if (kind > 6) fprintf(out, "lui t2,0x%x\nxor t1,t1,t2\nlw t2,%d(s0)\n", (kind - 6u) << 18, BARTFILE_OPEN);
        fprintf(out, "bne t1,a0,1f\nadd a0,a0,a6\nli a6,0\n%s1:\n", end);
    }
    snprintf(miss, sizeof miss, "%c_%s", own ? 'm' : 'r', way);
    print_fill(own, miss, end);
}

static void print_page(int kind, bool cell)
{
    static const char *const *const access = page_access;
    const int last = (1 << kind % 3) - 1;
    if (full_registers) fprintf(out, "r_%c%d:\n", cell ? 'i' : 'd', kind);
    if (!paged && !full_registers && kind < 6) {
        fprintf(out, "lw t1,%d(s0)\nbgeu a0,t1,3f\n", BARTFILE_RAM_END);
        if (!cell) fprintf(out, "add a0,a0,s11\n%s,0(a0)\n", access[kind]);
        fprintf(out, "jr t0\n3:\n");
    }
    const bool first = !paged && kind > 5 && last < 3;
    if (first) print_video(kind, cell);
    if (!paged) fprintf(out, first ? "srli t1,t1,17\nbeqz t1,2f\n" : "srli t1,a0,17\naddi t1,t1,-5\nbeqz t1,2f\n");
    if (last) fprintf(out, "addi t2,a0,%d\n", last);
    fprintf(out, "slli t2,%s,10\nsrli t2,t2,18\nandi t2,t2,-16\n", last ? "t2" : "a0");
    if (!paged) fprintf(out, "lw a6,%d(s0)\n", BARTFILE_PAGES);
    fprintf(out, "add a6,a6,t2\nlw t1,%d(a6)\nsrli t2,a0,12\nbne t1,t2,1f\nlw t1,8(a6)\n", kind < 6 ? 0 : 4);
    print_window();
    fprintf(out, "add a0,a0,t1\n");
    fprintf(out, cell ? "sub a0,a0,s11\njr t0\n1:\n" : "%s,0(a0)\njr t0\n1:\n", access[kind]);
    if (full_registers && kind > 5) fprintf(out, "m_%c%d:\n", cell ? 'i' : 'd', kind);
    if (!paged && kind > 5) print_patched(kind, access[kind], cell);
    if (!paged) print_window();
    for (int again = 0; again < 2 - paged; again++) {
        if (again == !paged) {
            fprintf(out, "2:\n");
            if (!first && last < 3) print_video(kind, cell);
            if (paged || last < 3 || (full_registers && kind < 6)) print_window();
        }
        fprintf(out, "lui t1,0x4a000\nlw t1,%d(t1)\nj x_%s%s\n", BARTFILE_ABI_OFFSET + 4 * kind, cell ? "i" : "", kind < 6 ? "slow" : "store");
    }
}

static void print_paged_memory(void)
{
    static const char *const home[] = { "", "a7", NULL, "s9", "t3", NULL, NULL };
    char name[48];
    for (int i = 0; i < NO_SEGMENT * MEMORY_ROUTINES; i++) {
        const int segment = i / MEMORY_ROUTINES, kind = i % MEMORY_ROUTINES;
        if (!memory_used[i]) continue;
        symbol_name(SYM_MEMORY + i, name);
        fprintf(out, "%s_r:\nmv t0,ra\n%s:\n", name, name);
        if (segment) fprintf(out, "lw t1,%d(s0)\nbgeu a0,t1,interp\n", AT_OK + 24 * (segment - 1) + 12 * (kind > 2) + 4 * (kind % 3));
        if (!home[segment]) fprintf(out, "lw t1,%d(s0)\nadd a0,a0,t1\n", state_offset(IR_ES_BASE + (uint32_t)segment - 1));
        else if (segment) fprintf(out, "add a0,a0,%s\n", home[segment]);
        fprintf(out, "j p_%d\n", kind);
    }
    for (int kind = 0; kind < MEMORY_ROUTINES; kind++) {
        fprintf(out, "p_%d:\n", kind);
        print_page(kind, false);
    }
}

static void print_flags(const Helper *h)
{
    const bool carry = h->code == IR_OP_FLAGS_C;
    if (carry) fprintf(out, "addi a0,t4,-14\nsltiu t1,a0,3\nbnez t1,3f\naddi a0,t4,-22\nsltiu t1,a0,4\nbnez t1,1f\naddi a0,t4,-26\nsltiu t1,a0,8\nbnez t1,2f\n"
                            "addi a0,t4,-1\nbeqz a0,2f\naddi a0,t4,-6\nsltiu t1,a0,3\nbnez t1,4f\naddi a0,t4,-38\nsltiu t1,a0,4\nbnez t1,2f\naddi a0,t4,-35\nbeqz a0,8f\n");
    if (h->string) fprintf(out, "la t1,h_flags_%u\nj x_flags\n", h->string);
    else fprintf(out, "la t1,h_flags_%s\nj x_flags\n", carry ? "c" : "all");
    if (carry) fprintf(out, "1:\nli a0,0\njr t0\n2:\nandi a0,t5,1\njr t0\n3:\nadd t1,t6,t5\nj 5f\n4:\nmv t1,t6\n5:\nbeqz a0,6f\naddi a0,a0,-1\nbnez a0,7f\n"
                            "slli t1,t1,16\nslli a0,t5,16\nsltu a0,t1,a0\njr t0\n6:\nslli t1,t1,24\nslli a0,t5,24\nsltu a0,t1,a0\njr t0\n"
                            "7:\nsltu a0,t1,t5\njr t0\n8:\nsrli a0,t5,15\nandi a0,a0,1\njr t0\n");
}

static void print_lookup(void)
{
    fprintf(out, "x_leave:\nblez s10,5f\n");
    if (full_registers) fprintf(out, "lw a1,%d(s0)\nbnez a1,5f\n", BARTFILE_AWAY);
    if (full_registers) fprintf(out, "lw a0,%d(s0)\n", state_offset(IR_EIP));
    else fprintf(out, "lw a2,%d(s0)\nlhu a0,%d(s0)\nslli a2,a2,16\nor a0,a0,a2\n", state_offset(IR_ES_BASE + 1) + 24, state_offset(IR_EIP));
    fprintf(out, "x_known:\nlw a2,%d(s0)\nli a1,%u\nmul a1,a1,a0\nsrli a1,a1,%d\nslli a1,a1,3\nadd a1,a1,a2\nlw a2,0(a1)\nlw a5,4(a1)\nbne a2,a0,4f\njr a5\n4:\nlw a2,8(a1)\nlw a5,12(a1)\nbne a2,a0,5f\njr a5\n5:\nli t1,3\n",
            BARTFILE_KNOWN, BARTFILE_HASH_MULTIPLIER, 32 - BARTFILE_KNOWN_BITS);
    const int sel = state_offset(IR_ES_BASE + 1) + 24;
    fprintf(out, "blez s10,x_exit\n");
    if (full_registers) fprintf(out, "lw a3,%d(s0)\nbnez a3,x_exit\nlw a2,%d(s0)\nsub a0,a0,a2\nsrli a2,a0,20\nbnez a2,x_exit\nlw a2,%d(s0)\nor a0,a0,a2\n", BARTFILE_AWAY, AT_RS, BARTFILE_FROM);
    else {
        fprintf(out, "lw a2,%d(s0)\n", sel);
        if (paged) fprintf(out, "lw a3,%d(s0)\nbne a3,a2,x_exit\n", BARTFILE_ONLY);
        fprintf(out, "lw a3,%d(s0)\nlhu a0,%d(s0)\nsub a2,a2,a3\nslli a2,a2,16\nor a0,a0,a2\n", BARTFILE_FROM, state_offset(IR_EIP));
    }
    fprintf(out, "lw a1,%d(s0)\nbeqz a1,x_exit\nsrli a2,a0,16\nsrli a3,a0,7\nxor a3,a3,a0\nxor a3,a3,a2\nlw a2,%d(s0)\nand a3,a3,a2\nslli a3,a3,5\nadd a1,a1,a3\nsrli a0,a0,3\nli t0,%d\n",
            BARTFILE_ENTRIES, BARTFILE_SETS, BARTFILE_WAYS);
    fprintf(out, "1:\nlw a2,0(a1)\nlw a3,4(a1)\nsrli a5,a2,3\nbne a5,a0,2f\nslli a5,a3,12\nbnez a5,3f\n"
                 "2:\naddi a1,a1,%d\naddi t0,t0,-1\nbnez t0,1b\nj x_exit\n", BARTFILE_ENTRY);
    fprintf(out, "3:\nandi a2,a2,7\nsrli a3,a3,20\nslli a3,a3,3\nor a3,a3,a2\nlw a2,%d(s0)\nadd a3,a3,a2\nlbu a2,0(a3)\nbeqz a2,x_exit\n"
                 "srli a5,a5,11\nlla a2,jump_table-%d\nadd a5,a5,a2\n", BARTFILE_ACCEPTED, BARTFILE_JUMPS);
    if (full_registers) fprintf(out, "lw a0,%d(s0)\n", state_offset(IR_EIP));
    else fprintf(out, "lw a2,%d(s0)\nlhu a0,%d(s0)\nslli a2,a2,16\nor a0,a0,a2\n", sel, state_offset(IR_EIP));
    fprintf(out, "lw a2,%d(s0)\nli t0,%u\nmul a1,t0,a0\nsrli a1,a1,%d\nslli a1,a1,3\nadd a1,a1,a2\nmul t0,t0,s10\nsrli t0,t0,31\nslli t0,t0,3\nadd a1,a1,t0\nsw a0,0(a1)\nsw a5,4(a1)\njr a5\n",
            BARTFILE_KNOWN, BARTFILE_HASH_MULTIPLIER, 32 - BARTFILE_KNOWN_BITS);
}

static void print_segment_link(void)
{
    static const struct { int from, to; } word[] = { { BARTFILE_SEGLINK_RS, AT_RS }, { BARTFILE_SEGLINK_FROM, BARTFILE_FROM }, { BARTFILE_SEGLINK_KNOWN, BARTFILE_KNOWN } };
    fprintf(out, "lw a2,%d(a1)\nli t1,3\nbeqz a2,x_exit\nsw a2,%d(s0)\n", 4 * BARTFILE_SEGLINK_SLOT, BARTFILE_AT_SLOT);
    for (size_t i = 0; i < sizeof word / sizeof *word; i++) fprintf(out, "lw a2,%d(a1)\nsw a2,%d(s0)\n", 4 * word[i].from, word[i].to);
    for (uint32_t i = 0; i < BARTFILE_OBJECTS; i++) {
        const int home = fixed_register(IR_OBJECT0 + i), reg = home ? home : 12;
        fprintf(out, "lw x%d,%d(a1)\nsw x%d,%d(s0)\n", reg, 4 * (int)(BARTFILE_SEGLINK_OBJECT + i), reg, state_offset(IR_OBJECT0 + i));
    }
    fprintf(out, "j x_known\n");
}

static uint32_t across_stub_count(const Ir *ir)
{
    uint32_t last = 0;
    if (!segmented) return BARTFILE_SLOTS_LINKED;
    for (int b = 0; full_registers && b < ir->nblock; b++) {
        const uint32_t segment = (ir->block[b].key - ir_offset(ir, ir->block[b].key)) >> 20;
        if (segment > last) last = segment;
    }
    return last <= BARTFILE_SEGLINKS ? last : 0;
}

static void print_across(uint32_t places)
{
    fprintf(out, "across:\n");
    for (uint32_t i = 0; i < places; i++) fprintf(out, "c.jal x_across\n");
    fprintf(out, "x_across:\n");
    if (places) fprintf(out, "lla a1,across+2\nsub a1,ra,a1\nslli a1,a1,4\nlw a2,%d(s0)\n%sadd a1,a1,a2\n", BARTFILE_LINKS, segmented ? "" : "li t1,3\nbeqz a2,x_exit\n");
}

static void print_next(uint32_t places)
{
    print_lookup();
    print_across(places);
    if (!segmented) {
        static const struct { int from, to; } word[] = {
            { BARTFILE_LINK_ACCEPTED, BARTFILE_ACCEPTED }, { BARTFILE_LINK_ENTRIES, BARTFILE_ENTRIES }, { BARTFILE_LINK_SETS, BARTFILE_SETS }, { BARTFILE_LINK_KNOWN, BARTFILE_KNOWN },
            { BARTFILE_LINK_RS, AT_RS }, { BARTFILE_LINK_RS, BARTFILE_FROM }, { BARTFILE_LINK_SLOT, BARTFILE_AT_SLOT },
        };
        fprintf(out, "lw a5,%d(a1)\nbeqz a5,x_exit\n", 4 * BARTFILE_LINK_ARRIVE);
        for (size_t i = 0; i < sizeof word / sizeof *word; i++) {
            if (!i || word[i].from != word[i - 1].from) fprintf(out, "lw a2,%d(a1)\n", 4 * word[i].from);
            fprintf(out, "sw a2,%d(s0)\n", word[i].to);
        }
        fprintf(out, "jr a5\n");
    } else if (full_registers) print_segment_link();
    fprintf(out, "x_arrive:\nlla a0,jump_table\ncsrw 0x017,a0\nj x_leave\n");
}

enum {
#include "../modules/abi.h"
};

static bool is_port(int i) { return (helper_at(i)->code == IR_OP_PORT_READ || helper_at(i)->code == IR_OP_PORT_WRITE) && helper_at(i)->size < 4; }

static void print_port_registers(const char *op)
{
    for (int i = 0; i < KEPT; i++) if (strcmp(kept_reg[i], "a6") && strcmp(kept_reg[i], "t2")) fprintf(out, "%s %s,%d(s0)\n", op, kept_reg[i], AT_SAVE + 4 * i);
}

static void print_port_value(int size)
{
    if (size == 1) fprintf(out, "andi s1,s1,-256\nor s1,s1,a0\n");
    else if (full_registers) fprintf(out, "srli s1,s1,16\nslli s1,s1,16\nor s1,s1,a0\n");
    else fprintf(out, "mv s1,a0\n");
}

static void print_port(const Helper *h)
{
    const bool load = h->code == IR_OP_PORT_READ;
    if (!load) {
        const int apart = BARTFILE_GRAPHICS_PORT - BARTFILE_SEQUENCER_PORT;
        fprintf(out, "blez s10,8f\nlhu t1,%d(s0)\naddi t1,t1,-%d\nsltiu t2,t1,%d\nbeqz t2,8f\n", AT_ARGS, BARTFILE_SEQUENCER_PORT, apart + 3 - h->size);
        fprintf(out, "lw t2,%d(s0)\nlw a6,%d(s0)\nbeqz t2,8f\nlw a0,%d(a6)\nbeqz a0,8f\n", BARTFILE_PORTS, BARTFILE_VIDEO, BARTFILE_WINDOW_CELLS);
        fprintf(out, "addi t1,t1,-%d\nbltz t1,4f\nbnez t1,%s\n", apart, h->size == 1 ? "3f" : "8f");
        if (h->size == 1) {
            fprintf(out, "andi t1,s1,15\nsb t1,%d(a6)\n7:\n", BARTFILE_WINDOW_INDEX);
            print_window();
            fprintf(out, "jr t0\n3:\nlbu t1,%d(a6)\nandi t2,s1,0xff\n", BARTFILE_WINDOW_INDEX);
        } else fprintf(out, "andi t1,s1,15\nsb t1,%d(a6)\nsrli t2,s1,8\nandi t2,t2,0xff\n", BARTFILE_WINDOW_INDEX);
        fprintf(out, "li a0,%d\nbeq t1,a0,x_bits\nsltiu a0,t1,2\nbnez a0,x_set\nj 8f\n4:\naddi t1,t1,%d\n", BARTFILE_GRAPHICS_BITS, apart);
        if (h->size == 1) {
            fprintf(out, "bnez t1,5f\nandi t1,s1,7\nsb t1,%d(a6)\nj 7b\n5:\naddi t1,t1,-1\nbnez t1,8f\nlbu t1,%d(a6)\nandi t2,s1,0xff\n", BARTFILE_WINDOW_SEQUENCER_INDEX, BARTFILE_WINDOW_SEQUENCER_INDEX);
        } else fprintf(out, "bnez t1,8f\nandi t1,s1,7\nsb t1,%d(a6)\nsrli t2,s1,8\nandi t2,t2,0xff\n", BARTFILE_WINDOW_SEQUENCER_INDEX);
        fprintf(out, "li a0,%d\nbeq t1,a0,x_mask\n8:\n", BARTFILE_SEQUENCER_MASK);
    } else if (h->size == 1) {
        fprintf(out, "blez s10,8f\nlhu t1,%d(s0)\nlw a0,%d(s0)\nbne t1,a0,8f\nbeqz a0,8f\nlw a6,%d(s0)\n", AT_ARGS, BARTFILE_STATUS, BARTFILE_VIDEO);
        fprintf(out, "csrr a0,cycle\nlw t1,%d(a6)\nlw t2,%d(a6)\nsub a0,a0,t1\nbgeu a0,t2,8f\nlbu a0,%d(a6)\nsw zero,%d(a6)\n",
                BARTFILE_WINDOW_HOLD, BARTFILE_WINDOW_HOLD + 4, BARTFILE_WINDOW_STATUS, BARTFILE_WINDOW_FLIP_FLOP);
        print_port_value(1);
        print_window();
        fprintf(out, "jr t0\n8:\n");
    }
    print_port_registers("sw");
    fprintf(out, "sw s10,%d(s0)\nlhu a1,%d(s0)\n", AT_STEPS, AT_ARGS);
    if (load) fprintf(out, "li a2,%d\n", h->size);
    else fprintf(out, "mv a2,s1\nli a3,%d\n", h->size);
    fprintf(out, "mv a0,s0\nlui t1,0x4a000\nlw t1,%d(t1)\njalr t1\nmv t1,%s\n", BARTFILE_ABI_OFFSET + 4 * (load ? aot_port_read : aot_port_write), load ? "a1" : "a0");
    print_port_registers("lw");
    print_window();
    fprintf(out, "li a4,0xffff\nbnez t1,1f\n");
    if (load) print_port_value(h->size);
    fprintf(out, "jr t0\n1:\nli a5,%d\nbeq t1,a5,x_exit\n", BARTFILE_REFUSED);
    if (load) print_port_value(h->size);
    fprintf(out, "lw a0,%d(s0)\n", AT_ARGS + 4);
    if (full_registers) fprintf(out, "lw a1,%d(s0)\nadd a0,a0,a1\n", AT_RS);
    fprintf(out, "sw a0,%d(s0)\nj x_exit\n", state_offset(IR_EIP));
}

static void print_enter(bool handlers)
{
    fprintf(out, "enter:\n");
    if (flat_segments) print_segment_check(handlers);
    fprintf(out, "addi sp,sp,-64\n");
    saved_registers("sw");
    fprintf(out, "mv s0,a0\nmv t1,a1\nlla a0,jump_table\ncsrw 0x017,a0\n");
    state_registers(false);
    fprintf(out, "lw s11,%d(s0)\njr t1\n", full_registers ? BARTFILE_OPEN_AT : BARTFILE_MEM);
}

static void print_exit(void)
{
    fprintf(out, "x_exit:\n");
    state_registers(true);
    fprintf(out, "x_out:\nsw ra,%d(s0)\nsw t0,%d(s0)\nmv a0,t1\n", BARTFILE_PC, BARTFILE_LINK);
    saved_registers("lw");
    fprintf(out, "addi sp,sp,64\nret\n");
}

static void print_stubs(bool handlers, bool drawn, uint32_t places)
{
    char name[48];
    if (!timer_clock) print_enter(handlers);
    print_next(places);
    fprintf(out, "interp_r:\nmv t0,ra\ninterp:\nli t1,2\nj x_exit\n"
                 "guard:\nblez s10,1f\nlhu a0,0(ra)\nlw a1,%d(s0)\nadd a0,a0,a1\nlbu a0,0(a0)\nbeqz a0,1f\njr 2(ra)\n"
                 "check:\nblez s10,1f\nret\n1:\nli t1,%d\n", BARTFILE_ACCEPTED, BARTFILE_RESUME);
    if (timer_clock) fprintf(out, "j x_exit\n");
    else print_exit();
    if (paged) print_paged_memory();
    for (int store = 0; full_registers && store < 2; store++) print_near(store);
    if (handlers) print_own_stack();
    for (int i = 0; !paged && i < MEMORY_ROUTINES; i++) {
        static const char *const access[] = { "lbu", "lhu", "lw", "lbu", "lhu", "lw", "sb", "sh", "sw" };
        const bool load = i < 6;
        symbol_name(SYM_MEMORY + i, name);
        fprintf(out, "%s_r:\nmv t0,ra\n%s:\n", name, name);
        if (full_registers) fprintf(out, "beqz a6,t_d%d\n", i);
        fprintf(out, "%s\nadd a0,a0,s11\n%s %s,0(a0)\njr t0\n1:\n",
                full_registers ? "sub t1,a0,t2\nbgeu t1,a6,1f" : load ? "bgeu a0,a6,1f" : "bltu a0,t2,1f\nbgeu a0,a6,1f", access[i], load ? "a0" : "a1");
        print_page(i, false);
        if (full_registers) print_linear(i, false);
    }
    for (int quick = 0; quick < 2 - paged; quick++) {
        for (int i = 0; quick && i < MEMORY_ROUTINES; i++) {
            symbol_name(SYM_MEMORY + i, name);
            fprintf(out, "i_%s:\n", name);
            if (full_registers) fprintf(out, "beqz a6,t_i%d\n", i);
            print_page(i, true);
            if (full_registers) print_linear(i, true);
        }
        fprintf(out, "x_%sstore:\nsw t1,%d(s0)\nla t1,x_write\nx_%sslow:\n", quick ? "i" : "", AT_CELL_VALUE, quick ? "i" : "");
        kept_registers("sw", 0);
        fprintf(out, "mv a2,a1\nmv a1,a0\nmv a0,s0\njalr t1\nmv t1,a1\n");
        kept_registers("lw", 0);
        fprintf(out, "li a4,0xffff\nbnez t1,x_exit\n");
        if (quick) fprintf(out, "sw a0,%d(s0)\naddi a0,s0,%d\nsub a0,a0,s11\n", AT_CELL_VALUE, AT_CELL_VALUE);
        fprintf(out, "jr t0\n");
    }
    fprintf(out, "x_write:\naddi sp,sp,-16\nsw ra,12(sp)\nlw t1,%d(s0)\njalr t1\nmv a1,a0\nlw ra,12(sp)\naddi sp,sp,16\nret\n", AT_CELL_VALUE);
    for (int i = 0; !paged && i < 2; i++) if (byte_load_used[i]) print_byte(3 * i);
    print_masked();
    if (drawn) print_drawn();
    bool writes = false;
    for (int i = 0; i < helper_count(); i++) writes |= is_port(i) && helper_at(i)->code == IR_OP_PORT_WRITE;
    if (writes) print_graphics();
    for (int i = 0; i < helper_count(); i++) {
        const bool pure = is_pure(i);
        char helper[32];
        helper_name(i, helper);
        fprintf(out, "c_%s_r:\nmv t0,ra\nc_%s:\n", helper, helper);
        if (pure && helper_at(i)->equal) {
            print_flags(helper_at(i));
            continue;
        }
        if (is_port(i)) {
            print_port(helper_at(i));
            continue;
        }
        if (helper_at(i)->code == IR_OP_REP)
            fprintf(out, "li t1,%u\nsw t1,%d(s0)\nlui t1,0x4a000\nlw t1,%d(t1)\n", repeat_code(helper_at(i)), AT_ARGS, BARTFILE_ABI_OFFSET + 4 * aot_repeat);
        else fprintf(out, "la t1,h_%s\n", helper);
        fprintf(out, "j x_%s\n", pure ? "pure" : "state");
    }
    for (int direct = 0; direct < 2; direct++) {
        fprintf(out, "x_%s:\n", direct ? "flags" : "pure");
        for (int i = KEPT_BY_STATE; i < KEPT; i++) if (kept_reg[i][0] != 't') fprintf(out, "sw %s,%d(s0)\n", kept_reg[i], AT_SAVE + 4 * i);
        if (direct) fprintf(out, "mv a0,t6\nmv a1,t5\nlw a2,%d(s0)\nmv a3,t4\n", state_offset(IR_CC_SRC2));
        for (int i = 0; i < 4 && !direct; i++) fprintf(out, "lw a%d,%d(s0)\n", i, AT_ARGS + 4 * i);
        fprintf(out, "jalr t1\n");
        for (int i = KEPT_BY_STATE; i < KEPT; i++) if (kept_reg[i][0] != 't') fprintf(out, "lw %s,%d(s0)\n", kept_reg[i], AT_SAVE + 4 * i);
        fprintf(out, "jr t0\n");
    }
    fprintf(out, "x_state:\n");
    state_registers(true);
    kept_registers("sw", KEPT_BY_STATE);
    fprintf(out, "lw a1,%d(s0)\nmv a0,s0\njalr t1\nmv t1,a0\n", AT_ARGS);
    kept_registers("lw", KEPT_BY_STATE);
    fprintf(out, "bnez t1,x_out\n");
    state_registers(false);
    fprintf(out, "lw a0,%d(s0)\njr t0\n", AT_ARGS);
}

static FILE *open_file(const char *work, const char *name)
{
    char path[FILENAME_MAX];
    snprintf(path, sizeof path, "%s/%s", work, name);
    FILE *f = fopen(path, "w");
    if (!f) give_up("cannot write %s into the working folder", name);
    return f;
}

static void close_file(FILE *f)
{
    const bool failed = ferror(f);
    if (fclose(f) || failed) give_up("cannot write into the working folder");
}

static const char zeros[] =
    "static inline u32 zeros(u32 x)\n{\n    u32 n = 0;\n"
    "    if (!(x >> 16)) n += 16, x <<= 16;\n    if (!(x >> 24)) n += 8, x <<= 8;\n    if (!(x >> 28)) n += 4, x <<= 4;\n"
    "    if (!(x >> 30)) n += 2, x <<= 2;\n    return n + !(x >> 31);\n}\n";

static const char division[] =
    "static u32 digit(u32 *high, u32 next, u32 v)\n{\n"
    "    const u32 top = v >> 16;\n    u32 q = *high / top, left = *high % top;\n"
    "    while (q >> 16 || q * (v & 0xffff) > (left << 16 | next)) {\n        q--;\n        left += top;\n        if (left >> 16) break;\n    }\n"
    "    *high = (*high << 16) + next - q * v;\n    return q;\n}\n"
    "static u32 divide(u32 high, u32 low, u32 v, u32 *rest)\n{\n"
    "    if (!high) {\n        *rest = low % v;\n        return low / v;\n    }\n"
    "    const u32 shift = zeros(v);\n    v <<= shift;\n    if (shift) high = high << shift | low >> (32 - shift);\n    low <<= shift;\n"
    "    const u32 q = digit(&high, low >> 16, v) << 16;\n    const u32 last = digit(&high, low & 0xffff, v);\n"
    "    *rest = high >> shift;\n    return q | last;\n}\n"
    "static bool divl(u32 *a, u32 *d, u32 v)\n{\n"
    "    if (*d >= v) return false;\n    *a = divide(*d, *a, v, d);\n    return true;\n}\n"
    "static bool idivl(u32 *a, u32 *d, u32 v)\n{\n"
    "    const bool below = *d >> 31, other = below != v >> 31;\n    const u64 n = (u64)*d << 32 | *a, size = below ? -n : n;\n"
    "    const u32 by = v >> 31 ? -v : v;\n    u32 rest;\n    if (size >> 32 >= by) return false;\n"
    "    const u32 q = divide(size >> 32, size, by, &rest);\n    if (q > 0x7fffffffu + other) return false;\n"
    "    *a = other ? -q : q;\n    *d = below ? -rest : rest;\n    return true;\n}\n";

static void write_helpers(const char *work)
{
    FILE *f = open_file(work, "direct_help.c");
    fprintf(f, "#define aot_cc_all h_flags_all\n#include \"aot_gen.h\"\n"
               "_Static_assert(sizeof(AotState) == %d && __builtin_offsetof(AotState, mem) == %d && __builtin_offsetof(AotState, steps) == %d && "
               "__builtin_offsetof(AotState, rs) == %d, \"layout\");\n"
               "#define A(i) (((u32 *)(s + 1))[i])\n#define OPEN(n) u32 h_##n(AotState *s) { LOAD();\n#define CLOSE ret = AOT_CONTINUE; goto out; WRITE_BACK_AND_RETURN(); }\n",
            AT_ARGS, BARTFILE_MEM, AT_STEPS, AT_RS);
    fprintf(f, "%s%s", zeros, division);
    for (int i = 0; i < helper_count(); i++) {
        const Helper *h = helper_at(i);
        char name[32];
        helper_name(i, name);
        if (is_pure(i) || h->code == IR_OP_REP || is_port(i)) continue;
        if (h->code == IR_OP_PORT_READ || h->code == IR_OP_PORT_WRITE) {
            if (h->code == IR_OP_PORT_READ) fprintf(f, "u32 h_%s(AotState *s) { const u64 got = aot_port_read(s, A(0) & 0xffff, %u); const u32 status = got >> 32; "
                                                       "if (status != AOT_INTERP) *(u%u __attribute__((may_alias)) *)s->r = got;", name, h->size, 8 * h->size);
            else fprintf(f, "u32 h_%s(AotState *s) { const u32 status = aot_port_write(s, A(0) & 0xffff, s->r[0], %u);", name, h->size);
            fprintf(f, " if (status == AOT_LEAVE) s->eip = A(1)%s; return status; }\n", full_registers ? " + s->rs" : "");
            continue;
        }
        if (h->code == IR_OP_GETENV) {
            fprintf(f, "u32 h_%s(AotState *s) { return A(0) < s->ok[%u][%u][%u] ? AOT_CONTINUE : AOT_INTERP; }\n", name, h->segment, h->equal, h->size >> 1);
            continue;
        }
        if (h->code == IR_OP_SYSTEM && h->string == AOT_SYSTEM_CLI) {
            fprintf(f, "u32 h_%s(AotState *s) { if ((s->sel[1] & 3) > (s->eflags >> 12 & 3)) return AOT_INTERP; s->eflags &= ~0x200u; return AOT_CONTINUE; }\n", name);
            continue;
        }
        if (h->code == IR_OP_SYSTEM && h->string == AOT_SYSTEM_ROOM && h->size) {
            const unsigned size = h->size, bytes = 8 * size;
            fprintf(f, "u32 h_%s(AotState *s) { const u32 low = %s(s->r[4] - %u), lin = s->base[2] + low;\n"
                       "if (low + %u < s->ok[2][1][%u] && ", name, full_registers ? "" : "(u16)", bytes, bytes - size, size >> 1);
            if (full_registers || paged) fprintf(f, "(lin & 4095) <= %u && ((u32 *)A(%d))[(lin >> 12 & %d) * 4 + 1] == lin >> 12", 4096 - bytes, (BARTFILE_PAGES - AT_ARGS) / 4, BARTFILE_PAGE_TAGS - 1);
            else fprintf(f, "lin >= s->store_from && lin + %u < A(%d)", bytes - 4, (BARTFILE_STORE_TO - AT_ARGS) / 4);
            fprintf(f, ") return AOT_CONTINUE;\ns->eip = A(0)%s; return aot_system(s, 0x%x, 0x%x, 0); }\n", full_registers ? " + s->rs" : "", h->string, (unsigned)AOT_ROOM(8, size, 0));
            continue;
        }
        if (h->code == IR_OP_SYSTEM) {
            if (full_registers && (h->string & 0x7f) <= IR_DS) {
                fprintf(f, "u32 h_%s(AotState *s) { const u32 status = aot_system(s, 0x%x, A(0), A(1)); u32 away = 0;", name, h->string);
                for (int k = 0; k < 6; k++) if (flat_segments >> k & 1) fprintf(f, " away |= (s->ok[%d][1][2] ^ 0x%xu) | s->base[%d];", k, FLAT_OK, k);
                fprintf(f, " A(%d) = away; return status; }\n", (BARTFILE_AWAY - AT_ARGS) / 4);
                continue;
            }
            fprintf(f, "u32 h_%s(AotState *s) { %sreturn aot_system(s, 0x%x, A(0), A(1)); }\n", name,
                    (h->string & 0x7f) < 6 ? "" : full_registers ? "s->eip = A(2) + s->rs; " : "s->eip = A(2); ", h->string);
            continue;
        }
        fprintf(f, "OPEN(%s) ", name);
        switch (h->code) {
        case IR_OP_NATIVE_INT:
            fprintf(f, "NATIVE_INT(0, A(0), A(0) + 2);");
            break;
        case IR_OP_NATIVE_POPF:
            fprintf(f, "NATIVE_POPF(A(0));");
            break;
        case IR_OP_NATIVE_STI:
            fprintf(f, "NATIVE_STI(0);");
            break;
        case IR_OP_NATIVE_IRET:
            fprintf(f, "NATIVE_IRET(0);");
            break;
        case IR_OP_DIV:
        case IR_OP_IDIV:
            if (!strcmp(name, "divl") || !strcmp(name, "idivl")) {
                fprintf(f, "if (!%s(&eax, &edx, A(0))) INTERP(0);", name);
                break;
            }
            fprintf(f, "if (rt_%s_bad(eax, edx, A(0))) INTERP(0); { u64 r = rt_%s(eax, edx, A(0)); eax = (u32)r; edx = (u32)(r >> 32); }", name, name);
            break;
        case IR_OP_AAM:
        case IR_OP_AAD:
            fprintf(f, "eax = rt_%s(eax, A(0)); cc_dst = eax & 0xff;", name);
            break;
        case IR_OP_RCL:
        case IR_OP_RCR:
            fprintf(f, "{ u64 r = rt_%s(A(0), A(1), cc_src); A(0) = (u32)r; cc_src = (u32)(r >> 32); }", name);
            break;
        case IR_OP_READ_EFLAGS:
            fprintf(f, "A(0) = cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | (s->eflags & ~0x30000u);");
            break;
        default:
            fprintf(f, "{ u64 r = rt_%s(eax, cc_all(cc_dst, cc_src, cc_src2, cc_op)); eax = (u32)r; cc_src = (u32)(r >> 32); }", name);
            break;
        }
        fprintf(f, " CLOSE\n");
    }
    close_file(f);
    f = open_file(work, "direct_pure.c");
    fprintf(f, "#include \"aot_gen.h\"\n"
               "u32 h_flags_all(u32 d, u32 a, u32 b, u32 op) {\n#define ONE(n) if (op == (n)) return aot_cc_inline(d, a, b, n, 1);\n"
               "ONE(OP_SUB + 1) ONE(OP_DEC + 1) ONE(OP_EFLAGS) ONE(OP_SHL + 1) ONE(OP_LOGIC + 1) ONE(OP_INC + 1) ONE(OP_ADD + 1) return aot_cc_inline(d, a, b, op, 1); }\n"
               "u32 h_flags_c(u32 d, u32 a, u32 b, u32 op) { return aot_cc_inline(d, a, b, op, 0); }\n"
               "%s"
               "u32 h_clz(u32 x, u32 none) { return x ? zeros(x) : none; }\nu32 h_ctz(u32 x, u32 none) { return x ? 31 - zeros(x & -x) : none; }\n", zeros);
    for (int i = 0; i < helper_count(); i++)
        if (helper_at(i)->code == IR_OP_FLAGS_ALL && helper_at(i)->string)
            fprintf(f, "u32 h_flags_%u(u32 d, u32 a, u32 b) { return aot_cc_inline(d, a, b, %u, 1); }\n", helper_at(i)->string, helper_at(i)->string);
    close_file(f);
    close_file(open_file(work, "aot_cfg.h"));
}

static int instructions_of(const Rv *rv)
{
    if (rv->code == R_LABEL) return 0;
    return rv->code == R_LI && !fits(rv->imm, 12) && (rv->imm & 0xfff) ? 2 : 1;
}

static void print_constants(const Item *it, const Shape *shape)
{
    unsigned first = 0;
    bool half = false;
    for (int i = 0; i < shape->params; i++) {
        const uint32_t v = it->value[i].v;
        if (shape->param[i] == P_BYTE) {
            if (half) fprintf(out, ".half %u\n", first | (v & 255) << 8);
            first = v & 255;
            half = !half;
        } else if (shape->param[i] == P_WORD) fprintf(out, ".half %u,%u\n", (unsigned)(v & 0xffff), (unsigned)(v >> 16));
        else fprintf(out, ".half %u\n", (unsigned)((shape->param[i] == P_PARAGRAPH ? v >> 4 : v) & 0xffff));
    }
}

static void print_branch(const Term *t, const char *taken, const char *next, bool next_follows, bool taken_follows)
{
    static const uint8_t opposite[IR_CONDS] = { [IR_EQ] = IR_NE, [IR_NE] = IR_EQ, [IR_LT] = IR_GE, [IR_GE] = IR_LT, [IR_LE] = IR_GT, [IR_GT] = IR_LE,
                                                [IR_LTU] = IR_GEU, [IR_GEU] = IR_LTU, [IR_LEU] = IR_GTU, [IR_GTU] = IR_LEU };
    static const uint8_t code[IR_CONDS] = { [IR_EQ] = R_BEQ, [IR_NE] = R_BNE, [IR_LT] = R_BLT, [IR_GE] = R_BGE, [IR_LE] = R_BGE, [IR_GT] = R_BLT,
                                            [IR_LTU] = R_BLTU, [IR_GEU] = R_BGEU, [IR_LEU] = R_BGEU, [IR_GTU] = R_BLTU };
    static const char *const name[] = { [R_BEQ] = "beq", [R_BNE] = "bne", [R_BLT] = "blt", [R_BGE] = "bge", [R_BLTU] = "bltu", [R_BGEU] = "bgeu" };
    int c = t->cond;
    if (t->kind == T_JUMP) {
        if (!next_follows) fprintf(out, "j %s\n", next);
        return;
    }
    if (taken_follows) {
        c = opposite[c];
        taken = next;
        next_follows = true;
    }
    int x = t->x.kind ? fixed_register(t->x.v) : REG_A0, y = is_zero(t->y) ? REG_ZERO : fixed_register(t->y.v);
    if (c == IR_GT || c == IR_LE || c == IR_GTU || c == IR_LEU) {
        const int was = x;
        x = y;
        y = was;
    }
    fprintf(out, "%s x%d,x%d,%s\n", name[code[c]], x, y, taken);
    if (!next_follows) fprintf(out, "j %s\n", next);
}

static void by_data(const Pick *pick, const int *expected, int *order)
{
    for (int data = 0, n = 0; n < pick->nbody; data++)
        for (int k = 0; k < 16; k++)
            for (int i = 0; i < pick->nbody; i++) if (pick->body[i].code.data == data && expected[i] == k) order[n++] = i;
}

static int last_instruction(const IrBlock *b)
{
    int at = -1;
    for (int i = 0; i < b->nop; i++) if (b->op[i].code == IR_OP_INSN) at = i;
    return at;
}

static bool shadows_next(const IrBlock *b)
{
    for (int i = last_instruction(b) + 1; i < b->nop; i++)
        if (b->op[i].code == IR_OP_NATIVE_STI || ((b->op[i].code == IR_OP_SETENV || b->op[i].code == IR_OP_SYSTEM) && (b->op[i].args[0].value & ~(uint64_t)AOT_SYSTEM_ANY) == IR_SEL2) ||
            (b->op[i].code == IR_OP_SYSTEM && b->op[i].args[0].value == AOT_SYSTEM_STI)) return true;
    return false;
}

int position(const Ir *ir, uint32_t key)
{
    int a = 0, b = ir->nblock - 1;
    while (a <= b) {
        const int m = (a + b) / 2;
        if (ir->block[m].key == key) return m;
        if (ir->block[m].key < key) a = m + 1;
        else b = m - 1;
    }
    return -1;
}

static bool interprets_first(const IrBlock *b)
{
    for (int i = 0, instructions = 0; i < b->nop && instructions < 2; i++) {
        instructions += b->op[i].code == IR_OP_INSN;
        const IrOpcode c = b->op[i].code;
        if (instructions < 2 && (c == IR_OP_INTERP || c == IR_OP_PORT_READ || c == IR_OP_PORT_WRITE)) return true;
    }
    return b->kind == IR_INTERP;
}

static bool joins_next(const Ir *ir, const int *function, int b, bool forward)
{
    const IrBlock *k = &ir->block[b];
    int to = -1;
    for (int i = last_instruction(k) + 1; i < k->nop; i++) {
        const IrOpcode c = k->op[i].code;
        if (c == IR_OP_JUMP && to < 0 && (k->op[i].args[0].kind == IR_ARG_MOVING_KEY || ir->segments)) to = position(ir, (uint32_t)k->op[i].args[0].value);
        else if (c == IR_OP_JUMP || c == IR_OP_BR || c == IR_OP_BRCOND || c == IR_OP_LABEL) return false;
    }
    return to >= (forward ? b + 1 : 0) && function[to] == function[b] && !interprets_first(&ir->block[to]);
}

static void interpret_last(const Ir *ir, IrBlock *b)
{
    const int at = last_instruction(b);
    const uint32_t ip = at < 0 ? ir_offset(ir, b->key) : (uint32_t)b->op[at].args[0].value, lazy = at < 0 ? 0 : (uint32_t)b->op[at].args[1].value;
    if (b->nop < at + 3) give_up("block %08x ends inside an interrupt shadow", b->key);
    for (int i = at + 1; i < b->nop; i++)
        if (b->op[i].code == IR_OP_LABEL) give_up("block %08x has a label behind an interrupt shadow", b->key);
    b->nop = at + 1;
    if (lazy)
        b->op[b->nop++] = (IrOp){ .code = IR_OP_MOV, .n = 3, .args = { { .kind = IR_ARG_NUMBER, .value = 32 }, { .kind = IR_ARG_REG, .value = IR_CC_OP },
                                                                       { .kind = IR_ARG_CONST, .value = lazy } } };
    b->op[b->nop++] = (IrOp){ .code = IR_OP_INTERP, .n = 1, .args = { { .kind = IR_ARG_HEX, .value = ip } } };
    if (at < 0) b->kind = IR_INTERP;
}

static void keep_shadows(Ir *ir, const int *function, bool forward)
{
    for (bool again = true; again;) {
        again = false;
        for (int b = 0; b < ir->nblock; b++) {
            if (!shadows_next(&ir->block[b]) || joins_next(ir, function, b, forward)) continue;
            interpret_last(ir, &ir->block[b]);
            again = true;
        }
    }
}

static bool mark(const Ir *ir, bool *to, uint32_t key)
{
    const int at = position(ir, key);
    if (at < 0 || to[at]) return false;
    return to[at] = true;
}

static bool any_marked(const Ir *ir, const bool *to, uint32_t key)
{
    const int at = position(ir, key);
    return at >= 0 && to[at];
}

static bool returns_from_interrupt(const IrBlock *b)
{
    for (int i = 0; i < b->nop; i++) if (b->op[i].code == IR_OP_SYSTEM && (b->op[i].args[0].value & ~(uint64_t)AOT_SYSTEM_WIDE) == AOT_SYSTEM_IRET) return true;
    return false;
}

static bool comes_back(const IrOp *o)
{
    const uint64_t what = o->code == IR_OP_SYSTEM ? o->args[0].value & ~(uint64_t)AOT_SYSTEM_WIDE : 0;
    return what == AOT_SYSTEM_CALL || what == AOT_SYSTEM_INT;
}

static bool *find_handlers(const Ir *ir, bool *any)
{
    bool *handler = take((size_t)ir->nblock * sizeof *handler), *calls = take((size_t)ir->nblock * sizeof *calls);
    *any = false;
    if (!full_registers) return handler;
    for (int b = 0; b < ir->nblock; b++) {
        const IrBlock *k = &ir->block[b];
        handler[b] = returns_from_interrupt(k) || (k->kind == IR_INTERP && segment_image[ir_segment(ir, k->key) - 1][ir_offset(ir, k->key)] == IRET);
        *any |= handler[b];
        for (int i = 0; i < k->nop; i++) calls[b] |= comes_back(&k->op[i]) || qgen_pushes_return(ir, b, i, segment_image);
    }
    for (int called = 0; called < 2; called++)
        for (bool again = *any; again;) {
            again = false;
            for (int b = ir->nblock - 1; b >= 0; b--) {
                const IrBlock *k = &ir->block[b];
                const bool goes_on = calls[b] || k->kind != IR_CODE;
                if (called ? !handler[b] : handler[b]) continue;
                if (goes_on && called) again |= mark(ir, handler, k->next);
                else if (goes_on) handler[b] = any_marked(ir, handler, k->next);
                for (int i = 0; i < k->nop; i++) {
                    if (k->op[i].code != IR_OP_JUMP) continue;
                    const uint32_t to = (uint32_t)k->op[i].args[0].value;
                    if (called) again |= mark(ir, handler, to);
                    else if (!calls[b]) handler[b] |= any_marked(ir, handler, to);
                }
                again |= !called && handler[b];
            }
        }
    return handler;
}

static unsigned data_segments(const IrBlock *b, unsigned live, bool handler)
{
    for (int i = b->nop - 1; i >= 0; i--) {
        IrOp *o = &b->op[i];
        if (o->code == IR_OP_SYSTEM && (o->args[0].value & ~(uint64_t)AOT_SYSTEM_ANY) < 6) {
            const unsigned loaded = (DATA_SEGMENTS | (handler ? 1u << STACK : 0)) & 1u << (o->args[0].value & 7);
            o->args[0].value = (o->args[0].value & 7) | (loaded & ~live ? AOT_SYSTEM_ANY : 0);
            live &= ~loaded;
        }
        if (o->code == IR_OP_REP) live = DATA_SEGMENTS;
        for (int k = 0; k < o->n; k++)
            if (o->args[k].kind == IR_ARG_REG && o->args[k].value >= IR_ES_BASE && o->args[k].value <= IR_GS_BASE) live |= DATA_SEGMENTS & 1u << (o->args[k].value - IR_ES_BASE);
    }
    return live;
}

static int data_mark(bool flat, unsigned live, bool handler)
{
    if (!flat || live == DATA_SEGMENTS || (live && !handler)) return 0;
    return !live ? BARTFILE_NO_DATA : live == 1 << IR_ES ? BARTFILE_ONLY_ES : BARTFILE_ONLY_DS;
}

static uint8_t *follow_data(const Ir *ir, const bool *handler)
{
    uint8_t *live = take((size_t)ir->nblock * sizeof *live);
    for (bool again = ir->addressing == IR_FLAT32; again;) {
        again = false;
        for (int b = ir->nblock - 1; b >= 0; b--) {
            const IrBlock *k = &ir->block[b];
            unsigned after = 0;
            for (int i = 0; i < k->nop; i++) {
                const int to = k->op[i].code == IR_OP_JUMP ? position(ir, (uint32_t)k->op[i].args[0].value) : -1;
                if (to >= 0) after |= live[to];
            }
            const unsigned now = k->kind == IR_INTERP ? 0 : data_segments(k, after, handler[b]);
            again |= now != live[b];
            live[b] = (uint8_t)now;
        }
    }
    return live;
}

static const Trace *trace_at(const Trace *t, int n, int block, int from)
{
    int a = 0;
    while (n > 0) {
        const int m = n / 2;
        if (t[a + m].block < block || (t[a + m].block == block && t[a + m].from < from)) {
            a += m + 1;
            n -= m + 1;
        } else n = m;
    }
    t += a;
    return t->block == block && t->from == from ? t : NULL;
}

static void print_traces(const Trace *trace, int ntrace, int nopen, const Block *block, const int *owner, const bool *checked, const bool *past)
{
    enum { REACH = 3800 };
    char taken[24], next[24];
    int bytes = 0, from = 0;
    const int all = ntrace + nopen;
    char (*left)[24] = take((size_t)(all + 1) * sizeof *left);
    for (int i = 0; i < all; i++) {
        const Trace *t = &trace[i];
        const Block *k = &block[t->block];
        const Term *end = &k->term;
        bytes += t->bytes;
        const bool full = i + 1 == all || bytes + trace[i + 1].bytes > REACH;
        if (!t->from && !t->opened) {
            fprintf(out, "E%d:\n", t->block);
            if (checked[t->block]) fprintf(out, "blez s10,T%d\n", t->block);
            print_charge(out, k->count);
        }
        fprintf(out, "%c%d_%d:\n", t->video ? 'V' : t->opened ? 'O' : 'F', t->block, t->from);
        for (int j = 0; j < t->body.n; j++) print_rv(out, &t->body.rv[j], "f", i);
        if (t->to == k->nip && end->kind == T_LEAVE) fprintf(out, "j x_leave\n");
        else if (t->to == k->nip && end->kind >= T_JUMP) {
            const Target *to[] = { &end->taken, &end->next };
            char *name[] = { taken, next };
            for (int j = 0; j < 2; j++) {
                const int b = (int)to[j]->to;
                const bool quick = !block[b].inner && owner[b] == owner[t->block] && trace_at(trace, ntrace, b, 0);
                const bool behind = end->kind == T_JUMP && past[t->block] && checked[b] && !block[b].inner && owner[b] == owner[t->block];
                if (t->again && b == t->block) snprintf(name[j], sizeof taken, ".Lf%d_%d", i, t->again);
                else snprintf(name[j], sizeof taken, "%c%d", behind ? 'P' : quick ? 'E' : 'L', b);
                if (t->video && !(t->again && b == t->block)) {
                    memcpy(left[i], name[j], sizeof *left);
                    snprintf(name[j], sizeof taken, ".Lf%d_%d", i, LEFT_LABEL);
                }
            }
            const Trace *after = i + 1 < all && !trace[i + 1].from && !trace[i + 1].opened && !full ? &trace[i + 1] : NULL;
            print_branch(end, taken, next, next[0] == 'E' && after && after->block == (int)end->next.to, taken[0] == 'E' && after && after->block == (int)end->taken.to);
        }
        for (bytes = full ? 0 : bytes; full && from <= i; from++) {
            t = &trace[from];
            for (int j = 0; j < t->stub.n; j++) print_rv(out, &t->stub.rv[j], "f", from);
            const int twin = t->body.n && t->body.rv[0].code == R_BNEZ ? t->body.rv[0].imm : 0;
            if (twin >= OPEN_LABEL) fprintf(out, ".Lf%d_%d:\nj %c%d_%d\n", from, twin, twin == VIDEO_LABEL ? 'V' : 'O', t->block, t->from);
            if (t->video) fprintf(out, ".Lf%d_%d:\njal ra,.Lf%d_%d\nj %s\n.Lf%d_%d:\njal ra,.Lf%d_%d\nj T%d\n", from, LEFT_LABEL, from, DRAWN_LABEL, left[from], from, LATE_LABEL, from, DRAWN_LABEL, t->block);
            if (t->video) fprintf(out, ".Lf%d_%d:\n", from, OPEN_LABEL), print_uncharged(out), fprintf(out, "j %c%d_%d\n", t->more ? 'O' : 'S', t->block, t->from);
            if (!t->from && !t->opened && checked[t->block]) fprintf(out, "T%d:\nj L%d\n", t->block, t->block);
        }
    }
}

enum { RUN_SHARE = 4, NEAR_SHARE = 4, SHORT_GROWTH = 6 };

static int constant_bytes(const Shape *shape)
{
    int bytes = 0, odd = 0;
    for (int i = 0; i < shape->params; i++) {
        if (shape->param[i] == P_BYTE) bytes += 2 * (odd ^= 1);
        else bytes += shape->param[i] == P_WORD ? 4 : 2;
    }
    return bytes;
}

static bool without_calls(const Code *c)
{
    for (int i = 0; i < c->n; i++) if (c->rv[i].code >= R_BEQZ) return false;
    return true;
}

static bool *bring_near(const Pick *pick, long room)
{
    bool *open = take((size_t)(pick->nbody + 1) * sizeof *open);
    int *growth = take((size_t)(pick->nbody + 1) * sizeof *growth), *most = take((size_t)(pick->nbody + 1) * sizeof *most);
    memset(open, 0, (size_t)(pick->nbody + 1) * sizeof *open);
    memset(growth, 0, (size_t)(pick->nbody + 1) * sizeof *growth);
    memset(most, 0, (size_t)(pick->nbody + 1) * sizeof *most);
    if (paged) return open;
    for (int i = 0; i < pick->nitem; i++) {
        const Item *it = &pick->item[i];
        if (it->pattern < 0) continue;
        const int more = it->code.size - 2 - constant_bytes(&pick->body[it->pattern].shape);
        growth[it->pattern] += (int)it->count * more;
        if (more > most[it->pattern] || !without_calls(&it->code)) most[it->pattern] = without_calls(&it->code) ? more : 1 << 20;
    }
    for (int i = (ncall < SLOTS ? ncall : SLOTS) - 1; i >= 0; i--) {
        Call *c = &call[i];
        if (!c->slot || c->symbol == (SYM_INTERP | SYM_KEEP_RA)) continue;
        const int body = c->symbol >= SYM_BODY && c->symbol < SYM_KEEP_RA ? c->symbol - SYM_BODY : -1;
        if (body >= 0 && most[body] <= SHORT_GROWTH && growth[body] <= room) {
            open[body] = true;
            room -= growth[body];
        } else if (2 * c->count <= room) {
            c->slot = 0;
            room -= 2 * c->count;
        }
    }
    return open;
}

static void print_runs(const Shared *shared, const Pick *pick, const bool *open)
{
    for (int i = 0; i < shared->nrun; i++) {
        const Run *r = &shared->run[i];
        int slow = 0;
        for (int k = 0; k < r->n; k++) {
            if (r->u[k] < 0) continue;
            const Item *it = &pick->item[r->u[k]];
            if (it->pattern >= 0 && !open[it->pattern]) slow += (called(SYM_BODY + it->pattern)->slot ? 2 : 4) + constant_bytes(&pick->body[it->pattern].shape);
            else for (int j = 0; j < it->code.n; j++) slow += text_size(&it->code.rv[j]);
        }
        fprintf(out, "R%d:\n", i);
        for (int j = 0; j < r->body.n; j++) print_rv(out, &r->body.rv[j], "r", i);
        if (r->leaves) fprintf(out, "j x_leave\n");
        else fprintf(out, "jr %d(ra)\n", slow);
        for (int j = 0; j < r->stub.n; j++) {
            if (r->stub.rv[j].code == R_SLOW) fprintf(out, "ret\n");
            else print_rv(out, &r->stub.rv[j], "r", i);
        }
    }
}

static void emit(const Ir *ir, const int *function, const char *work, long room_left, long spare, DirectMap *map)
{
    int nblock = 0, room = 0, nuse = 0, nenter = 0;
    Block *block = NULL;
    int *enterable = take((size_t)ir->nblock * sizeof *enterable);
    bool handlers;
    const bool *handler = find_handlers(ir, &handlers);
    const uint8_t *const live = follow_data(ir, handler);
    const int built_at = ir->segments ? -1 : position(ir, IR_BUILT);
    const bool built = built_at >= 0 && find_built(&ir->block[built_at]);
    for (int i = 0; i < ir->nblock; i++) {
        Block *piece;
        own_stack = handler[i];
        const int n = lower_block(ir, &ir->block[i], &piece);
        if (nblock + n > room) {
            room = 2 * room + n + 4096;
            Block *more = take((size_t)room * sizeof *more);
            if (nblock) memcpy(more, block, (size_t)nblock * sizeof *more);
            block = more;
        }
        enterable[nenter++] = nblock;
        for (int k = 0; k < n; k++) {
            Target *to[] = { &piece[k].term.taken, &piece[k].term.next };
            for (int j = 0; j < 2; j++) if (to[j]->inner) to[j]->to += (uint32_t)nblock;
            nuse += piece[k].npart;
        }
        memcpy(block + nblock, piece, (size_t)n * sizeof *piece);
        nblock += n;
    }
    int *use = take((size_t)(nuse + 1) * sizeof *use), *owner = take((size_t)nblock * sizeof *owner);
    bool *head = take((size_t)nblock * sizeof *head), *guarded = take((size_t)nblock * sizeof *guarded);
    for (int b = 0; b < nblock; b++) owner[b] = function[block[b].ir - ir->block];
    for (int b = 0; b < nblock; b++) {
        Term *t = &block[b].term;
        Target *end[] = { &t->taken, &t->next };
        for (int k = t->kind == T_BRANCH ? 0 : 1; k < 2 && t->kind >= T_JUMP; k++) {
            if (end[k]->inner) continue;
            const uint32_t key = end[k]->to;
            const int at = position(ir, key);
            if (at < 0) give_up("block %08x jumps to %08x outside the Translation", block[b].ir->key, key);
            const int to = enterable[at];
            end[k]->to = (uint32_t)to;
            if (block[to].ir->kind == IR_INTERP) continue;
            head[to] |= key <= block[b].ir->key;
            guarded[to] |= owner[to] != owner[b];
        }
    }
    Pick pick = pick_bodies(block, nblock, use);
    Trace *trace;
    const double *heat = find_heat(ir, function);
    int nopen;
    const int ntrace = choose_traces(block, nblock, ir, heat, &pick, use, room_left, &trace, &nopen, &map->grown);
    const Shared shared = share_runs(block, nblock, ir, heat, &pick, use, trace, ntrace, spare - map->grown < (long)room_left / RUN_SHARE ? spare - map->grown : room_left / RUN_SHARE, &map->grown);
    bool *checked = take((size_t)nblock * sizeof *checked), *past = take((size_t)nblock * sizeof *past);
    for (int b = 0; b < nblock; b++) {
        checked[b] = guarded[b] || (head[b] && !paged);
        past[b] = !block[b].inner && shadows_next(block[b].ir);
    }

    for (int i = 0; i < pick.nitem; i++) {
        const Item *it = &pick.item[i];
        if (it->pattern >= 0) called(SYM_BODY + it->pattern)->count += it->count;
        else
            for (int k = 0; k < it->code.n; k++)
                if (it->code.rv[k].code == R_LINK_RA) called(it->code.rv[k].imm)->count += it->count;
    }
    called(SYM_CHECK);
    called(SYM_GUARD);
    called(SYM_INTERP | SYM_KEEP_RA);
    for (int b = 0; b < nblock; b++) {
        if (guarded[b]) called(SYM_GUARD)->count++;
        else if (head[b] && !paged) called(SYM_CHECK)->count++;
        if (block[b].term.kind == T_INTERP) called(SYM_INTERP | SYM_KEEP_RA)->count++;
    }
    qsort(call, (size_t)ncall, sizeof *call, most_called);
    for (int i = 0; i < ncall && i < SLOTS; i++) if (call[i].count) call[i].slot = FIRST_SLOT + i;

    const long left = spare - map->grown, share = room_left / NEAR_SHARE;
    const bool *const open = bring_near(&pick, left < share ? left : share);

    char name[48];
    out = open_file(work, "direct.S");
    fprintf(out, ".section .header,\"a\"\n.word enter,code_start,code_stop,stubs,check,guard,interp_r,%s\n.space %d\n", full_registers ? "near_load,near_store" : "0,0", BARTFILE_JUMPS - 4 * BARTFILE_WORDS - 8);
    fprintf(out, ".option norelax\n.option arch,+zcb,+zcmt\n.text\n.globl enter\n.balign 64\njump_table:\n.word x_leave,across,x_arrive\n");
    for (int i = BARTFILE_ARRIVE + 1; i < FIRST_SLOT; i++) fprintf(out, ".word 0\n");
    for (int i = 0; i < SLOTS; i++)
        fprintf(out, ".word %s\n", i < ncall && call[i].slot ? symbol_name(call[i].symbol, name) : "0");
    fprintf(out, "code_start:\n");

    const int units = nuse + nblock;
    Unit *unit = take((size_t)units * sizeof *unit);
    int *length = take((size_t)units * sizeof *length);
    int nunit = 0, inlined = 0, last_function = -1, before = -1;
    const uint32_t offsets = ir->addressing == IR_FLAT32 ? IR_FLAT32_OFFSET : 0xffff;
    uint32_t want = 0;
    int next_trace = 0, next_site = 0;
    for (int b = 0, at = 0; b < nblock; b++) {
        const Block *k = &block[b];
        const uint32_t segment = k->ir->key - ir_offset(ir, k->ir->key);
        fprintf(out, "L%d:\n", b);
        const int marks = k->inner || k->ir->kind == IR_INTERP ? 0 : data_mark(ir->addressing == IR_FLAT32, live[k->ir - ir->block], handler[k->ir - ir->block]);
        if (marks) fprintf(out, ".half %d\n", marks);
        if (guarded[b]) {
            print_call(SYM_GUARD);
            fprintf(out, ".half %d\n", owner[b]);
        } else if (head[b] && !paged) print_call(SYM_CHECK);
        if (guarded[b] || head[b]) fprintf(out, "P%d:\n", b);
        if (k->count > 2048) give_up("block %08x has too many instructions", k->ir->key);
        if (k->count) print_charge(out, k->count);
        const int first = nunit;
        bool bare = !k->count || (timer_clock && !marks && !guarded[b] && !(head[b] && !paged));
        while (next_trace < ntrace && trace[next_trace].block < b) next_trace++;
        const bool traced = next_trace < ntrace && trace[next_trace].block == b;
        for (int i = 0, own = -1; i < k->npart; i++) {
            const int u = use[at++];
            if (k->own[i] != own) {
                own = k->own[i];
                unit[nunit++] = (Unit){ 0, -1, 0 };
                if (built && !i && !k->inner && k->ir->key == IR_BUILT) {
                    fprintf(out, "jal t0,built\n");
                    unit[nunit - 1].instructions++;
                    bare = false;
                }
                if (traced && trace_at(trace, ntrace, b, own)) {
                    if (timer_clock && bare) {
                        fprintf(out, "nop\n");
                        unit[nunit - 1].instructions++;
                    }
                    print_uncharged(out);
                    fprintf(out, "jal x0,F%d_%d\n", b, own);
                    unit[nunit - 1].instructions++;
                    bare = false;
                }
                if (traced) fprintf(out, "S%d_%d:\n", b, own);
                if (next_site < shared.nsite && shared.site[next_site].block == b && shared.site[next_site].from == own) {
                    fprintf(out, "jal ra,R%d\n", shared.site[next_site++].run);
                    unit[nunit - 1].instructions++;
                    bare = false;
                }
            }
            if (u < 0) continue;
            const Item *it = &pick.item[u];
            Unit *now = &unit[nunit - 1];
            if (it->pattern >= 0 && !open[it->pattern]) {
                now->body = now->instructions ? -1 : it->pattern;
                now->instructions++;
                print_call(SYM_BODY + it->pattern);
                print_constants(it, &pick.body[it->pattern].shape);
                bare = false;
                continue;
            }
            inlined++;
            now->body = -1;
            const int start = it->code.n ? it->code.rv[0].code : 0;
            if (bare && !now->instructions && (timer_clock || nunit - 1 == first) && start >= R_BEQZ && start <= R_BGEU) {
                fprintf(out, "nop\n");
                now->instructions++;
            }
            for (int j = 0; j < it->code.n; j++) {
                const Rv *rv = &it->code.rv[j];
                now->instructions += instructions_of(rv);
                if (rv->code == R_LINK_RA) print_call(rv->imm);
                else print_rv(out, rv, "i", inlined);
            }
            bare &= !now->instructions;
        }
        if (bare && (timer_clock || (k->inner && nunit - 1 == first && !unit[first].instructions)) && (k->term.kind == T_BRANCH || k->term.kind == T_JUMP)) {
            fprintf(out, "nop\n");
            unit[nunit - 1].instructions++;
        }
        if (k->term.kind == T_INTERP) {
            unit[nunit - 1].instructions++;
            unit[nunit - 1].body = -1;
            print_call(SYM_INTERP | SYM_KEEP_RA);
        } else if (k->term.kind == T_JUMP) {
            const uint32_t to = k->term.next.to;
            const bool past = (guarded[to] || head[to]) && owner[to] == owner[b] && !block[to].inner && shadows_next(k->ir);
            int done = !timer_clock;
            for (int i = first; i < nunit; i++) done += unit[i].instructions;
            if (past || to != (uint32_t)b + 1) fprintf(out, "j %c%u\n", past ? 'P' : 'L', (unsigned)to);
            else if (!done) {
                fprintf(out, "nop\n");
                unit[nunit - 1].instructions++;
            }
        } else if (k->term.kind == T_BRANCH) {
            char taken[16], next[16];
            snprintf(taken, sizeof taken, "L%u", (unsigned)k->term.taken.to);
            snprintf(next, sizeof next, "L%u", (unsigned)k->term.next.to);
            print_branch(&k->term, taken, next, k->term.next.to == (uint32_t)b + 1, k->term.taken.to == (uint32_t)b + 1);
        }

        unit[first].head = k->count + 1;
        const bool starts = !k->inner && owner[b] != last_function;
        const uint32_t key = segment | k->ip[0];
        Stream *starts_at = &map->stream[BARTFILE_STARTS];
        if (key != want || k->inner || starts) {
            stream_number(starts_at, (uint32_t)(b - before) << 2 | (starts ? BARTFILE_FUNCTION : 0) | (k->inner ? BARTFILE_INNER : 0));
            const uint32_t apart = key - want;
            stream_number(starts_at, apart << 1 ^ (apart >> 31 ? 0xffffffff : 0));
            before = b;
        }
        last_function = owner[b];
        for (int i = 0; i < k->nip; i++) {
            const bool last = i + 1 == k->nip;
            uint32_t to = last ? ir_offset(ir, k->ir->next) : k->ip[i + 1];
            if (last && k->inner) to = k->ip[i] + 1;
            uint32_t bytes = (to - k->ip[i]) & offsets;
            if (last && bytes > 15 && b + 1 < nblock && block[b + 1].inner) bytes = 1;
            if (!bytes || bytes > 15) give_up("block %08x has an instruction of %u bytes", k->ir->key, (unsigned)bytes);
            length[first + i] = (int)bytes;
            want = (key & ~offsets) | ((k->ip[i] + bytes) & offsets);
        }
    }
    int (*seen)[16] = take((size_t)(pick.nbody + 1) * sizeof *seen);
    for (int i = 0; i < nunit; i++) if (unit[i].body >= 0) seen[unit[i].body][length[i]]++;
    int *expected = take((size_t)(pick.nbody + 1) * sizeof *expected);
    for (int i = 0; i < pick.nbody; i++)
        for (int k = 1; k < 16; k++) if (seen[i][k] > seen[i][expected[i]]) expected[i] = k;
    int *order = take((size_t)(pick.nbody + 1) * sizeof *order);
    by_data(&pick, expected, order);
    fprintf(out, "code_stop:\n");
    for (int i = 0; i < pick.nbody; i++) {
        fprintf(out, "B%d:\n", order[i]);
        const Code *code = &pick.body[order[i]].code;
        for (int k = 0; k < code->n; k++) print_rv(out, &code->rv[k], "b", order[i]);
    }
    fprintf(out, "stubs:\n");
    bool drawn = false;
    for (int i = 0; i < ntrace + nopen; i++) drawn |= trace[i].video;
    print_stubs(handlers, drawn, across_stub_count(ir));
    if (built && !timer_clock) print_built(out);
    print_traces(trace, ntrace, nopen, block, owner, checked, past);
    print_runs(&shared, &pick, open);
    if (handlers) {
        fprintf(out, ".balign 4\nhandlers:\n");
        for (int i = 0, from; i < ir->nblock; i++) {
            if (!handler[i]) continue;
            for (from = i; i + 1 < ir->nblock && handler[i + 1]; i++) continue;
            fprintf(out, ".word L%d-handlers,", enterable[from]);
            if (i + 1 < ir->nblock) fprintf(out, "L%d-L%d\n", enterable[i + 1], enterable[from]);
            else fprintf(out, "code_stop-L%d\n", enterable[from]);
        }
        fprintf(out, ".word 0\n");
    }
    if (timer_clock) {
        print_enter(handlers);
        print_exit();
        if (built) print_built(out);
    }
    fprintf(out, ".section .bodies,\"aR\"\n");
    for (int i = 0; i < pick.nbody; i++) fprintf(out, ".word B%d\n", order[i]);
    fprintf(out, ".word stubs\n");
    close_file(out);
    write_helpers(work);

    Packed usual = { .to = &map->stream[BARTFILE_BODY_LENGTHS], .width = 4 };
    for (int i = 0; i < pick.nbody; i++) pack(&usual, (unsigned)expected[order[i]]);
    pack_end(&usual);
    for (int i = 0, data = 0, n = 0; i <= pick.nbody; i++) {
        const int now = i < pick.nbody ? pick.body[order[i]].code.data / 2 : -1;
        if (now != data) {
            stream_number(&map->stream[BARTFILE_BODY_CONSTANTS], (uint32_t)n);
            for (data++, n = 0; data < now; data++) stream_number(&map->stream[BARTFILE_BODY_CONSTANTS], 0);
        }
        n++;
    }
    Packed hit = { .to = &map->stream[BARTFILE_EXPECTED], .width = 1 }, other = { .to = &map->stream[BARTFILE_LENGTHS], .width = 4 };
    for (int i = 0; i < nunit; i++) {
        if (timer_clock && unit[i].head) {
            int count = unit[i].head - 1;
            for (; count >= 15; count -= 15) pack(&other, 15);
            pack(&other, (unsigned)count);
        }
        const bool usual_length = unit[i].body >= 0 && unit[i].instructions == 1 && expected[unit[i].body] == length[i];
        pack(&hit, usual_length);
        if (usual_length) continue;
        int n = unit[i].instructions;
        for (; n >= 15; n -= 15) pack(&other, 15);
        pack(&other, (unsigned)n);
        pack(&other, (unsigned)length[i]);
    }
    pack_end(&hit);
    pack_end(&other);
    map->nblock = (uint32_t)nblock;
    map->ninsn = (uint32_t)nunit;
    map->nbody = (uint32_t)pick.nbody;
}

static void begin(const Ir *ir, const uint8_t *const *segment)
{
    ncall = roomcall = 0;
    full_registers = ir->addressing == IR_FLAT32;
    segmented = ir->segments;
    paged = segmented && !full_registers;
    timer_clock = false;
    segment_image = segment;
}

const char *direct_emit(Ir *ir, const uint8_t *const *segment, const int *function, const char *work, long room, long spare, DirectMap *map)
{
    if (setjmp(stop)) return error;
    begin(ir, segment);
    timer_clock = map->timer_clock;
    keep_shadows(ir, function, false);
    emit(ir, function, work, room, spare, map);
    arena_release();
    return NULL;
}

static uint32_t first_length(const Ir *ir, const IrBlock *b)
{
    const uint32_t from = ir_offset(ir, b->key), offsets = ir->addressing == IR_FLAT32 ? IR_FLAT32_OFFSET : 0xffff;
    uint32_t bytes = (ir_offset(ir, b->next) - from) & offsets;
    for (int i = 0; i < b->nop; i++) {
        const uint32_t to = b->op[i].code == IR_OP_INSN ? ((uint32_t)b->op[i].args[0].value - from) & offsets : 0;
        if (to && to < bytes) bytes = to;
    }
    if (!bytes) give_up("block %08x has no bytes", b->key);
    return bytes < 15 ? bytes : 15;
}

static void print_border(void)
{
    fprintf(out, "stubs:\nenter:\naddi sp,sp,-16\nsw ra,12(sp)\nsw s0,8(sp)\nsw s10,4(sp)\nmv s0,a0\nsw zero,%d(s0)\nlla ra,x_done\njr a1\n", BARTFILE_AWAY);
    fprintf(out, "x_done:\nmv t1,a0\nlw s10,%d(s0)\nbeqz t1,x_leave\nsw zero,%d(s0)\n", AT_STEPS, BARTFILE_PC);
    fprintf(out, "x_exit:\nmv a0,t1\nlw ra,12(sp)\nlw s0,8(sp)\nlw s10,4(sp)\naddi sp,sp,16\nret\ninterp:\nsw ra,%d(s0)\nli t1,2\nj x_exit\n", BARTFILE_PC);
    print_lookup();
}

const char *compiled_emit(Ir *ir, const uint8_t *const *segment, int *function, uint8_t *entry, int *first, const char *work)
{
    if (setjmp(stop)) return error;
    begin(ir, segment);
    keep_shadows(ir, function, true);
    qgen_layout(ir, function, entry, first);
    if (qgen_emit_ir(ir, work, true, segment)) return "cannot write the code";
    FILE *f = open_file(work, "divide.c");
    fprintf(f, "#include \"aot_gen.h\"\n%s%s"
               "bool aot_divl(u32 *a, u32 *d, u32 v) { return divl(a, d, v); }\nbool aot_idivl(u32 *a, u32 *d, u32 v) { return idivl(a, d, v); }\n"
               "int __clzsi2(u32 x) { return zeros(x); }\nint __ctzsi2(u32 x) { return 31 - zeros(x & -x); }\n", zeros, division);
    close_file(f);
    return NULL;
}

const char *compiled_enter(const Ir *ir, const int *function, const uint8_t *entry, const int *first, const uint8_t *left, const char *work, DirectMap *map)
{
    if (setjmp(stop)) return error;
    out = open_file(work, "tiles.S");
    fprintf(out, ".section .header,\"a\"\n.word enter,code_start,stubs,stubs,stubs,stubs,interp,0,0\n.space %d\n.text\n.globl enter\n.balign 64\njump_table:\n.word x_leave,0\n.space %d\ncode_start:\n",
            BARTFILE_JUMPS - 4 * BARTFILE_WORDS - 8, 4 * (FIRST_SLOT + SLOTS - 2));
    Stream *const starts = &map->stream[BARTFILE_STARTS];
    Packed hit = { .to = &map->stream[BARTFILE_EXPECTED], .width = 1 }, length = { .to = &map->stream[BARTFILE_LENGTHS], .width = 4 };
    uint32_t want = 0, before = 0, tiles = 0;
    for (int b = 0, label = 0; b < ir->nblock; b++) {
        const IrBlock *const k = &ir->block[b];
        const bool new_function = b == first[function[b]];
        if (new_function) label = 0;
        const bool interpreted = k->kind == IR_INTERP || left[function[b]];
        if (!entry[b] || (left[function[b]] && !new_function)) continue;
        tiles++;
        if (k->key != want || new_function) {
            const uint32_t apart = k->key - want;
            stream_number(starts, (tiles - before) << 2 | (new_function ? BARTFILE_FUNCTION : 0));
            stream_number(starts, apart << 1 ^ (apart >> 31 ? 0xffffffff : 0));
            before = tiles;
        }
        if (interpreted) fprintf(out, "jal ra,interp\n");
        else fprintf(out, "li a1,%d\nmv a0,s0\nj to_f%d\n", label, function[b]);
        label++;
        const uint32_t bytes = first_length(ir, k);
        pack(&hit, 0);
        pack(&length, interpreted ? 1 : 3);
        pack(&length, bytes);
        want = k->key + bytes;
    }
    pack_end(&hit);
    pack_end(&length);
    print_border();
    for (int f = 0; f <= function[ir->nblock - 1]; f++) if (!left[f]) fprintf(out, "to_f%d:\ntail aot_f%d\n", f, f);
    close_file(out);
    map->nblock = map->ninsn = tiles;
    map->nbody = 0;
    return NULL;
}
