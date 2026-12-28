#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs-store.h"
#include "nvs.h"

typedef struct Opened {
	struct Opened* next;
	nvs_handle_t handle;
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
} Opened;

static Opened* opened;
static portMUX_TYPE opened_lock = portMUX_INITIALIZER_UNLOCKED;

esp_err_t __real_nvs_open(const char* namespace_name, nvs_open_mode_t mode,
						  nvs_handle_t* handle);
void __real_nvs_close(nvs_handle_t handle);
esp_err_t __real_nvs_set_blob(nvs_handle_t handle, const char* key,
							  const void* bytes, size_t length);
esp_err_t __real_nvs_get_blob(nvs_handle_t handle, const char* key, void* bytes,
							  size_t* length);
esp_err_t __real_nvs_erase_key(nvs_handle_t handle, const char* key);
esp_err_t __real_nvs_commit(nvs_handle_t handle);

static bool namespace_of(nvs_handle_t handle, char* namespace_name) {
	bool found = false;
	portENTER_CRITICAL(&opened_lock);
	for (const Opened* entry = opened; entry != NULL && !found;
		 entry = entry->next) {
		if (entry->handle == handle) {
			memcpy(namespace_name, entry->namespace_name,
				   sizeof(entry->namespace_name));
			found = true;
		}
	}
	portEXIT_CRITICAL(&opened_lock);
	return found;
}

esp_err_t __wrap_nvs_open(const char* namespace_name, nvs_open_mode_t mode,
						  nvs_handle_t* handle) {
	Opened* entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		return ESP_ERR_NO_MEM;
	}
	const esp_err_t result = __real_nvs_open(namespace_name, mode, handle);
	if (result != ESP_OK) {
		free(entry);
		return result;
	}
	entry->handle = *handle;
	memcpy(entry->namespace_name, namespace_name,
		   strnlen(namespace_name, sizeof(entry->namespace_name) - 1));
	portENTER_CRITICAL(&opened_lock);
	entry->next = opened;
	opened = entry;
	portEXIT_CRITICAL(&opened_lock);
	return ESP_OK;
}

void __wrap_nvs_close(nvs_handle_t handle) {
	Opened* closed = NULL;
	portENTER_CRITICAL(&opened_lock);
	for (Opened** link = &opened; *link != NULL; link = &(*link)->next) {
		if ((*link)->handle == handle) {
			closed = *link;
			*link = closed->next;
			break;
		}
	}
	portEXIT_CRITICAL(&opened_lock);
	free(closed);
	__real_nvs_close(handle);
}

esp_err_t __wrap_nvs_set_blob(nvs_handle_t handle, const char* key,
							  const void* bytes, size_t length) {
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
	return namespace_of(handle, namespace_name)
			   ? nvs_store_set(namespace_name, key, bytes, length)
			   : __real_nvs_set_blob(handle, key, bytes, length);
}

esp_err_t __wrap_nvs_get_blob(nvs_handle_t handle, const char* key, void* bytes,
							  size_t* length) {
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
	return namespace_of(handle, namespace_name)
			   ? nvs_store_get(namespace_name, key, bytes, length)
			   : __real_nvs_get_blob(handle, key, bytes, length);
}

esp_err_t __wrap_nvs_erase_key(nvs_handle_t handle, const char* key) {
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
	if (!namespace_of(handle, namespace_name)) {
		return __real_nvs_erase_key(handle, key);
	}
	size_t length = 0;
	const esp_err_t found = nvs_store_get(namespace_name, key, NULL, &length);
	return found == ESP_OK ? nvs_store_erase(namespace_name, key) : found;
}

esp_err_t __wrap_nvs_commit(nvs_handle_t handle) {
	char namespace_name[NVS_NS_NAME_MAX_SIZE];
	return namespace_of(handle, namespace_name) ? ESP_OK
												: __real_nvs_commit(handle);
}
