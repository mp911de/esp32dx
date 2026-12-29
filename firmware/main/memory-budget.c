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

_Static_assert(BUDGET_INTERNAL_LARGEST >= DISPLAY_PORT_STRIP_BYTES,
			   "the display strip fits the largest internal allocation");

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
	const size_t budgets[PSRAM_ITEMS] = {
		[PSRAM_GUEST] = BUDGET_GUEST,
		[PSRAM_CANVAS] = BUDGET_CANVAS,
		[PSRAM_PICTURE] = BUDGET_DISPLAY,
		[PSRAM_SOUND] = BUDGET_SOUND,
		[PSRAM_CAPTURE] = BUDGET_CAPTURE,
		[PSRAM_TEXT] = BUDGET_TEXT,
		[PSRAM_EXCHANGE] = BUDGET_EXCHANGE,
		[PSRAM_ARCHIVE] = BUDGET_ARCHIVE,
		[PSRAM_JOB] = BUDGET_JOB,
		[PSRAM_PREBOOT] = BUDGET_PREBOOT,
		[PSRAM_TRANSFER] = BUDGET_TRANSFER,
		[PSRAM_TRANSLATION] = BUDGET_TRANSLATION};
	psram_budget(budgets);
}
