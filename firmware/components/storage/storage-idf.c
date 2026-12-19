#include <errno.h>
#include <ff.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_protocol_defs.h"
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
	SD_FREQUENCY_KHZ = SDMMC_FREQ_HIGHSPEED,
	SD_POWER_SETTLE_MS = 100,
	SD_OPEN_FILES = 24,
	SD_LDO = 4,
	FILE_DIRTY = 0x80,
};

static bool mounted;
static BYTE drive;
static sdmmc_card_t* card;
static esp_err_t blocks_error;

bool storage_device_present(void);
bool storage_device_inserted(void);
bool storage_device_path(const char* relative);
void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes);
FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image);
ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing);
off_t storage_device_seek(void* image, off_t offset, int whence);

uint32_t storage_device_offset(void* image);

typedef struct {
	FIL file;
	DWORD* map;
	FSIZE_t position;
} Image;

typedef struct {
	void* data;
	uint32_t sector;
	UINT count;
} Blocks;

uint32_t storage_device_offset(void* image) {
	const Image* source = image;
	return (uint32_t)source->position;
}

bool storage_device_present(void) {
	return !mounted || storage_device_inserted();
}

bool storage_device_inserted(void) { return gpio_get_level(SD_DETECT) == 0; }

static esp_err_t transaction(int slot, sdmmc_command_t* command) {
	const esp_err_t result = sdmmc_host_do_transaction(slot, command);
	const esp_err_t error = result != ESP_OK ? result : command->error;
	if (error != ESP_OK && command->opcode == MMC_WRITE_BLOCK_MULTIPLE) {
		blocks_error = error;
	}
	return result;
}

static int read_blocks(void* context) {
	const Blocks* blocks = context;
	return sdmmc_read_sectors(card, blocks->data, blocks->sector,
							  blocks->count);
}

static int write_blocks(void* context) {
	const Blocks* blocks = context;
	blocks_error = ESP_OK;
	const esp_err_t result =
		sdmmc_write_sectors(card, blocks->data, blocks->sector, blocks->count);
	return result != ESP_OK ? result : blocks_error;
}

static DSTATUS card_status(BYTE volume) {
	(void)volume;
	return 0;
}

static DRESULT card_read(BYTE volume, BYTE* data, uint32_t sector, UINT count) {
	(void)volume;
	Blocks blocks = {data, sector, count};
	return storage_card_transfer(read_blocks, &blocks, sector, false) == ESP_OK
			   ? RES_OK
			   : RES_ERROR;
}

static DRESULT card_write(BYTE volume, const BYTE* data, uint32_t sector,
						  UINT count) {
	(void)volume;
	Blocks blocks = {(BYTE*)data, sector, count};
	return storage_card_transfer(write_blocks, &blocks, sector, true) == ESP_OK
			   ? RES_OK
			   : RES_ERROR;
}

static DRESULT card_control(BYTE volume, BYTE command, void* value) {
	(void)volume;
	switch (command) {
		case CTRL_SYNC:
			return RES_OK;
		case GET_SECTOR_COUNT:
			*(LBA_t*)value = (LBA_t)card->csd.capacity;
			return RES_OK;
		case GET_SECTOR_SIZE:
			*(WORD*)value = (WORD)card->csd.sector_size;
			return RES_OK;
		default:
			return RES_PARERR;
	}
}

static void image_failed(Image* image) {
	image->file.err = 0;
	if ((image->file.flag & FILE_DIRTY) == 0) {
		image->file.sect = 0;
	}
	errno = EIO;
}

static int image_read(void* cookie, char* data, int size) {
	Image* image = cookie;
	UINT done = 0;
	FRESULT result = f_lseek(&image->file, image->position);
	if (result == FR_OK) {
		result = f_read(&image->file, data, (UINT)size, &done);
	}
	if (result != FR_OK) {
		image_failed(image);
		return -1;
	}
	image->position += done;
	return (int)done;
}

