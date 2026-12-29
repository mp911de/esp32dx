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
static u32 bart_calls, bart_single, bart_outside, bart_changed, bart_flips;
void bart_count_flip(void) { bart_flips++; }
static atomic_bool bart_pending = true;
void bart_request_scan(void) {
    atomic_store_explicit(&bart_pending, true, memory_order_release);
}
static u32 bart_checks, bart_detects;
static u32 bart_pte, bart_map_value, bart_reject_mode;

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
