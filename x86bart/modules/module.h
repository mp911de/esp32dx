#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <stdatomic.h>
#ifdef BUILD_ESP32
#include "esp_heap_caps.h"
#include "esp_timer.h"
#define bart_us esp_timer_get_time
#define BART_DIR "/sdcard/bart/cache"
#else
#include <sys/time.h>
static int64_t bart_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000000LL + tv.tv_usec;
}
#endif
#include "bart_stats.h"
#ifndef BART_COLD
#define BART_COLD
#endif
#ifdef BUILD_ESP32
#define bart_event(...) ((void)0)
#else
#define bart_event printf
#endif
enum { BART_PUBLISH_US = 1000000 };
typedef struct {
    u32 calls, single, outside, changed, flips, checks, native, interpreted;
    unsigned long long smc, maps, maps_bad, cycles, retired;
} BartSeen;
static u32 bart_calls, bart_single, bart_outside, bart_changed, bart_flips, bart_checks;
static BART_COLD struct {
    BartLive live;
    BartPublished out;
    BartSeen seen;
    int64_t at;
    atomic_uint wanted;
} bart;
void bart_count_flip(void) { bart_flips++; }
void bart_count_irq(int irq, unsigned serviced) {
    const u32 depth = (u32)__builtin_popcount(serviced & ~(serviced >> 8 ? 4u : 0u));
    bart.live.irq[irq & (BART_IRQS - 1)]++;
    if (depth > bart.live.depth) bart.live.depth = depth;
}
bool bart_stats_read(BartCopy *out) { return bart_copy_read(&bart.out, out); }
unsigned bart_stats_clear(void) { return atomic_fetch_add(&bart.wanted, 1) + 1; }
static atomic_bool bart_pending = true;
void bart_request_scan(void) {
    atomic_store_explicit(&bart_pending, true, memory_order_release);
}

static void *bart_resize(void *ptr, size_t bytes) {
#ifdef BUILD_ESP32
    return heap_caps_realloc(ptr, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(ptr, bytes);
#endif
}

static void bart_free(void *ptr) {
#ifdef BUILD_ESP32
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}
