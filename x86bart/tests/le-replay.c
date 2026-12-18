#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
#include "../modules/le-format.h"
#include "../modules/le-rv32.h"

int main(int argc, char **argv) {
  bool all = argc == 4 && !strcmp(argv[3], "--all");
  if (argc != 3 && !all)
    return 1;
  FILE *f = fopen(argv[1], "rb"), *ref = fopen(argv[2], "rb");
  if (!f || !ref || fseek(f, 0, SEEK_END))
    return 1;
  long size = ftell(f);
  if (size < 336 || size > 80 + 0x300000 || fseek(f, 80, SEEK_SET))
    return 1;
  u8 *payload = malloc(size - 80);
  if (!payload || fread(payload, 1, size - 80, f) != (size_t)(size - 80) ||
      !bart_le_valid((const u32 *)payload, payload + 128, size - 80) ||
      !bart_le_records((const u32 *)payload, payload))
    return 1;
  unsigned matched = 0, declined = 0, changed = 0;
  u32 row[59];
  size_t n;
  while ((n = fread(row, 1, sizeof row, ref)) == sizeof row) {
    u32 *before = row + 3, *after = before + 28, ip = before[16], off = row[0];
    u32 req[12] = {ip - off, ip, row[1], row[2]}, out[10];
    memcpy(req + 4, before, 32);
    const u32 *h = (const u32 *)payload;
    bool carry = row[1] == 0xf5 || row[1] == 0xf8 || row[1] == 0xf9;
    bool load = row[1] == 0x8b;
    u32 word = 0;
    if (load && fread(&word, sizeof word, 1, ref) != 1)
      return 1;
    bool memory = load && (row[2] & 255) < 192;
    bool cross = false;
    u32 target = 0;
    for (unsigned j = 0; j < h[9]; j++) {
      const u32 *r = (const u32 *)(payload + (h[10] - 0x4a000000u) + 88 * j);
      if (r[0] == off && !carry) {
        target = row[2] - r[1];
        cross = true;
        break;
      }
    }
    for (unsigned variant = 0; variant < (cross ? 5 : 3); variant++) {
      req[2] = row[1] ^ (variant == 1);
      req[3] = carry && variant == 2 ? 2 : row[2] ^ (variant == 2);
      if (!le_rv_execute_load(payload, req, out, target ^ (variant == 4),
                              cross && variant != 3, memory ? (const u8 *)&word : NULL) ||
          (out[0] && variant))
        return 1;
      if (out[0] && (row[1] == 0x74 || row[1] == 0x75) &&
          out[0] != 4u + ((row[1] == 0x74) == !!(before[17] & 64)))
        return 1;
      u32 actual[28];
      memcpy(actual, before, sizeof actual);
      memcpy(actual, out + 2, 32);
      actual[16] = out[1];
      if (carry && out[0]) {
        if (out[0] != 2 && out[0] != 3)
          return 1;
        actual[17] = (actual[17] & ~1u) | (out[0] - 2);
      }
      if (memcmp(actual, out[0] ? after : before, sizeof actual))
        return 1;
      if (variant)
        changed++;
      else if (out[0])
        matched++;
      else
        declined++;
    }
  }
  printf("x86 samples matched=%u fallback=%u changed=%u state-bytes=112\n",
         matched, declined, changed);
  return n || ferror(ref) || !matched || (all && declined);
}
