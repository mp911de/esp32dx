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
typedef struct {
    u32 magic, abi, generation, lo, hi, functions, slots, shift, signature;
    const AotEntry *hash;
    AotFn *const *fn;
    const AotRange *range;
    const u16 *segs;
    const u32 *reloc;
    const u8 *image;
    u32 bytes;
    const void *services[16];
    BartHint hint;
} Bart;
static const Bart *bart;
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
static bool detect_init, skip_init;
static u32 bart_calls, bart_single, bart_miss, bart_outside, bart_changed,
    bart_flips;
void bart_flip(void) { bart_flips++; }
static atomic_bool bart_pending = true;
void bart_refresh(void) {
    atomic_store_explicit(&bart_pending, true, memory_order_release);
}
static u32 bart_fused, bart_checks, bart_checked_bytes, bart_reject_ip,
    bart_detects;
static u32 bart_pte, bart_map_value, bart_reject_mode;
