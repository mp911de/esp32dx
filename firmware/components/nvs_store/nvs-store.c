#include "nvs-store.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs-seed.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "priority.h"
#include "task-stacks.h"

#ifndef NVS_DEBOUNCE_MS
#define NVS_DEBOUNCE_MS 10000
#endif

typedef struct Pending {
	struct Pending* next;
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
	char key[NVS_KEY_NAME_MAX_SIZE];
	size_t length;
	bool erased;
	uint8_t bytes[];
} Pending;

static const char* const TAG = "nvs";

static Pending* pending;
static StaticSemaphore_t lock_memory;
static StaticSemaphore_t flushing_memory;
static StaticSemaphore_t flushed_memory;
static SemaphoreHandle_t lock;
static SemaphoreHandle_t flushing;
static SemaphoreHandle_t flushed;
static TaskHandle_t worker;
static TickType_t due;
static TickType_t write_through_until;
static bool write_through;
static bool flush_requested;

static Pending** find(const char* namespace_name, const char* key) {
	Pending** link = &pending;
	while (*link != NULL &&
		   (strcmp((*link)->namespace_name, namespace_name) != 0 ||
			strcmp((*link)->key, key) != 0)) {
		link = &(*link)->next;
	}
	return link;
}

static bool unchanged(nvs_handle_t reader, const char* key, const void* bytes,
					  size_t length, bool erased) {
	if (reader == 0) {
		return erased;
	}
	if (erased) {
		return nvs_find_key(reader, key, NULL) == ESP_ERR_NVS_NOT_FOUND;
	}
	size_t stored = 0;
	if (nvs_get_blob(reader, key, NULL, &stored) != ESP_OK ||
		stored != length) {
		return false;
	}
	uint8_t* copy = malloc(length);
	if (copy == NULL) {
		return false;
	}
	const bool equal = nvs_get_blob(reader, key, copy, &stored) == ESP_OK &&
					   memcmp(copy, bytes, length) == 0;
	memset(copy, 0, length);
	free(copy);
	return equal;
}

static esp_err_t write_entry(nvs_handle_t reader, nvs_handle_t* writer,
							 const char* namespace_name, const char* key,
							 const void* bytes, size_t length, bool erased) {
	if (unchanged(reader, key, bytes, length, erased)) {
		return ESP_OK;
	}
	if (*writer == 0) {
		const esp_err_t opened = nvs_open_from_partition(
			NVS_DEFAULT_PART_NAME, namespace_name, NVS_READWRITE, writer);
		if (opened != ESP_OK) {
			return opened;
		}
	}
	if (!erased) {
		return nvs_set_blob(*writer, key, bytes, length);
	}
	const esp_err_t result = nvs_erase_key(*writer, key);
	return result == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : result;
}

static esp_err_t commit(nvs_handle_t reader, nvs_handle_t writer,
						esp_err_t result) {
	if (writer != 0) {
		if (result == ESP_OK) {
			result = nvs_commit(writer);
		}
		nvs_close(writer);
	}
	if (reader != 0) {
		nvs_close(reader);
	}
	return result;
}

static void write_all(void) {
	while (pending != NULL) {
		char namespace_name[NVS_NS_NAME_MAX_SIZE];
		(void)snprintf(namespace_name, sizeof(namespace_name), "%s",
					   pending->namespace_name);
		nvs_handle_t reader = 0;
		nvs_handle_t writer = 0;
		(void)nvs_open_from_partition(NVS_DEFAULT_PART_NAME, namespace_name,
									  NVS_READONLY, &reader);
		esp_err_t result = ESP_OK;
		Pending** link = &pending;
		while (*link != NULL) {
			Pending* entry = *link;
			if (strcmp(entry->namespace_name, namespace_name) != 0) {
				link = &entry->next;
				continue;
			}
			if (result == ESP_OK) {
				result =
					write_entry(reader, &writer, namespace_name, entry->key,
								entry->bytes, entry->length, entry->erased);
			}
			*link = entry->next;
			memset(entry->bytes, 0, entry->length);
			free(entry);
		}
		result = commit(reader, writer, result);
		if (result != ESP_OK) {
			ESP_LOGW(TAG, "%s was not saved: %s", namespace_name,
					 esp_err_to_name(result));
		}
	}
}

static esp_err_t write_now(const char* namespace_name, const char* key,
						   const void* bytes, size_t length, bool erased) {
	write_all();
	nvs_handle_t reader = 0;
	nvs_handle_t writer = 0;
	(void)nvs_open_from_partition(NVS_DEFAULT_PART_NAME, namespace_name,
								  NVS_READONLY, &reader);
	return commit(reader, writer,
				  write_entry(reader, &writer, namespace_name, key, bytes,
							  length, erased));
}

static void write_when_due(void* unused) {
	(void)unused;
	TickType_t wait = portMAX_DELAY;
	for (;;) {
		(void)ulTaskNotifyTake(pdTRUE, wait);
		xSemaphoreTake(lock, portMAX_DELAY);
		const bool all = flush_requested;
		flush_requested = false;
		const int32_t left = (int32_t)(due - xTaskGetTickCount());
		if (all || (pending != NULL && left <= 0)) {
			write_all();
		}
		wait = pending != NULL ? (TickType_t)left : portMAX_DELAY;
		xSemaphoreGive(lock);
		if (all) {
			xSemaphoreGive(flushed);
		}
	}
}

