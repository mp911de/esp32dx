#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BART_ABI 2
#define BART_HEADER 80
#define BART_MAGIC "BART"

typedef struct {
    char magic[4];
    uint16_t abi, kind;
    uint32_t length, base, crc;
    char firmware[32];
    uint8_t zero[28];
} BartEnvelope;
_Static_assert(sizeof(BartEnvelope) == BART_HEADER, "envelope");

#ifdef BUILD_ESP32
#include "esp_rom_crc.h"
#define bart_crc32 esp_rom_crc32_le
#else
static inline uint32_t bart_crc32(uint32_t crc, const uint8_t *data, uint32_t size) {
    crc = ~crc;
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; i++) crc = crc >> 1 ^ (0xedb88320u & -(crc & 1));
    }
    return ~crc;
}
#endif

static inline int bart_firmware_differs(const BartEnvelope *h) {
    static const char built[32] = BART_FIRMWARE;
    return memcmp(h->firmware, built, sizeof(built));
}

static inline int bart_crc_differs(const BartEnvelope *h, const uint8_t *payload) {
    uint32_t crc = bart_crc32(0, (const uint8_t *)h, 16);
    crc = bart_crc32(crc, (const uint8_t *)h->firmware, BART_HEADER - 20);
    return bart_crc32(crc, payload, h->length) != h->crc;
}

#ifndef BUILD_ESP32
static inline bool bart_file_sealed(FILE *f, unsigned kind) {
  BartEnvelope h;
  if (fseek(f, 0, SEEK_SET) || fread(&h, 1, sizeof(h), f) != sizeof(h) ||
      memcmp(h.magic, BART_MAGIC, 4) || h.abi != BART_ABI || h.kind != kind ||
      h.base != 0x4a000000u || !h.length || h.length > 0x300000 ||
      bart_firmware_differs(&h))
    return false;
  uint8_t *payload = malloc(h.length);
  bool ok = payload && fread(payload, 1, h.length, f) == h.length &&
            fgetc(f) == EOF && !ferror(f) && !bart_crc_differs(&h, payload);
  free(payload);
  return ok;
}
#endif
