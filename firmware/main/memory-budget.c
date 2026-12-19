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
		"i"(BUDGET_FIRMWARE_LIMIT));
}
#endif

_Static_assert(
	BUDGET_FIXED + BUDGET_FIRMWARE_LIMIT + BUDGET_DISPLAY <= BUDGET_DEVICE,
	"the Guest, largest local display, firmware and reserve must fit PSRAM");

void memory_budget_apply(void) {
#ifdef CONFIG_IDF_TARGET_LINUX
	const size_t firmware = BUDGET_FIRMWARE_LIMIT;
#else
	extern const uint8_t budget_firmware_used[];
	const size_t firmware = (uintptr_t)budget_firmware_used;
#endif
	const size_t budgets[PSRAM_ITEMS] = {
		[PSRAM_GUEST] = BUDGET_GUEST,
		[PSRAM_CANVAS] = BUDGET_CANVAS,
		[PSRAM_PICTURE] = BUDGET_PICTURE(firmware),
		[PSRAM_SOUND] = BUDGET_SOUND,
		[PSRAM_CAPTURE] = BUDGET_CAPTURE,
		[PSRAM_TEXT] = BUDGET_TEXT,
		[PSRAM_EXCHANGE] = BUDGET_EXCHANGE,
		[PSRAM_ARCHIVE] = BUDGET_ARCHIVE,
		[PSRAM_PREBOOT] = BUDGET_PREBOOT,
		[PSRAM_TRANSFER] = BUDGET_TRANSFER};
	psram_budget(budgets);
}
