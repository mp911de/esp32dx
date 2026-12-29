#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"
#include "psram.h"
#include "storage.h"

enum { TASKS = 48, CORES = 2, NAME = configMAX_TASK_NAME_LEN * 6 };

#if configGENERATE_RUN_TIME_STATS && configUSE_TRACE_FACILITY
typedef struct {
	UBaseType_t number;
	configRUN_TIME_COUNTER_TYPE counter;
} Sample;

static const char* const STATES[] = {"RUNNING",   "READY",   "BLOCKED",
									 "SUSPENDED", "DELETED", "INVALID"};

EXT_RAM_BSS_ATTR static TaskStatus_t tasks[TASKS];
EXT_RAM_BSS_ATTR static Sample samples[TASKS];
EXT_RAM_BSS_ATTR static unsigned shares[TASKS];
static UBaseType_t task_count;
static size_t sample_count;
static configRUN_TIME_COUNTER_TYPE sampled;

static int core_of(const TaskStatus_t* task) {
#if configTASKLIST_INCLUDE_COREID
	return task->xCoreID >= 0 && task->xCoreID < CORES ? (int)task->xCoreID
													   : -1;
#else
	(void)task;
	return 0;
#endif
}

static void sample_tasks(unsigned load[CORES]) {
	configRUN_TIME_COUNTER_TYPE total = 0;
	task_count = uxTaskGetSystemState(tasks, TASKS, &total);
	const configRUN_TIME_COUNTER_TYPE elapsed = total - sampled;
	sampled = total;
	for (int core = 0; core < CORES; core++) {
		load[core] = 0;
	}
	for (UBaseType_t index = 0; index < task_count; index++) {
		const TaskStatus_t* task = &tasks[index];
		configRUN_TIME_COUNTER_TYPE before = task->ulRunTimeCounter;
		for (size_t seen = 0; seen < sample_count; seen++) {
			if (samples[seen].number == task->xTaskNumber) {
				before = samples[seen].counter;
			}
		}
		const unsigned share =
			elapsed != 0
				? (unsigned)((task->ulRunTimeCounter - before) * 100 / elapsed)
				: 0;
		shares[index] = share > 100 ? 100 : share;
		const int core = core_of(task);
		if (core >= 0 && strncmp(task->pcTaskName, "IDLE", 4) == 0) {
			load[core] = 100 - shares[index];
		}
	}
	for (UBaseType_t index = 0; index < task_count; index++) {
		samples[index] =
			(Sample){tasks[index].xTaskNumber, tasks[index].ulRunTimeCounter};
	}
	sample_count = task_count;
}

static size_t append_tasks(char* json, size_t capacity, size_t used) {
	used = service_json_append(
		json, capacity, used,
		"{\"title\":\"Tasks\",\"cols\":[\"Task\",\"Core:n\",\"CPU:%%\","
		"\"Stack min:n\",\"Prio:n\",\"State\"],\"rows\":[");
	for (UBaseType_t index = 0; index < task_count; index++) {
		const TaskStatus_t* task = &tasks[index];
		char name[NAME];
		char core[12] = "";
		service_json_escape(name, sizeof(name), task->pcTaskName);
		if (core_of(task) >= 0) {
			(void)snprintf(core, sizeof(core), "%d", core_of(task));
		}
		used = service_json_append(
			json, capacity, used, "%s[\"%s\",\"%s\",%u,%u,%u,\"%s\"]",
			index > 0 ? "," : "", name, core, shares[index],
			(unsigned)task->usStackHighWaterMark,
			(unsigned)task->uxCurrentPriority,
			STATES[task->eCurrentState <= eInvalid ? task->eCurrentState
												   : eInvalid]);
	}
	return service_json_append(json, capacity, used, "]}");
}
#endif

static unsigned used_percent(size_t total, size_t unused) {
	return total != 0 ? (unsigned)((total - unused) * 100 / total) : 0;
}

