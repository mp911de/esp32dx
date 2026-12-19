#ifndef BART_CONTAINER_H
#define BART_CONTAINER_H

#include <stddef.h>
#include <stdint.h>

#define BC_ERROR 128

enum { BC_COM = 1, BC_SHORT_FINAL_PAGE = 2, BC_DOS_PRIMARY = 4 };
enum bc_packer { BC_LZEXE, BC_PKLITE, BC_EXEPACK, BC_SLR };

struct bc_image {
    uint8_t *data;
    size_t size;
    uint32_t *fixup;
    size_t nfixup, room;
    uint16_t cs, ip;
};

struct bc_program {
    struct bc_image image;
    int mz;
    enum bc_packer packer[2];
    size_t npacker;
    size_t short_by, root_end, trailing;
};

struct bc_start {
    uint32_t lo;
    uint16_t cs, ip;
};

struct bc_member {
    size_t offset, size;
    uint16_t cs, ip, nfixup;
};

int bc_read(const uint8_t *data, size_t size, unsigned flags, struct bc_program *out, char error[BC_ERROR]);
int bc_place(struct bc_program *program, uint16_t segment, struct bc_start *out, char error[BC_ERROR]);
void bc_free(struct bc_program *program);

int bc_lzexe(const uint8_t *data, size_t size, struct bc_image *out, uint16_t stack[2], char error[BC_ERROR]);
void bc_image_free(struct bc_image *image);

int bc_driver(const uint8_t *data, size_t size, uint16_t roots[2], char error[BC_ERROR]);
int bc_next_member(const uint8_t *data, size_t size, size_t from, struct bc_member *out);

#endif
