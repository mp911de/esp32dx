#include <stdatomic.h>
#define ARENA_OWNER
#include "bart_stats.h"
#include "bartfile-arena.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_ipc.h"
#include "esp_private/esp_mmu_map_private.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/mmu_hal.h"
#include "priority.h"
#include "psram.h"
#include "riscv/csr.h"
#include "soc/soc.h"
#include "task-stacks.h"
#include "translation.h"

#define BART_SLOT 0x4a000000u
#define BART_SLOT_BYTES 0x300000u

enum { PAGE = ARENA_PAGE, WINDOW = 0x400000, UNCACHED = 0x40000000 };
enum { ROOM = BART_ARENA_BYTES - PAGE };
_Static_assert(ROOM > 0 && ROOM <= BART_SLOT_BYTES && ROOM % PAGE == 0, "arena");
_Static_assert(ARENA_PAGES * PAGE == ROOM, "arena pages");
_Static_assert(ARENA_EDGE + ROOM + ARENA_EDGE <= WINDOW, "window");

static bool table;
static uint32_t physical;

extern size_t bart_tables_size(void);
extern void bart_tables_bind(void *, void *);
extern int _rodata_reserved_end;
void __real_esp_cpu_configure_region_protection(void);

void __wrap_esp_cpu_configure_region_protection(void) {
    const unsigned none = PMP_L, rw = PMP_L | PMP_R | PMP_W, rx = PMP_L | PMP_R | PMP_X;
    PMP_ENTRY_CFG_RESET(10);
    PMP_ENTRY_CFG_RESET(11);
    PMP_ENTRY_CFG_RESET(12);
    PMP_ENTRY_CFG_RESET(13);
    PMP_ENTRY_CFG_RESET(14);
    RV_WRITE_CSR((CSR_PMPADDR0) + 9, (uint32_t)&_rodata_reserved_end >> PMP_SHIFT);
    PMP_ENTRY_SET(10, BART_SLOT, PMP_TOR | rw);
    PMP_ENTRY_SET(11, PMPADDR_NAPOT(BART_SLOT, BART_SLOT + WINDOW), PMP_NAPOT | rx);
    PMP_ENTRY_SET(12, PMPADDR_NAPOT(BART_SLOT + UNCACHED, BART_SLOT + UNCACHED + WINDOW), PMP_NAPOT | none);
    PMP_ENTRY_SET(13, SOC_RTC_IRAM_LOW, none);
    PMP_ENTRY_SET(14, SOC_RTC_IRAM_HIGH, PMP_TOR | rw);
    __real_esp_cpu_configure_region_protection();
}

static void check_protection(void *result) {
    const uint32_t low = RV_READ_CSR(CSR_PMPCFG0 + 2), high = RV_READ_CSR(CSR_PMPCFG0 + 3);
    *(bool *)result = low >> 24 == (PMP_L | PMP_NAPOT | PMP_R | PMP_X) &&
                      (low >> 16 & 255) == (PMP_L | PMP_TOR | PMP_R | PMP_W) &&
                      (high & 255) == (PMP_L | PMP_NAPOT) &&
                      RV_READ_CSR(CSR_PMPADDR0 + 9) == (uint32_t)&_rodata_reserved_end >> PMP_SHIFT &&
                      RV_READ_CSR(CSR_PMPADDR0 + 10) == BART_SLOT >> PMP_SHIFT &&
                      RV_READ_CSR(CSR_PMPADDR0 + 11) ==
                          PMPADDR_NAPOT(BART_SLOT, BART_SLOT + WINDOW) >> PMP_SHIFT;
    asm volatile("fence.i" ::: "memory");
}

static bool mapped(uint32_t address, uint32_t *at) {
    mmu_target_t target;
    if (!mmu_hal_vaddr_to_paddr(1, address, at, &target))
        return false;
    if (target != MMU_TARGET_PSRAM0)
        abort();
    return true;
}

static void map_page(uint32_t to, uint32_t at) {
    uint32_t n;
    mmu_hal_map_region(1, MMU_TARGET_PSRAM0, to, at, PAGE, &n);
    if (n != PAGE)
        abort();
}

static uint32_t shown(uint32_t at) { return physical + (at >= ARENA_EDGE && at - ARENA_EDGE < ROOM ? at - ARENA_EDGE : 0); }

static void sync_window(uint32_t to, uint32_t bytes) {
    ESP_ERROR_CHECK(esp_cache_msync((void *)to, bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST));
}

uint32_t cle_crc32(uint32_t crc, const uint8_t *data, size_t size) { return esp_rom_crc32_le(crc, data, size); }

static struct {
    TaskHandle_t task;
    const char *path;
    BartfileProgram file;
    bool good;
    atomic_bool ready;
} reading;

static bool read_program(const char *path, BartfileProgram *out) {
    const char *why = arena_read(path, out);
    if (!why && out->timer_clock)
        why = "it does not count its steps";
    if (why)
        printf("BART refused %s: %s\n", path, why);
    return !why;
}

static void read_programs(void *unused) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        reading.good = read_program(reading.path, &reading.file);
        atomic_store_explicit(&reading.ready, true, memory_order_release);
    }
}

