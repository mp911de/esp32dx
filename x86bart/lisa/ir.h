#ifndef BART_IR_H
#define BART_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IR_HEADER "bart-ir 1"
#define IR_MARKED_HEADER "bart-ir 2"
#define IR_MAX_TOKENS 12
#define IR_MAX_TEMPS 512

typedef enum { IR_CODE, IR_REP, IR_INTERP } IrKind;

typedef struct {
    char *v[IR_MAX_TOKENS];
    int n;
} IrOp;

typedef struct {
    uint32_t key, next;
    IrKind kind;
    unsigned icount;
    bool proc, seed;
    IrOp *op;
    int nop, room;
} IrBlock;

typedef struct Ir {
    uint32_t lo, hi;
    unsigned reloc_exits;
    bool marked;
    unsigned base;
    char **own;
    int nown, own_room;
    IrBlock *block;
    int nblock;
    char *text;
} Ir;

bool ir_add_op(IrBlock *block, char *line);
Ir *ir_read(const char *path, char *error, size_t size);
bool ir_validate(const Ir *ir, char *error, size_t size);
bool ir_fill(Ir *ir, unsigned base, char *error, size_t size);
bool ir_write(const Ir *ir, const char *path, char *error, size_t size);
void ir_free(Ir *ir);

#endif
