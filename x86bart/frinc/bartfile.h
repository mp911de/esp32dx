#ifndef BARTFILE_H
#define BARTFILE_H

#include <stdint.h>

enum {
    BARTFILE_MAGIC = 0x54524142,
    BARTFILE_FORMAT = 4,
    BARTFILE_CRC_START = 12,
    BARTFILE_FIRMWARE_SIZE = 32,
    BARTFILE_ADDRESS = 0x4a000000,
    BARTFILE_ABI_OFFSET = 64,
    BARTFILE_ABI_SLOTS = 16,
    BARTFILE_HASH_MULTIPLIER = 0x9e3779b1u,
    BARTFILE_PROBE_BYTES = 16,
};

typedef struct {
    uint32_t magic, format, crc, size;
    uint32_t program;
    char firmware[BARTFILE_FIRMWARE_SIZE];
    uint32_t nsegment, ncover, nslot, nfunction, address, flat32, bank;
} BartfileHeader;

typedef struct {
    uint32_t size, crc, probe, cover, ncover, function, nfunction;
} BartfileSegment;

typedef struct {
    uint32_t address, crc, probe, cover, ncover;
} BartfileFunction;

typedef struct {
    uint32_t offset, last;
} BartfileCover;

typedef struct {
    uint32_t key;
    uint16_t function, label;
} BartfileSlot;

#endif
