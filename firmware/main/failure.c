#include "failure.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device-status.h"
#include "disk-problem.h"
#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest.h"
#include "preboot.h"
#include "service.h"
#include "storage.h"

enum { KB = 1024, MB = KB * KB, GB = 1000000000 };

static void space(char* row, size_t capacity, const char* name,
				  uint64_t free_bytes, uint64_t total, unsigned unit,
				  const char* suffix) {
	const unsigned tenths = (unsigned)((free_bytes * 10 + unit / 2) / unit);
	char available[24];
	char size[24];
	(void)snprintf(available, sizeof(available), "%u.%u %s", tenths / 10,
				   tenths % 10, suffix);
	if (unit == KB) {
		(void)snprintf(available, sizeof(available), "%u KB",
					   (unsigned)(free_bytes / KB));
	}
	if (unit == GB) {
		const unsigned total_tenths =
			(unsigned)((total * 10 + unit / 2) / unit);
		(void)snprintf(size, sizeof(size), "%u.%u GB", total_tenths / 10,
					   total_tenths % 10);
	} else {
		(void)snprintf(size, sizeof(size), "%u %s", (unsigned)(total / unit),
					   suffix);
	}
	(void)snprintf(row, capacity, "%-9s%7s free (%7s total)", name, available,
				   size);
}

void failure_show(Framebuffer* framebuffer, Problem* problem) {
	service_console_printf("%s", problem->reason);
	for (int i = 0; i < 3 && problem->details[i][0]; i++) {
		service_console_printf("%s", problem->details[i]);
	}
	if (!framebuffer) {
		return;
	}
	const size_t width = sizeof(problem->footer[0]);
	(void)snprintf(problem->footer[0], width, "esp386dx %s (Build %s)",
				   esp_app_get_description()->version, ESP386_VARIANT);
	device_chip_description(problem->footer[1], width);
	const unsigned caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
	space(problem->footer[2], width, "SRAM", heap_caps_get_free_size(caps),
		  heap_caps_get_total_size(caps), KB, "KB");
	space(problem->footer[3], width, "PSRAM", psram_free(),
		  esp_psram_get_size(), MB, "MB");
	uint64_t total = 0, available = 0;
	if (storage_card(&total, &available) == STORAGE_CARD_READY && total) {
		space(problem->footer[4], width, "SD Card", available, total, GB, "GB");
	}
	while (!framebuffer_draw_begin(framebuffer)) {
		vTaskDelay(1);
	}
	problem_draw(problem, framebuffer->canvas, framebuffer->stride);
	framebuffer_draw_end(framebuffer, 0, 0, PREBOOT_WIDTH, PREBOOT_HEIGHT);
}

void failure_memory(Problem* problem, size_t requested, size_t largest) {
	*problem = (Problem){.reason = "Guest RAM allocation failed"};
	(void)snprintf(problem->details[0], sizeof(problem->details[0]),
				   "%-16s%u MB", "Requested", (unsigned)(requested / MB));
	const bool whole = largest >= MB && largest % MB == 0;
	(void)snprintf(problem->details[1], sizeof(problem->details[1]),
				   "%-16s%u %s", "Largest block",
				   (unsigned)(largest / (whole ? MB : KB)),
				   whole ? "MB" : "KB");
}

void failure_startup(Problem* problem, const char* stage) {
	*problem = (Problem){.reason = "Guest initialization failed"};
	if (strcmp(stage, "Guest task stack") == 0) {
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s%s", "Allocation", stage);
		(void)snprintf(problem->details[1], sizeof(problem->details[1]),
					   "%-16s%u KB PSRAM", "Unavailable", GUEST_STACK / KB);
	} else {
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s%s", "Stage", stage);
	}
}

void failure_cpu(Framebuffer* framebuffer, uint32_t cs, uint32_t ip) {
	Problem problem = {.reason = "CPU core abort"};
	(void)snprintf(problem.details[0], sizeof(problem.details[0]),
				   "%-16s0x%04X", "CS", (unsigned)cs);
	(void)snprintf(problem.details[1], sizeof(problem.details[1]),
				   "%-16s0x%08X", "EIP", (unsigned)ip);
	failure_show(framebuffer, &problem);
}

void failure_storage(Framebuffer* framebuffer, const char* disk) {
	Problem problem = {.reason = "SD Card removed"};
	if (disk && disk[0]) {
		(void)snprintf(problem.details[0], sizeof(problem.details[0]), "%-16s0",
					   "Disk");
		uint32_t lba = 0;
		if (storage_last_read(disk, &lba)) {
			(void)snprintf(problem.details[1], sizeof(problem.details[1]),
						   "%-16s0x%08X", "Last read LBA", (unsigned)lba);
		}
	}
	failure_show(framebuffer, &problem);
}

void failure_disk(Framebuffer* framebuffer, const char* reason) {
	Problem problem;
	disk_problem(&problem, reason);
	failure_show(framebuffer, &problem);
}

static void panic_details(Problem* problem, const char* task, unsigned cause,
						  unsigned pc) {
	(void)snprintf(problem->details[0], sizeof(problem->details[0]),
				   "%-16s%.16s", "Task", task);
	if (cause == 2) {
		(void)snprintf(problem->details[1], sizeof(problem->details[1]),
					   "%-16sIllegal instruction", "Exception");
	} else {
		(void)snprintf(problem->details[1], sizeof(problem->details[1]),
					   "%-16s0x%08X", "MCAUSE", cause);
	}
	(void)snprintf(problem->details[2], sizeof(problem->details[2]),
				   "%-16s0x%08X", "PC", pc);
}

bool failure_previous_boot(Problem* problem) {
	const esp_reset_reason_t reset = esp_reset_reason();
	const char* reason = NULL;
	switch (reset) {
		case ESP_RST_PANIC:
			reason = "Panic";
			break;
		case ESP_RST_TASK_WDT:
			reason = "Task watchdog";
			break;
		case ESP_RST_INT_WDT:
			reason = "Interrupt watchdog";
			break;
		case ESP_RST_WDT:
			reason = "Watchdog";
			break;
		case ESP_RST_CPU_LOCKUP:
			reason = "CPU lockup";
			break;
		default:
			return false;
	}
	*problem = (Problem){.reason = "Firmware panic"};
	(void)snprintf(problem->details[0], sizeof(problem->details[0]), "%-16s%s",
				   "Reset", reason);
	if (reset == ESP_RST_PANIC && esp_core_dump_image_check() == ESP_OK) {
		esp_core_dump_summary_t* dump = calloc(1, sizeof(*dump));
		if (dump && esp_core_dump_get_summary(dump) == ESP_OK && dump->exc_pc &&
			strncmp((const char*)dump->app_elf_sha256,
					esp_app_get_elf_sha256_str(),
					sizeof(dump->app_elf_sha256)) == 0) {
			panic_details(problem, dump->exc_task,
						  (unsigned)dump->ex_info.mcause,
						  (unsigned)dump->exc_pc);
		}
		free(dump);
	}
	return true;
}

const void* failure_crash_dump(size_t* size) {
	const esp_partition_t* partition = esp_partition_find_first(
		ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
	size_t address = 0;
	const void* dump = NULL;
	esp_partition_mmap_handle_t mapping = 0;
	if (partition == NULL ||
		esp_core_dump_image_get(&address, size) != ESP_OK ||
		esp_partition_mmap(partition, 0, *size, ESP_PARTITION_MMAP_DATA, &dump,
						   &mapping) != ESP_OK) {
		return NULL;
	}
	return dump;
}
