static bool bart_le_valid(const u32 h[16], const u8 *hint, size_t bytes) {
  const u32 slot = 0x4a000000, size = h[4];
  if (bytes < 256 || bytes > 0x300000 || h[0] != 0x54524142 ||
      (h[1] != 4 && h[1] != 0x10004) ||
      !h[2] || h[3] || size < 16 || size > 0xa0000 || size > bytes - 256 ||
      h[5] != 1 || h[6] != slot + 256 || h[7] != (size + 4095) / 4096 ||
      h[8] <= h[6] || (h[8] & 3) || h[8] > slot + bytes ||
      h[14] != slot + bytes - size || h[9] > bytes / 88 ||
      (h[9] ? (h[10] != ((h[8] + h[7] * 2 + 3) & ~3u) ||
               h[10] + h[9] * 88 != h[14])
            : (h[10] || h[8] + h[7] * 2 != h[14])) ||
      h[15] != bytes || hint[4] != 1 || hint[5] || hint[126] != 8 || hint[127])
    return false;
  for (unsigned i = 0; i < 3; i++) {
    unsigned pos = hint[24 + i * 18] | (unsigned)hint[25 + i * 18] << 8;
    if (pos > 4080 || pos + 16 > size)
      return false;
  }
  return true;
}
static bool bart_le_records_valid(const u32 *h, const u8 *payload) {
  if (!h[9])
    return true;
  const u32 *r = (const u32 *)(payload + (h[10] - 0x4a000000u));
  u32 previous = 0;
  for (unsigned i = 0; i < h[9]; i++, r += 22) {
    if ((i && r[0] <= previous) || r[0] > h[4] - 5 || r[2] < 16 ||
        r[1] >= r[2] || r[3] > h[4] - 4 || r[5] > h[4] - 4 || r[3] == r[5] ||
        r[3] == r[0] + 1 || r[5] == r[0] + 1 || r[4] >= r[2] || r[6] >= r[2])
      return false;
    for (unsigned j = 0; j < 3; j++)
      if (r[7 + j * 5] > r[2] - 16)
        return false;
    previous = r[0];
  }
  return true;
}
