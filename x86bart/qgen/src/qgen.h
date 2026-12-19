#include <stddef.h>
#include <stdint.h>

int qgen_emit(const char *ir, const char *outdir, long base);

struct CPUState;
struct Ir;

int qgen_layout(const struct Ir *ir, int *fn, uint8_t *entry, int *first);

typedef struct {
    const uint8_t *memory;
    size_t size;
    uint32_t lo, hi, base;
    const uint32_t *fixup, *start;
    const uint8_t *proc;
    size_t nfixup, nstart;
    int loop;
} QgenProgram;

int aot_main(struct CPUState *cpu, const char *mem, const char *list, const char *outdir);
int aot_program(struct CPUState *cpu, const QgenProgram *program, const char *path);
