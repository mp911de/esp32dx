#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int qgen_emit(const char *ir, const char *outdir, long base, bool quiet, const uint8_t *const *segment);

struct CPUState;
struct Ir;

int qgen_emit_ir(struct Ir *ir, const char *outdir, bool quiet, const uint8_t *const *segment);

enum { CALLS = 1, ENDS = 2 };
enum { UNKNOWN = 1, RETURNED = 2 };

enum QgenMode { QGEN_REAL_MODE, QGEN_SEGMENTS16, QGEN_FLAT32 };

typedef struct { uint32_t key; int op; } QgenJump;

void qgen_index(const struct Ir *ir);
int qgen_find(const struct Ir *ir, uint32_t key);
const QgenJump *qgen_jumps(const struct Ir *ir, int block, int *count);
bool qgen_returns(const struct Ir *ir, const uint8_t *calls, int block);
void qgen_mark_open(const struct Ir *ir, const uint8_t *calls, uint8_t *open);
void qgen_forget(void);
void qgen_tables_forget(void);
void qgen_tables(const struct Ir *ir, const uint8_t *calls, uint8_t *open, void (*found)(const struct Ir *ir, int block, const uint8_t *used, bool compared));
void qgen_ends(const struct Ir *ir, const uint8_t *calls, uint8_t *open, void (*end)(uint32_t key));
void qgen_vectors(const struct Ir *ir, const uint8_t *calls, uint8_t *open, bool (*word)(uint32_t key, uint16_t *value), void (*start)(uint32_t key));

int qgen_layout(const struct Ir *ir, int *fn, uint8_t *entry, int *first);
bool qgen_pushes_return(const struct Ir *ir, int block, int op, const uint8_t *const *segment);

typedef struct {
    const uint8_t *memory;
    size_t size;
    uint32_t lo, hi, base;
    const uint32_t *fixup, *site, *start;
    const uint8_t *proc;
    size_t nfixup, nstart;
    bool from_all_blocks, resident;
    enum QgenMode mode;
} QgenProgram;

struct Ir *aot_program(struct CPUState *cpu, const QgenProgram *program, const char **why);
