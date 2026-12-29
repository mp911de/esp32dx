#ifndef BART_CLE_H
#define BART_CLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define CLE_ERROR 128

enum { CLE_COM = 1, CLE_SHORT_FINAL_PAGE = 2, CLE_DOS_PRIMARY = 4 };
enum cle_packer { CLE_LZEXE, CLE_PKLITE, CLE_EXEPACK, CLE_SLR, CLE_DIET, CLE_UPX, CLE_APACK, CLE_WWPACK, CLE_AINEXE, CLE_UCEXE, CLE_PROPACK };
enum { CLE_HEADER = 16, CLE_PACKERS = 4 };
#define CLE_SEGMENTED 0x80000000u
#define CLE_FLAT32 0x40000000u
#define CLE_FLAT32_SEGMENT 0xa0000u
#define CLE_SITE(width, relative, target) ((uint32_t)(width) << 16 | (uint32_t)(relative) << 8 | (target))
#define CLE_SITE_WIDTH(site) ((site) >> 16)
#define CLE_SITE_RELATIVE(site) ((site) >> 8 & 0xff)
#define CLE_SITE_TARGET(site) ((site) & 0xff)

enum cle_layout { CLE_LAYOUT_REAL_MODE, CLE_LAYOUT_SEGMENTS16, CLE_LAYOUT_FLAT32 };

struct cle_file {
    uint32_t origin;
    uint32_t nfixup, nentry;
    uint32_t size;
    const uint8_t *image, *fixup, *entry;
    uint32_t program_crc, crc;
    enum cle_layout layout;
    uint32_t nsegment;
    const uint8_t *segment;
};

struct cle_segments {
    enum cle_layout layout;
    uint8_t *image;
    uint32_t size;
    uint32_t *segment, *fixup, *entry;
    uint32_t nsegment, nfixup, nentry;
};

struct cle_image {
    uint8_t *data;
    size_t size;
    uint32_t *fixup;
    size_t nfixup, room;
    uint16_t cs, ip;
};

struct cle_program {
    struct cle_image image;
    bool mz;
    enum cle_packer packer[CLE_PACKERS];
    size_t npacker;
    size_t short_by, root_end, trailing;
};

struct cle_start {
    uint32_t lo;
    uint16_t cs, ip;
};

struct cle_member {
    size_t offset, size;
    uint16_t cs, ip, nfixup;
};

static inline uint32_t cle_u32(const uint8_t *at)
{
    return at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

uint32_t cle_crc32(uint32_t crc, const uint8_t *data, size_t size);
int cle_file_write(FILE *f, uint32_t origin, const uint8_t *image, uint32_t size,
                   const uint32_t *fixup, uint32_t nfixup, const uint32_t *entry, uint32_t nentry,
                   uint32_t program_crc, enum cle_layout layout, const uint32_t *segment, uint32_t nsegment);
const char *cle_file_read(const uint8_t *data, size_t size, struct cle_file *out);

int cle_read(const uint8_t *data, size_t size, unsigned flags, struct cle_program *out, char error[CLE_ERROR]);
int cle_place(struct cle_program *program, uint16_t segment, struct cle_start *out, char error[CLE_ERROR]);
void cle_free(struct cle_program *program);

int cle_lzexe(const uint8_t *data, size_t size, struct cle_image *out, uint16_t stack[2], char error[CLE_ERROR]);
void cle_image_free(struct cle_image *image);

int cle_read_ne(const uint8_t *data, size_t size, struct cle_segments *out, char error[CLE_ERROR]);
int cle_le(const uint8_t *data, size_t size, struct cle_segments *out, char error[CLE_ERROR]);
void cle_segments_free(struct cle_segments *n);
int cle_driver(const uint8_t *data, size_t size, bool mz, uint32_t *entry, uint32_t most, char error[CLE_ERROR]);
uint32_t cle_flat(const uint8_t *data, size_t size, uint32_t *entry, uint32_t most);
int cle_rom(const uint8_t *data, size_t size, size_t *from, uint32_t *entry, uint32_t most, char error[CLE_ERROR]);
int cle_dynamix(const uint8_t *data, size_t size, const char *member, uint8_t **out, size_t *bytes, char error[CLE_ERROR]);
int cle_kernel(const uint8_t *data, size_t size, uint16_t *origin, uint16_t *entry, char error[CLE_ERROR]);
int cle_boot(const uint8_t *data, size_t size, size_t *from, uint32_t *entry, uint32_t most, char error[CLE_ERROR]);
int cle_next_member(const uint8_t *data, size_t size, size_t from, struct cle_member *out);

#endif
