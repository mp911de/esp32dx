#pragma once

#include <stdbool.h>

#define CONFIG_IDF_TARGET_ESP32P4 1
#define CONFIG_FATFS_VOLUME_COUNT 2
#define CONFIG_FATFS_LFN_HEAP 1
#define CONFIG_FATFS_MAX_LFN 255
#define CONFIG_FATFS_CODEPAGE 437
#define CONFIG_FATFS_API_ENCODING_UTF_8 1
#define CONFIG_FATFS_FS_LOCK 24
#define CONFIG_FATFS_TIMEOUT_MS 10000
#define CONFIG_FATFS_PER_FILE_CACHE 1
#define CONFIG_FATFS_USE_FASTSEEK 1
#define CONFIG_FATFS_USE_DYN_BUFFERS 1
#define CONFIG_WL_SECTOR_SIZE 4096
#define ESP_LOGE(...)
#define ESP_LOGI(...)
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define vTaskDelay(ticks)

#include "driver/sdmmc_host.h"

typedef struct sdspi_device_config sdspi_device_config_t;

#undef SDMMC_HOST_DEFAULT
#define SDMMC_HOST_DEFAULT() \
	((sdmmc_host_t){.do_transaction = sdmmc_host_do_transaction})
