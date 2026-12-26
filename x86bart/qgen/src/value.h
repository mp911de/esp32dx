#ifndef QGEN_VALUE_H
#define QGEN_VALUE_H

#include <stdbool.h>
#include <stdint.h>
#include "ir.h"

enum { FREE = 0, MIXED = -1 };

typedef struct {
    uint32_t number;
    int from[4];
    uint8_t copy[4];
    enum { NUMBER, CODE, BASE, ENTRY, SELF } kind;
    int base;
} Value;

#define CELLS 32
#define SOURCE(from) ((from) >> 4)

typedef struct { Value at, value; } Cell;

typedef struct {
    Value reg[IR_REGS], env[IR_FIELDS], temp[IR_MAX_TEMPS];
    Cell cell[CELLS];
    int cells, bases, source, sources, mask;
    uint32_t value, limit;
    bool limited, taken, dead, moved;
} State;

int value_depends(const Value *v, int bytes);
Value value_mixed(void);
Value value_source(State *s, int bytes);
Value value_base(State *s);
Value value_sum(Value a, Value b, bool minus);
void value_drop_cells(State *s, bool stack);
Value value_get(const State *s, const IrArg *a);
void value_step(State *s, const IrOp *op);

#endif
