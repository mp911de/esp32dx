#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <stdatomic.h>
#ifdef BUILD_ESP32
#include "esp_timer.h"
#define bart_us esp_timer_get_time
#define BART_DIR "/sdcard"
extern void *bart_load(const char *, size_t *);
extern void bart_unload(void);
#else
#include <dlfcn.h>
#include <sys/time.h>
#ifndef BART_DIR
#define BART_DIR "./modules"
#endif
static int64_t bart_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000000LL + tv.tv_usec;
}
#endif
typedef struct {
    u32 pos;
    u16 count;
    u8 key[16];
    u16 segs[53];
} BartHint;
enum {
    HINT_ORIGIN = 1, HINT_ENTRY, HINT_JUMP, HINT_LOADER, HINT_LOADER_CODE,
    HINT_TRANSFER = 5, HINT_TRANSFER_END,
    HINT_COPIED = 33, HINT_COPY_ENTRY, HINT_COPY_RETURN, HINT_PROGRAM,
    HINT_BANK_FIRST = 17, HINT_BANK_LAST = 19, HINT_BANK_ORDINAL = 21, HINT_BANK_COUNT,
    HINT_BANK_SEGMENT, HINT_BANK_ENTRY, HINT_BANK_PROGRAM,
    HINT_NE_ANCHORS = 23, HINT_NE_KEYS = 26, HINT_NE_LAST = 50,
    HINT_MODE = 52
};
enum { BART_DOS, BART_DRIVER = 4, BART_BOOT, BART_KERNEL, BART_LE32 = 8, BART_WIN16_FULL = 16 };
typedef struct {
    u32 magic, abi, generation, lo, hi, functions, slots, shift, signature;
    const AotEntry *hash;
    AotFn *const *fn;
    const AotRange *range;
    const u16 *segs;
    const u32 *reloc;
    const u8 *image;
    u32 bytes;
    const void *table[16];
    BartHint hint;
} Bart;
static const Bart *bart;
static enum { BART_NONE, BART_LOADED, BART_PLACED } bart_stage;
static bool bart_hold(const Bart *loaded) {
    bart = loaded;
    bart_stage = loaded ? BART_LOADED : BART_NONE;
    return loaded != NULL;
}
#ifndef BART_LINKED
#define AOT_LO (bart->lo)
#define AOT_HI (bart->hi)
#define AOT_FUNCS (bart->functions)
#define AOT_HASH_N (bart->slots)
#define AOT_HASH_SHIFT (bart->shift)
#define AOT_SIGNATURE (bart->signature)
#define aot_fn (bart->fn)
#define aot_range (bart->range)
#define aot_segs (bart->segs)
#define aot_hash (bart->hash)
#define aot_reloc (bart->reloc)
#define aot_image (bart->image)
#endif
#define MAX_FUNCTIONS 1024
static bool detect_ready, skip_list_ready;
static u32 bart_calls, bart_single, bart_miss, bart_outside, bart_changed,
    bart_flips;
void bart_count_flip(void) { bart_flips++; }
static atomic_bool bart_pending = true;
void bart_request_scan(void) {
    atomic_store_explicit(&bart_pending, true, memory_order_release);
}
static u32 bart_fused, bart_checks, bart_checked_bytes, bart_reject_ip,
    bart_detects;
static u32 bart_pte, bart_map_value, bart_reject_mode;