static int image_write(void* cookie, const char* data, int size) {
	Image* image = cookie;
	UINT done = 0;
	FRESULT result = f_lseek(&image->file, image->position);
	if (result == FR_OK) {
		result = f_write(&image->file, data, (UINT)size, &done);
	}
	if (result != FR_OK) {
		image_failed(image);
		return -1;
	}
	image->position += done;
	return (int)done;
}

static fpos_t image_seek(void* cookie, fpos_t offset, int whence) {
	Image* image = cookie;
	const int64_t base = whence == SEEK_CUR   ? (int64_t)image->position
						 : whence == SEEK_END ? (int64_t)f_size(&image->file)
											  : 0;
	const int64_t target = base + offset;
	if (target < 0 || target > (int64_t)f_size(&image->file)) {
		errno = EINVAL;
		return -1;
	}
	image->position = (FSIZE_t)target;
	return (fpos_t)target;
}

static int image_close(void* cookie) {
	Image* image = cookie;
	const FRESULT result = f_close(&image->file);
	if (result != FR_OK) {
		image->file.flag = 0;
		(void)f_close(&image->file);
	}
	free(image->map);
	free(image);
	if (result != FR_OK) {
		errno = EIO;
		return -1;
	}
	return 0;
}

static int image_errno(FRESULT result) {
	switch (result) {
		case FR_NO_FILE:
		case FR_NO_PATH:
			return ENOENT;
		case FR_LOCKED:
			return EBUSY;
		case FR_DENIED:
		case FR_WRITE_PROTECTED:
			return EACCES;
		case FR_TOO_MANY_OPEN_FILES:
			return ENFILE;
		default:
			return EIO;
	}
}

static FRESULT image_map(Image* image) {
	DWORD entries = 16;
	for (;;) {
		DWORD* map = realloc(image->map, entries * sizeof(*map));
		if (map == NULL) {
			return FR_NOT_ENOUGH_CORE;
		}
		image->map = map;
		map[0] = entries;
		image->file.cltbl = map;
		const FRESULT result = f_lseek(&image->file, CREATE_LINKMAP);
		if (result != FR_NOT_ENOUGH_CORE || map[0] <= entries) {
			return result;
		}
		entries = map[0];
	}
}

ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing) {
	return writing ? image_write(image, data, (int)size)
				   : image_read(image, data, (int)size);
}

off_t storage_device_seek(void* image, off_t offset, int whence) {
	return (off_t)image_seek(image, (fpos_t)offset, whence);
}

FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image_out) {
	*image_out = NULL;
	if (mode[0] != 'r') {
		return fopen(path, mode);
	}
	const bool writable = strchr(mode, '+') != NULL;
	Image* image = calloc(1, sizeof(*image));
	char* name = malloc(strlen(relative) + 3);
	if (image == NULL || name == NULL) {
		free(image);
		free(name);
		errno = ENOMEM;
		return NULL;
	}
	name[0] = (char)('0' + drive);
	name[1] = ':';
	memcpy(name + 2, relative, strlen(relative) + 1);
	FRESULT result =
		f_open(&image->file, name, FA_READ | (writable ? FA_WRITE : 0));
	free(name);
	if (result == FR_OK) {
		result = image_map(image);
		if (result != FR_OK) {
			(void)f_close(&image->file);
		}
	}
	if (result != FR_OK) {
		free(image->map);
		free(image);
		errno = image_errno(result);
		return NULL;
	}
	FILE* stream = funopen(image, image_read, writable ? image_write : NULL,
						   image_seek, image_close);
	if (stream == NULL) {
		(void)image_close(image);
		return NULL;
	}
	*image_out = image;
	return stream;
}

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
	host.do_transaction = transaction;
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
	if (!storage_device_inserted()) {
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
	const ff_diskio_impl_t disk = {.init = card_status,
								   .status = card_status,
								   .read = card_read,
								   .write = card_write,
								   .ioctl = card_control};
	ff_diskio_register(drive, &disk);
	mounted = true;
	result = storage_init(mount);
	ESP_LOGI("storage", "Slot %d, %d-bit, %d kHz, %s", SD_SLOT, SD_WIDTH,
			 card->real_freq_khz, mount);
	return result;
}
