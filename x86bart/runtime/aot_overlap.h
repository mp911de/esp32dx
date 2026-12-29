#ifndef AOT_OVERLAP_H
#define AOT_OVERLAP_H
static inline u32 aot_rep_range(s32 df, u32 base, u32 di, u32 n, u32 size, u32 *bytes)
{
	const u32 more = (n - 1) * size;
	const bool whole = df > 0 ? di + more + size > 0x10000 : di < more || di + size > 0x10000;
	*bytes = whole ? 0x10000 + size : more + size;
	return whole ? base : base + di - (df > 0 ? 0 : more);
}
#endif
