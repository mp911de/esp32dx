#include "esp_cache.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_ipc.h"
#include "esp_private/esp_mmu_map_private.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/mmu_hal.h"
#include "psa/crypto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOT 0x4a000000u
#define PAGE 65536u
static const unsigned char public_key[] = {
#include "public.h"
};
static bool ready;
static uint8_t *buffer;
static uint8_t *arena;
static unsigned span;
static uint32_t physical;
void *bart_arena_tail(size_t size);
void *bart_arena_tail(size_t size) {
  return arena && buffer && span <= (3u << 20) && size <= (3u << 20) - span
             ? arena + span
             : NULL;
}
static mbedtls_svc_key_id_t bart_key;
extern int bart_bind(void *, size_t);
extern int bart_bundle_bind(void *, size_t);
extern int bart_full_bind(void *, size_t);
extern int bart_le_bind(void *, size_t);
void *bart_le_load(const char *,size_t *);
void *bart_boot_load(const char *,size_t *);
void *bart_kernel_load(const char *,size_t *);
void *bart_bundle_load(const char *,size_t *);
void *bart_full_load(const char *,size_t *);
void *bart_load(const char *, size_t *);
void bart_start(void);

static void check_pmp(void *arg) {
  unsigned cfg, addr, alias, deny;
  asm volatile(
      "csrr %0,pmpcfg2\ncsrr %1,pmpaddr11\ncsrr %2,pmpcfg3\ncsrr %3,pmpaddr12"
      : "=r"(cfg), "=r"(addr), "=r"(deny), "=r"(alias));
  *(bool *)arg = (cfg >> 24) == 0x9d && addr == (SLOT + 0x1fffff) / 4 &&
                 (deny & 255) == 0x98 && alias == (SLOT + 0x401fffff) / 4;
  asm volatile("fence.i" ::: "memory");
}
static bool mapped(unsigned p, uint32_t *phys) {
  mmu_target_t target;
  if (!mmu_hal_vaddr_to_paddr(1, p, phys, &target))
    return false;
  if (target != MMU_TARGET_PSRAM0)
    abort();
  return true;
}
static void move_pages(unsigned from, unsigned to) {
  uint32_t n, p;
  for (unsigned i = 0; i < span; i += PAGE)
    if (!mapped(from + i, &p) || p != physical + i || mapped(to + i, &p))
      abort();
  mmu_hal_unmap_region(1, from, span);
  mmu_hal_map_region(1, MMU_TARGET_PSRAM0, to, physical, span, &n);
  if (n != span)
    abort();
  for (unsigned i = 0; i < span; i += PAGE)
    if (mapped(from + i, &p) || !mapped(to + i, &p) || p != physical + i)
      abort();
  ESP_ERROR_CHECK(
      esp_cache_msync((void *)to, span,
                      ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                          (to == SLOT ? ESP_CACHE_MSYNC_FLAG_TYPE_INST
                                      : ESP_CACHE_MSYNC_FLAG_TYPE_DATA)));
  asm volatile("fence.i" ::: "memory");
}
static void unload(void) {
  if (!buffer)
    return;
  ESP_ERROR_CHECK(esp_cache_msync((void *)SLOT, span,
                                  ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                                      ESP_CACHE_MSYNC_FLAG_TYPE_INST));
  move_pages(SLOT, (unsigned)buffer);
  buffer = NULL;
}
typedef struct {
  char magic[4];
  uint16_t abi, kind;
  uint32_t length, base;
  uint8_t signature[64];
} Header;
_Static_assert(sizeof(Header) == 80, "header");
static int verify(Header *h) {
  psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
  uint8_t hash[32];
  size_t n;
  int err = psa_hash_setup(&op, PSA_ALG_SHA_256);
  if (!err)
    err = psa_hash_update(&op, (uint8_t *)h, 16);
  if (!err)
    err = psa_hash_update(&op, buffer, h->length);
  if (!err)
    err = psa_hash_finish(&op, hash, sizeof(hash), &n);
  psa_hash_abort(&op);
  if (!err)
    err = psa_verify_hash(bart_key, PSA_ALG_ECDSA(PSA_ALG_SHA_256), hash, n,
                          h->signature, 64);
  return err;
}
static void *load_file(const char *path, unsigned kind, size_t *bytes) {
  int64_t start = esp_timer_get_time();
  unload();
  *bytes = 0;
  if (!path || !ready)
    return NULL;
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  Header h;
  int reason = 1;
  if (fread(&h, 1, sizeof(h), f) != sizeof(h) || memcmp(h.magic, "BART", 4) ||
      h.abi != 1 || h.kind != kind || h.base != SLOT || h.length > (3u << 20) ||
      h.length < (kind ? 256 : 8))
    goto reject;
  span = (h.length + PAGE - 1) & ~(PAGE - 1);
  reason = 2;
  buffer = arena ? arena : heap_caps_aligned_alloc(PAGE, 3u << 20,
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buffer) {
    printf("BART allocation=%u largest=%u\n", 3u << 20,
           heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    goto reject;
  }
  reason = 5;
  if (!mapped((unsigned)buffer, &physical))
    goto reject;
  reason = 6;
  for (uint32_t i = 0, p; i < span; i += PAGE)
    if (!mapped((unsigned)buffer + i, &p) || p != physical + i ||
        mapped(SLOT + i, &p))
      goto reject;
  reason = 3;
  for (unsigned i = 0; i < h.length; i += 16384) {
    size_t n = h.length - i;
    if (n > 16384)
      n = 16384;
    if (fread(buffer + i, 1, n, f) != n)
      goto reject;
  }
  if (fgetc(f) != EOF || ferror(f))
    goto reject;
  int64_t read_end = esp_timer_get_time();
  reason = verify(&h);
  if (reason)
    goto reject;
  int64_t signed_end = esp_timer_get_time();
  reason = 4;
  if (kind == 1 || kind == 5 || kind == 6) {
    unsigned mode = buffer[254] | ((unsigned)buffer[255] << 8);
    if ((mode == 5 || mode == 6 ? mode : 1) != kind)
      goto reject;
  }
  if (kind && (kind==7 ? bart_bundle_bind(buffer,h.length) :
               kind==4 ? bart_le_bind(buffer,h.length) :
               kind==3 ? bart_full_bind(buffer,h.length) : bart_bind(buffer, h.length)))
    goto reject;
  fclose(f);
  memset(buffer + h.length, 0, span - h.length);
  ESP_ERROR_CHECK(esp_cache_msync(buffer, span,
                                  ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                                      ESP_CACHE_MSYNC_FLAG_INVALIDATE));
  move_pages((unsigned)buffer, SLOT);
  if (!arena) {
    arena = buffer;
    printf("BART arena=%p bytes=%u\n", arena, 3u << 20);
  }
  *bytes = h.length;
  if (kind)
    printf(
        "BART %s bytes=%u ram=%u read=%lld verify=%lld total=%lld us free=%u\n",
        path, *bytes, span, read_end - start, signed_end - read_end,
        esp_timer_get_time() - start,
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  return (void *)SLOT;
reject:
  fclose(f);
  if (!arena)
    heap_caps_free(buffer);
  buffer = NULL;
  printf("BART reject %s %d\n", path, reason);
  return NULL;
}
void *bart_bundle_load(const char *path,size_t *bytes) { return load_file(path,7,bytes); }
void *bart_kernel_load(const char *path,size_t *bytes) { return load_file(path,6,bytes); }
void *bart_boot_load(const char *path,size_t *bytes) { return load_file(path,5,bytes); }
void *bart_le_load(const char *path,size_t *bytes) { return load_file(path,4,bytes); }
void *bart_full_load(const char *path,size_t *bytes) { return load_file(path,3,bytes); }
void *bart_load(const char *path, size_t *bytes) {
  return load_file(path, 1, bytes);
}
#ifdef BART_STRESS
static __attribute__((noinline)) int direct(void) {
  asm volatile("");
  return 42;
}
static unsigned cycles(int (*volatile fn)(void)) {
  unsigned t = esp_cpu_get_cycle_count();
  for (int i = 0; i < 10000; i++)
    fn();
  return esp_cpu_get_cycle_count() - t;
}
static void probe(void *parent) {
  size_t n;
  bool ok = true;
  const char *invalid[] = {"/sdcard/xtbad.bin", "/sdcard/xtabi.bin",
                           "/sdcard/xtcut.bin"};
  for (int i = 0; i < 3; i++)
    if (load_file(invalid[i], 0, &n))
      ok = false;
  int i = 0;
  for (; i < 1000 && ok; i++) {
    int (*fn)(void) =
        load_file(i % 2 ? "/sdcard/xtb.bin" : "/sdcard/xta.bin", 0, &n);
    if (!fn) {
      ok = false;
      break;
    }
    int result = fn();
    if (i < 4)
      printf("BART tiny=%d calls=10000 linked=%u loaded=%u\n", result,
             cycles(direct), cycles(fn));
    ok = result == 42 + i % 2;
    if (!(i % 32))
      vTaskDelay(1);
  }
  unload();
  ready = ok;
  printf("BART alternations=%d ok=%d\n", i, ok);
  xTaskNotifyGive(parent);
  vTaskDelete(NULL);
}
#endif
void bart_start(void) {
  const void *window = NULL;
  bool here = false, there = false;
  check_pmp(&here);
  ESP_ERROR_CHECK(
      esp_ipc_call_blocking(1 - xPortGetCoreID(), check_pmp, &there));
  int err = esp_mmu_map_reserve_block_with_caps(
      4u << 20, MMU_MEM_CAP_EXEC | MMU_MEM_CAP_READ | MMU_MEM_CAP_32BIT,
      MMU_TARGET_PSRAM0, &window);
  printf("BART pmp=%d/%d window=%p err=%d\n", here, there, window, err);
  if (err || window != (void *)SLOT || !here || !there)
    return;
  psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_usage_flags(&a, PSA_KEY_USAGE_VERIFY_HASH);
  psa_set_key_algorithm(&a, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
  psa_set_key_type(&a, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&a, 256);
  err = psa_import_key(&a, public_key, sizeof(public_key), &bart_key);
  psa_reset_key_attributes(&a);
  if (err) {
    printf("BART bart_key=%d\n", err);
    return;
  }
  ready = true;
#ifdef BART_STRESS
  if (xTaskCreatePinnedToCore(probe, "probe", 16384,
                              xTaskGetCurrentTaskHandle(), 5, NULL,
                              1) == pdPASS)
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  else
    ready = false;
#endif
  printf("BART ready=%d\n", ready);
}
