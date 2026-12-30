#pragma once

#include "boot-memory.h"
#include "capture.h"
#include "exchange-disc.h"
#include "guest.h"
#include "port-display.h"
#include "preboot.h"
#include "psram.h"
#include "service.h"
#include "task-stacks.h"
#include "text-stream.h"
#include "translation.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#define BUDGET_GUEST GUEST_PSRAM_BYTES(BUDGET_GUEST_MEMORY_MB)
#define BUDGET_CANVAS GUEST_CANVAS_PSRAM_BYTES
#define BUDGET_DISPLAY DISPLAY_PORT_PSRAM_BYTES
#define BUDGET_SOUND (SERVICE_SOUND_PENDING_BYTES + 1U + PSRAM_HEADER)
#if CONFIG_ESP386_AUDIO_RECORDING
#define BUDGET_CAPTURE CAPTURE_PSRAM_BYTES(PSRAM_HEADER)
#else
#define BUDGET_CAPTURE 0U
#endif
#define BUDGET_TEXT (sizeof(TextStream) + PSRAM_HEADER)
#define BUDGET_EXCHANGE EXCHANGE_PSRAM_BYTES(PSRAM_HEADER)
#define BUDGET_ARCHIVE (STACK_SERVICE_JOBS + PSRAM_HEADER)
#define BUDGET_JOB \
	SERVICE_SCREEN_PSRAM_BYTES(GUEST_CANVAS_WIDTH, GUEST_CANVAS_HEIGHT)
#define BUDGET_PREBOOT GUEST_PREBOOT_PSRAM_BYTES
#define BUDGET_TRANSFER \
	(SERVICE_TRANSFER_BYTES + STACK_SERVICE_TRANSFER + PSRAM_HEADER)

#if CONFIG_ESP386_BART
#define BUDGET_TRANSLATION (BART_ARENA_BYTES + PSRAM_HEADER)
#else
#define BUDGET_TRANSLATION 0U
#endif

void memory_budget_apply(void);
