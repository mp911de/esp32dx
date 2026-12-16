#include "memory-budget.h"

#include "sdkconfig.h"

#ifndef CONFIG_IDF_TARGET_LINUX
#include "freertos/FreeRTOS.h"

_Static_assert(BUDGET_INTERNAL_IDF_STACKS ==
				   CONFIG_ESP_TIMER_TASK_STACK_SIZE +
					   CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE +
					   CONFIG_LWIP_TCPIP_TASK_STACK_SIZE +
					   2 * CONFIG_FREERTOS_IDLE_TASK_STACKSIZE +
					   2 * CONFIG_ESP_IPC_TASK_STACK_SIZE +
					   CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH +
					   CONFIG_ESP_MAIN_TASK_STACK_SIZE,
			   "the internal account counts the configured IDF stacks");
_Static_assert(BUDGET_INTERNAL_ETHERNET ==
				   (CONFIG_ETH_DMA_RX_BUFFER_NUM +
					CONFIG_ETH_DMA_TX_BUFFER_NUM) *
					   (CONFIG_ETH_DMA_BUFFER_SIZE + 32),
			   "the internal account counts the configured Ethernet buffers");
#ifdef BUDGET_RADIO_PRESENT
_Static_assert(BUDGET_RADIO_SDIO_BUFFER == CONFIG_ESP_HOSTED_HOST_SDIO_BUF_MAX,
			   "the host refuses SDIO buffers above the counted size");
_Static_assert(BUDGET_RADIO_SDIO_POOL >=
				   (CONFIG_ESP_HOSTED_HOST_SDIO_RX_Q_SIZE + 11) * 1536,
			   "the internal account counts the SDIO buffer pool");
_Static_assert(CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS == 2,
			   "the internal account counts two staging buffers and one "
			   "Tx aggregate");
_Static_assert(CONFIG_ESP_HOSTED_HOST_SDIO_USE_MEMPOOL,
			   "SDIO frames come from the pool allocated at start");
_Static_assert(CONFIG_ESP_HOSTED_HOST_SDIO_TX_WAIT_MS > 0,
			   "a stalled Radio module cannot block LwIP");
_Static_assert(CONFIG_ESP_HOSTED_HOST_SDIO_TX_Q_SIZE == 5,
			   "the internal account counts 15 queued Tx copies");
_Static_assert(CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP&&
				   CONFIG_BT_ALLOCATION_FROM_SPIRAM_FIRST,
			   "LwIP and Bluedroid allocate from PSRAM first");
#endif

#define BUDGET_INTERNAL \
	(BUDGET_INTERNAL_FIXED + BUDGET_INTERNAL_ALL_TASKS * sizeof(StaticTask_t))

void budget_internal_symbols(void);
void budget_internal_symbols(void) {
	__asm__(
		".globl budget_internal_bytes\n"
		".set budget_internal_bytes, %0\n"
		".globl budget_internal_margin\n"
		".set budget_internal_margin, %1\n"
		".globl budget_internal_largest\n"
		".set budget_internal_largest, %2\n"
		".globl budget_firmware_bytes\n"
		".set budget_firmware_bytes, %3\n" ::"i"(BUDGET_INTERNAL),
		"i"(BUDGET_INTERNAL_MARGIN), "i"(BUDGET_INTERNAL_LARGEST),
		"i"(BUDGET_FIRMWARE));
}
#endif

_Static_assert(BUDGET_FIXED <= BUDGET_DEVICE,
			   "the firmware copy, the Guest, its fixed items and the counted "
			   "reserve must fit "
			   "the PSRAM of the Device");
_Static_assert(BUDGET_TOTAL <= BUDGET_DEVICE,
			   "the outputs granted beside the Guest must fit the PSRAM of the "
			   "Device");
_Static_assert(BUDGET_GUEST_MEMORY_MB != 12 ||
				   (BUDGET_DESKTOP_FITS && BUDGET_DISPLAY_FITS),
			   "a 12 MiB Guest keeps the Remote desktop and local display");

void memory_budget_apply(void) {
	static const size_t budgets[PSRAM_ITEMS] = {
		[PSRAM_GUEST] = BUDGET_GUEST,
		[PSRAM_CANVAS] = BUDGET_CANVAS,
		[PSRAM_DISPLAY] = BUDGET_DISPLAY_FITS ? BUDGET_DISPLAY : 0,
		[PSRAM_DESKTOP] = BUDGET_DESKTOP_FITS ? BUDGET_DESKTOP : 0,
		[PSRAM_SOUND] = BUDGET_SOUND,
		[PSRAM_CAPTURE] = BUDGET_CAPTURE,
		[PSRAM_TEXT] = BUDGET_TEXT,
		[PSRAM_EXCHANGE] = BUDGET_EXCHANGE,
		[PSRAM_ARCHIVE] = BUDGET_ARCHIVE,
		[PSRAM_PREBOOT] = BUDGET_PREBOOT};
	psram_budget(budgets);
}
