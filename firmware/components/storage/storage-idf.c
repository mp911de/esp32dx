#include <ff.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "diskio_sdmmc.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "storage.h"

enum {
	SD_POWER = 45,
	SD_DETECT = 3,
	SD_CLOCK = 43,
	SD_COMMAND = 44,
	SD_DATA0 = 39,
	SD_DATA1 = 40,
	SD_DATA2 = 41,
	SD_DATA3 = 42,
	SD_SLOT = 0,
	SD_WIDTH = 4,
	SD_FREQUENCY_KHZ = 20000,
	SD_POWER_SETTLE_MS = 100,
	SD_OPEN_FILES = 24,
	SD_LDO = 4,
};

static bool mounted;
static BYTE drive;

bool storage_device_present(void);
bool storage_device_inserted(void);
bool storage_device_path(const char* relative);
void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes);

bool storage_device_present(void) {
	return !mounted || gpio_get_level(SD_DETECT) == 0;
}

bool storage_device_inserted(void) { return gpio_get_level(SD_DETECT) == 0; }

static bool listed_name(char* path, char* part, FILINFO* info) {
	FF_DIR directory;
	part[-1] = '\0';
	const FRESULT result = f_opendir(&directory, path);
	part[-1] = '/';
	if (result != FR_OK) {
		return false;
	}
	bool found = false;
	while (f_readdir(&directory, info) == FR_OK && info->fname[0] != '\0') {
		if (strcasecmp(part, info->fname) == 0) {
			found = true;
			break;
		}
	}
	return f_closedir(&directory) == FR_OK && found;
}

bool storage_device_path(const char* relative) {
	FILINFO* info = malloc(sizeof(*info));
	char* path = malloc(strlen(relative) + 3);
	if (info == NULL || path == NULL) {
		free(info);
		free(path);
		return false;
	}
	path[0] = (char)('0' + drive);
	path[1] = ':';
	memcpy(path + 2, relative, strlen(relative) + 1);
	bool valid = true;
	for (char* part = path + 2; valid && *part != '\0';) {
		if (*part == '/') {
			part++;
			continue;
		}
		char* end = part + strcspn(part, "/");
		const char saved = *end;
		*end = '\0';
		const FRESULT result = f_stat(path, info);
		valid = result == FR_NO_FILE || result == FR_NO_PATH ||
				(result == FR_OK && strcasecmp(part, info->fname) == 0);
		if (valid && result == FR_OK) {
			bool ambiguous = strcasecmp(part, info->altname) == 0;
			for (const char* p = part; *p && !ambiguous; p++) {
				ambiguous = (unsigned char)*p > 127;
			}
			valid = !ambiguous || listed_name(path, part, info);
		}
		*end = saved;
		part = end;
	}
	free(info);
	free(path);
	return valid;
}

void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes) {
	(void)esp_vfs_fat_info(storage_root(), total_bytes, free_bytes);
}

esp_err_t storage_device_start(void) {
	const char* const mount = "/sdcard";
	(void)storage_init(mount);
	storage_unavailable("Storage is starting.");
	const gpio_config_t power = {.pin_bit_mask = 1ULL << SD_POWER,
								 .mode = GPIO_MODE_OUTPUT};
	esp_err_t result = gpio_set_level(SD_POWER, 0);
	if (result == ESP_OK) {
		result = gpio_config(&power);
	}
	const gpio_config_t detect = {.pin_bit_mask = 1ULL << SD_DETECT,
								  .mode = GPIO_MODE_INPUT};
	if (result == ESP_OK) {
		result = gpio_config(&detect);
	}
	if (result != ESP_OK) {
		storage_unavailable("The SD card pins could not be configured.");
		return result;
	}
	sdmmc_host_t host = SDMMC_HOST_DEFAULT();
	host.slot = SD_SLOT;
	host.max_freq_khz = SD_FREQUENCY_KHZ;
	const sd_pwr_ctrl_ldo_config_t ldo = {.ldo_chan_id = SD_LDO};
	result = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &host.pwr_ctrl_handle);
	if (result == ESP_OK) {
		result = sd_pwr_ctrl_set_io_voltage(host.pwr_ctrl_handle, 3300);
	}
	if (result != ESP_OK) {
		if (host.pwr_ctrl_handle != NULL) {
			(void)sd_pwr_ctrl_del_on_chip_ldo(host.pwr_ctrl_handle);
		}
		storage_unavailable("The SD card power supply could not be started.");
		return result;
	}
	vTaskDelay(pdMS_TO_TICKS(SD_POWER_SETTLE_MS));
	if (gpio_get_level(SD_DETECT) != 0) {
		(void)sd_pwr_ctrl_del_on_chip_ldo(host.pwr_ctrl_handle);
		storage_unavailable(
			"No SD card is inserted. Insert a FAT SD card and reboot.");
		return ESP_ERR_NOT_FOUND;
	}
	sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
	slot.width = SD_WIDTH;
	slot.clk = SD_CLOCK;
	slot.cmd = SD_COMMAND;
	slot.d0 = SD_DATA0;
	slot.d1 = SD_DATA1;
	slot.d2 = SD_DATA2;
	slot.d3 = SD_DATA3;
	slot.gpio_cd = SD_DETECT;
	const esp_vfs_fat_sdmmc_mount_config_t volume = {
		.format_if_mount_failed = false,
		.max_files = SD_OPEN_FILES,
		.allocation_unit_size = STORAGE_IO_CHUNK,
	};
	sdmmc_card_t* card = NULL;
	result = esp_vfs_fat_sdmmc_mount(mount, &host, &slot, &volume, &card);
	if (result != ESP_OK) {
		(void)sd_pwr_ctrl_del_on_chip_ldo(host.pwr_ctrl_handle);
		storage_unavailable(
			result == ESP_FAIL
				? "The SD card has no usable FAT volume. Format it on a "
				  "computer and reboot."
				: "The SD card could not be read. Check the card and reboot.");
		return result;
	}
	drive = ff_diskio_get_pdrv_card(card);
	mounted = true;
	result = storage_init(mount);
	ESP_LOGI("storage", "%s Slot %d, %d-bit, %d kHz, root %s.",
			 storage_status(), SD_SLOT, SD_WIDTH, SD_FREQUENCY_KHZ, mount);
	return result;
}
