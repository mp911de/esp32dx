#ifndef FRINC_BUILD_H
#define FRINC_BUILD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "bartfile.h"
#include "cle.h"
#include "ir.h"

enum { UNITS = 16 };

typedef struct {
    uint32_t function, lo, hi;
} CodeRange;

typedef struct {
    BartfileSlot *entry;
    CodeRange *range;
    uint32_t nentry, nrange, nfunction;
} CodeTable;

const char *work_folder(void);
FILE *work_open(const char *name, const char *mode);
bool work_close(FILE *file);
const char *read_code_table(CodeTable *table);
void code_table_free(CodeTable *table);
BartfileSlot *build_slot_hash(const CodeTable *table, uint32_t *nslot, unsigned *shift);
void start_compile(const char *source, const char *object, bool paged);
const char *link_code(const char *header, unsigned room, const char *const *object, int nobject, uint8_t **code, size_t *size);

const char *build_kernel_module(const struct cle_file *c, const Ir *ir, const char *path, bool dry, const char *out);

#endif