bool bartfile_open(const char *path, BartfileProgram *out) {
    return read_program(path, out);
}

void bartfile_begin(const char *path, const BartfileProgram *room) {
    reading.path = path;
    reading.file = *room;
    atomic_store_explicit(&reading.ready, false, memory_order_release);
    xTaskNotifyGive(reading.task);
}

bool bartfile_ready(void) { return atomic_load_explicit(&reading.ready, memory_order_acquire); }

void bartfile_wait(void) {
    while (!bartfile_ready())
        vTaskDelay(1);
}

bool bartfile_take(BartfileProgram *out) {
    *out = reading.file;
    return reading.good;
}

bool bartfile_map(BartfileProgram *p, uint32_t at, const void *const *abi, size_t calls) {
    if (at < ARENA_EDGE || at + p->banks > ARENA_EDGE + ROOM)
        return false;
    if (!table) {
        memcpy(arena + BARTFILE_ABI_OFFSET, abi, calls * sizeof *abi);
        ESP_ERROR_CHECK(esp_cache_msync(arena, ARENA_GRAIN, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE));
        sync_window(BART_SLOT, ARENA_GRAIN);
        table = true;
    }
    p->at = at;
    arena_shift(p);
    ESP_ERROR_CHECK(esp_cache_msync(arena + p->room + p->rooms, p->banks, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE));
    sync_window(BART_SLOT + at, p->banks);
    asm volatile("fence.i" ::: "memory");
    p->bank = (const uint8_t *)(BART_SLOT + at);
    return p->lent = true;
}

void bartfile_close(BartfileProgram *p) { memset(p, 0, sizeof *p); }

enum { CLEAR_WAIT_MS = 10, CLEAR_WAITS = 100, PULL_TRIES = 4 };
EXT_RAM_BSS_ATTR static BartCopy pulled, served;
EXT_RAM_BSS_ATTR static char text[BART_JSON_BYTES];

bool translation_pull(void) {
    for (int i = 0; i < PULL_TRIES; i++)
        if (bart_stats_read(&pulled)) {
            served = pulled;
            return true;
        }
    return false;
}

const char *translation_json(void) { return bart_stats_json(&served, BART_FIRMWARE, text, sizeof text) ? text : NULL; }

size_t translation_panel(char *json, size_t capacity) { return bart_stats_panel(&served, json, capacity); }

bool translation_clear(void) {
    const unsigned wanted = bart_stats_clear();
    for (int i = 0; i < CLEAR_WAITS; i++) {
        vTaskDelay(pdMS_TO_TICKS(CLEAR_WAIT_MS));
        if (translation_pull() && (int)(served.clears - wanted) >= 0)
            return true;
    }
    return false;
}

void translation_start(void) {
    const void *window = NULL;
    bool here = false, there = false;
    check_protection(&here);
    ESP_ERROR_CHECK(esp_ipc_call_blocking(1 - xPortGetCoreID(), check_protection, &there));
    const esp_err_t error = esp_mmu_map_reserve_block_with_caps(
        WINDOW, MMU_MEM_CAP_EXEC | MMU_MEM_CAP_READ | MMU_MEM_CAP_32BIT, MMU_TARGET_PSRAM0, &window);
    const bool ready = here && there && error == ESP_OK && window == (void *)BART_SLOT;
    uint8_t *memory = ready ? psram_take(PSRAM_TRANSLATION, BART_ARENA_BYTES) : NULL;
    if (memory)
        arena = (uint8_t *)(((uint32_t)memory + PAGE - 1) & ~(PAGE - 1));
    uint32_t at;
    if (arena && !mapped((uint32_t)arena, &physical))
        arena = NULL;
    for (uint32_t i = 0; arena && i < ARENA_PAGES; i++)
        if (!mapped((uint32_t)arena + i * PAGE, &at) || at != physical + i * PAGE)
            arena = NULL;
    for (uint32_t i = 0; arena && i < WINDOW; i += PAGE)
        map_page(BART_SLOT + i, shown(i));
    const size_t before = arena ? arena - memory : 0, size = (bart_tables_size() + 15) & ~(size_t)15;
    uint8_t *const after = arena + ROOM, *tables = !arena ? NULL : before >= size ? memory : after;
    if (tables)
        memset(tables, 0, bart_tables_size());
    else if (!(tables = heap_caps_calloc(1, bart_tables_size(), MALLOC_CAP_SPIRAM)))
        abort();
    bart_tables_bind(tables, arena ? arena + ARENA_GRAIN : NULL);
    if (arena) {
        static StaticTask_t control;
        const bool first = tables == memory;
        uint8_t *const other = first ? after : memory;
        const bool apart = (first ? PAGE - before : before) >= STACK_BARTFILE;
        reading.task = xTaskCreateStaticPinnedToCore(read_programs, "bartfile", STACK_BARTFILE, NULL, PRIORITY_BARTFILE,
                                                     apart ? other : tables + size, &control, CORE_DEVICES);
    }
    printf("BART ready=%d protection=%d/%d window=%p arena=%p\n", arena != NULL, here, there, window, arena);
}
