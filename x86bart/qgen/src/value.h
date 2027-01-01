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
    uint16_t plus, sum;
} Value;

#define CELLS 32
#define SOURCE(from) ((from) >> 4)

typedef struct { Value at, value; } Cell;

typedef struct {
    Value value;
    uint64_t condition;
    uint32_t with;
    bool taken;
    enum { TEST_OPEN, TEST_DIRECT, TEST_CLOSED } state;
} Test;

typedef struct {
    Value reg[IR_REGS], env[IR_FIELDS], temp[IR_MAX_TEMPS];
    Cell cell[CELLS];
    int cells, bases, source, sources, mask;
    uint32_t value, limit;
    enum { PATH_OPEN, PATH_BOUNDED, PATH_IMPOSSIBLE, PATH_OTHER_BRANCH } path;
    bool code_segment_changed, masked;
    Test test;
} State;

bool value_is_word(const Value *v, uint16_t *plus);
int value_origin(const Value *v, int bytes);
bool ir_condition_holds(uint64_t condition, uint32_t a, uint32_t b);
Value value_mixed(void);
Value value_new_source(State *s, int bytes);
Value value_new_base(State *s);
Value value_sum(Value a, Value b, bool minus);
void state_drop_cells(State *s, bool stack);
Value state_get(const State *s, const IrArg *a);
void state_step(State *s, const IrOp *op);

#endif