size_t service_system_panel(char* json, size_t capacity) {
	const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
	const size_t internal_total = heap_caps_get_total_size(internal);
	const size_t internal_free = heap_caps_get_free_size(internal);
	const size_t external_total = psram_total();
	const size_t external_free = psram_free();
	const size_t in_use =
		internal_total - internal_free +
		(external_total > external_free ? external_total - external_free : 0);
	size_t used = service_json_append(json, capacity, 0, "{\"meters\":[");
#if configGENERATE_RUN_TIME_STATS && configUSE_TRACE_FACILITY
	unsigned load[CORES];
	sample_tasks(load);
	used = service_json_append(
		json, capacity, used,
		"{\"title\":\"CPU\",\"value\":%u,\"text\":\"%u %%\",\"series\":["
		"[\"CPU0\",%u]%s",
		(load[0] + load[1]) / portNUM_PROCESSORS,
		(load[0] + load[1]) / portNUM_PROCESSORS, load[0],
		portNUM_PROCESSORS > 1 ? "," : "");
	if (portNUM_PROCESSORS > 1) {
		used =
			service_json_append(json, capacity, used, "[\"CPU1\",%u]", load[1]);
	}
	used = service_json_append(json, capacity, used, "]},");
#endif
	used = service_json_append(
		json, capacity, used,
		"{\"title\":\"Memory\",\"value\":%u,\"text\":\"%zu KB\",\"series\":["
		"[\"PSRAM\",%u],[\"Internal\",%u]]}],",
		used_percent(internal_total + external_total,
					 internal_total + external_total - in_use),
		in_use / 1024, used_percent(external_total, external_free),
		used_percent(internal_total, internal_free));
	char reset[24];
	size_t length = 0;
	for (const char* in = service_reset_reason();
		 *in != '\0' && length < sizeof(reset) - 1; in++) {
		reset[length++] = *in == ' ' ? '_' : (char)toupper((unsigned char)*in);
	}
	reset[length] = '\0';
	const StorageErrors errors = storage_errors();
	used = service_json_append(
		json, capacity, used,
		"\"facts\":[{\"title\":\"Memory (KB)\",\"rows\":["
		"[\"PSRAM total\",\"%zu\"],[\"PSRAM free\",\"%zu\"],"
		"[\"PSRAM largest block\",\"%zu\"],[\"Internal total\",\"%zu\"],"
		"[\"Internal free\",\"%zu\"],[\"Internal min free\",\"%zu\"]]},"
		"{\"title\":\"SD card errors\",\"rows\":[[\"Retries\",\"%lu\"],"
		"[\"Saved reads\",\"%lu\"],[\"Failures\",\"%lu\"]]},"
		"{\"title\":\"Device\",\"rows\":[[\"Reset\",\"%s\"],"
		"[\"Tasks\",\"%u\"],[\"Version\",\"%s\"],"
		"[\"Variant\",\"%s\"]]}],\"tables\":[",
		external_total / 1024, external_free / 1024, psram_largest() / 1024,
		internal_total / 1024, internal_free / 1024,
		heap_caps_get_minimum_free_size(internal) / 1024,
		(unsigned long)errors.retries, (unsigned long)errors.saved_reads,
		(unsigned long)errors.failures, reset,
		(unsigned)uxTaskGetNumberOfTasks(), service_config->version,
		service_config->variant);
	const size_t usb =
		service_config->usb_table != NULL && used < capacity
			? service_config->usb_table(json + used, capacity - used)
			: 0;
	used += usb;
#if configGENERATE_RUN_TIME_STATS && configUSE_TRACE_FACILITY
	used = service_json_append(json, capacity, used, "%s", usb != 0 ? "," : "");
	used = append_tasks(json, capacity, used);
#endif
	used = service_json_append(json, capacity, used, "]}");
	return used < capacity ? used : 0;
}