static esp_err_t queue(const char* namespace_name, const char* key,
					   const void* bytes, size_t length, bool erased) {
	if (worker == NULL) {
		return ESP_ERR_INVALID_STATE;
	}
	if (strlen(namespace_name) >= NVS_NS_NAME_MAX_SIZE ||
		strlen(key) >= NVS_KEY_NAME_MAX_SIZE) {
		return ESP_ERR_NVS_KEY_TOO_LONG;
	}
	esp_err_t result = ESP_OK;
	xSemaphoreTake(lock, portMAX_DELAY);
	const TickType_t now = xTaskGetTickCount();
	write_through = write_through && (int32_t)(write_through_until - now) > 0;
	Pending** link = find(namespace_name, key);
	Pending* entry = write_through ? NULL : malloc(sizeof(*entry) + length);
	if (entry != NULL) {
		Pending* old = *link;
		entry->next = old != NULL ? old->next : NULL;
		(void)snprintf(entry->namespace_name, sizeof(entry->namespace_name),
					   "%s", namespace_name);
		(void)snprintf(entry->key, sizeof(entry->key), "%s", key);
		entry->length = length;
		entry->erased = erased;
		if (length > 0) {
			memcpy(entry->bytes, bytes, length);
		}
		*link = entry;
		if (old != NULL) {
			memset(old->bytes, 0, old->length);
			free(old);
		}
		due = now + pdMS_TO_TICKS(NVS_DEBOUNCE_MS);
	} else {
		Pending* old = *link;
		if (old != NULL) {
			*link = old->next;
			memset(old->bytes, 0, old->length);
			free(old);
		}
		if (!write_through) {
			ESP_LOGW(TAG, "No memory to delay %s/%s, writing at once",
					 namespace_name, key);
		}
		write_through = true;
		write_through_until = now + pdMS_TO_TICKS(NVS_DEBOUNCE_MS);
		result = write_now(namespace_name, key, bytes, length, erased);
	}
	xSemaphoreGive(lock);
	xTaskNotifyGive(worker);
	return result;
}

esp_err_t nvs_store_start(void) {
	if (worker != NULL) {
		return ESP_OK;
	}
	esp_err_t result = nvs_seed_register();
	if (result == ESP_OK) {
		result = nvs_flash_init();
	}
	if (result != ESP_OK) {
		return result;
	}
	lock = xSemaphoreCreateMutexStatic(&lock_memory);
	flushing = xSemaphoreCreateMutexStatic(&flushing_memory);
	flushed = xSemaphoreCreateBinaryStatic(&flushed_memory);
	if (xTaskCreatePinnedToCore(write_when_due, "nvs", STACK_NVS, NULL,
								PRIORITY_NVS, &worker,
								CORE_DEVICES) != pdPASS) {
		worker = NULL;
		return ESP_ERR_NO_MEM;
	}
	return esp_register_shutdown_handler(nvs_store_flush);
}

esp_err_t nvs_store_set(const char* namespace_name, const char* key,
						const void* bytes, size_t length) {
	return queue(namespace_name, key, bytes, length, false);
}

esp_err_t nvs_store_erase(const char* namespace_name, const char* key) {
	return queue(namespace_name, key, NULL, 0, true);
}

esp_err_t nvs_store_get(const char* namespace_name, const char* key,
						void* bytes, size_t* length) {
	if (worker == NULL) {
		return ESP_ERR_INVALID_STATE;
	}
	esp_err_t result = ESP_OK;
	xSemaphoreTake(lock, portMAX_DELAY);
	const Pending* entry = *find(namespace_name, key);
	if (entry != NULL && entry->erased) {
		result = ESP_ERR_NVS_NOT_FOUND;
	} else if (entry != NULL && bytes != NULL && entry->length > *length) {
		result = ESP_ERR_NVS_INVALID_LENGTH;
	} else if (entry != NULL) {
		if (bytes != NULL) {
			memcpy(bytes, entry->bytes, entry->length);
		}
		*length = entry->length;
	} else {
		nvs_handle_t handle = 0;
		result = nvs_open_from_partition(NVS_DEFAULT_PART_NAME, namespace_name,
										 NVS_READONLY, &handle);
		if (result == ESP_OK) {
			result = nvs_get_blob(handle, key, bytes, length);
			nvs_close(handle);
		}
	}
	xSemaphoreGive(lock);
	return result;
}

void nvs_store_flush(void) {
	if (worker == NULL) {
		return;
	}
	xSemaphoreTake(flushing, portMAX_DELAY);
	xSemaphoreTake(lock, portMAX_DELAY);
	flush_requested = true;
	xSemaphoreGive(lock);
	xTaskNotifyGive(worker);
	xSemaphoreTake(flushed, portMAX_DELAY);
	xSemaphoreGive(flushing);
}
