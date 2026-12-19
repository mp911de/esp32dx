#include <ff.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "storage.h"

enum {
	SECTOR = 512,
	SECTORS = 16384,
	RUN = 16,
	IMAGE_SECTORS = 256,
	READ = 18,
	WRITE_RUN = MMC_WRITE_BLOCK_MULTIPLE
};

FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image);
ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing);
off_t storage_device_seek(void* image, off_t offset, int whence);

void ff_diskio_register_sdmmc(BYTE drive, sdmmc_card_t* card);

static unsigned char memory[SECTORS * SECTOR];
static sdmmc_card_t* inserted;
static FATFS volume;
static unsigned faults;
static uint32_t fault_opcode;
static unsigned attempts;
static int absent;
static unsigned failed_checks;

static void check(bool valid, const char* claim) {
	(void)printf("%s %s\n", valid ? "ok  " : "FAIL", claim);
	failed_checks += !valid;
}

static void need(bool valid, const char* step) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL card: %s\n", step);
		exit(1);
	}
}

int gpio_get_level(int pin) {
	(void)pin;
	return absent;
}

esp_err_t gpio_set_level(int pin, uint32_t level) {
	(void)pin;
	(void)level;
	return ESP_OK;
}

esp_err_t gpio_config(const gpio_config_t* config) {
	(void)config;
	return ESP_OK;
}

esp_err_t sdmmc_host_do_transaction(int slot, sdmmc_command_t* command) {
	(void)slot;
	const bool hit = faults > 0 && command->opcode == fault_opcode;
	attempts += command->opcode == fault_opcode;
	faults -= hit;
	command->error = hit ? ESP_ERR_INVALID_CRC : ESP_OK;
	return ESP_OK;
}

static esp_err_t send(const sdmmc_card_t* card, uint32_t opcode) {
	sdmmc_command_t command = {.opcode = opcode};
	const esp_err_t result =
		card->host.do_transaction(card->host.slot, &command);
	return result != ESP_OK ? result : command.error;
}

esp_err_t sdmmc_read_sectors(sdmmc_card_t* card, void* data, size_t sector,
							 size_t count) {
	const esp_err_t result = send(card, READ);
	if (result != ESP_OK) {
		memset(data, 0xee, SECTOR);
		return result;
	}
	memcpy(data, memory + sector * SECTOR, count * SECTOR);
	return ESP_OK;
}

esp_err_t sdmmc_write_sectors(sdmmc_card_t* card, const void* data,
							  size_t sector, size_t count) {
	const bool several = count > 1;
	const esp_err_t result =
		send(card, several ? MMC_WRITE_BLOCK_MULTIPLE : MMC_WRITE_BLOCK_SINGLE);
	if (result == ESP_OK) {
		memcpy(memory + sector * SECTOR, data, count * SECTOR);
	}
	return several ? ESP_OK : result;
}

esp_err_t sdmmc_get_status(sdmmc_card_t* card) {
	(void)card;
	return ESP_OK;
}

esp_err_t sdmmc_can_discard(sdmmc_card_t* card) {
	(void)card;
	return ESP_FAIL;
}

esp_err_t sdmmc_can_trim(sdmmc_card_t* card) {
	(void)card;
	return ESP_FAIL;
}

esp_err_t sdmmc_erase_sectors(sdmmc_card_t* card, size_t sector, size_t count,
							  sdmmc_erase_arg_t arg) {
	(void)card;
	(void)sector;
	(void)count;
	(void)arg;
	return ESP_FAIL;
}

esp_err_t esp_vfs_fat_info(const char* path, uint64_t* total,
						   uint64_t* unused) {
	(void)path;
	*total = 0;
	*unused = 0;
	return ESP_OK;
}

esp_err_t esp_vfs_fat_sdmmc_mount(
	const char* path, const sdmmc_host_t* host, const sdmmc_slot_config_t* slot,
	const esp_vfs_fat_sdmmc_mount_config_t* settings, sdmmc_card_t** card) {
	(void)path;
	(void)slot;
	(void)settings;
	static unsigned char work[4096];
	const MKFS_PARM format = {.fmt = FM_FAT | FM_SFD, .au_size = 4096};
	inserted = calloc(1, sizeof(*inserted));
	need(inserted != NULL, "memory");
	inserted->host = *host;
	inserted->csd.capacity = SECTORS;
	inserted->csd.sector_size = SECTOR;
	ff_diskio_register_sdmmc(0, inserted);
	need(f_mkfs("0:", &format, work, sizeof(work)) == FR_OK, "format");
	need(f_mount(&volume, "0:", 1) == FR_OK, "mount");
	*card = inserted;
	return ESP_OK;
}

static void pattern(unsigned char* data, uint32_t sector, size_t count,
					unsigned salt) {
	for (size_t index = 0; index < count * SECTOR; index++) {
		data[index] =
			(unsigned char)(index * 7 + (sector + index / SECTOR) * 31 + salt);
	}
}

static void create(void) {
	static FIL file;
	UINT done = 0;
	static unsigned char data[RUN * SECTOR];
	need(f_open(&file, "0:/disk.img", FA_WRITE | FA_CREATE_NEW) == FR_OK,
		 "create the image");
	for (uint32_t sector = 0; sector < IMAGE_SECTORS; sector += RUN) {
		pattern(data, sector, RUN, 0);
		need(f_write(&file, data, sizeof(data), &done) == FR_OK &&
				 done == sizeof(data),
			 "fill the image");
	}
	need(f_close(&file) == FR_OK, "close the image");
}

static void fault(uint32_t opcode, unsigned times) {
	fault_opcode = opcode;
	faults = times;
	attempts = 0;
}

static ssize_t move(void* image, uint32_t sector, unsigned char* data,
					size_t count, bool writing) {
	if (storage_device_seek(image, (off_t)sector * SECTOR, SEEK_SET) < 0) {
		return -1;
	}
	return storage_device_transfer(image, data, count * SECTOR, writing);
}

static bool right(void* image, uint32_t sector, size_t count, unsigned salt) {
	static unsigned char wanted[RUN * SECTOR];
	static unsigned char data[RUN * SECTOR];
	pattern(wanted, sector, count, salt);
	memset(data, 0, sizeof(data));
	return move(image, sector, data, count, false) ==
			   (ssize_t)(count * SECTOR) &&
		   memcmp(data, wanted, count * SECTOR) == 0;
}

static bool counted(uint32_t retries, uint32_t saved, uint32_t failures) {
	const StorageErrors errors = storage_errors();
	(void)printf("     retries %u, saved reads %u, failures %u\n",
				 (unsigned)errors.retries, (unsigned)errors.saved_reads,
				 (unsigned)errors.failures);
	return errors.retries == retries && errors.saved_reads == saved &&
		   errors.failures == failures;
}

int main(void) {
	static unsigned char data[RUN * SECTOR];
	(void)storage_device_start();
	create();
	void* image = NULL;
	FILE* stream =
		storage_device_fopen("/sdcard/disk.img", "/disk.img", "r+b", &image);
	need(stream != NULL && image != NULL, "open the image");
	check(counted(0, 0, 0), "the counters start at zero");

	fault(READ, 1);
	check(right(image, 32, 14, 0), "one failed read still gives the data");
	check(counted(1, 1, 0), "it counts as one retry and one saved read");
	check(right(image, 46, 2, 0), "the next read works");

	fault(READ, 3);
	check(move(image, 64, data, 8, false) < 0,
		  "three failed reads are reported");
	check(attempts == 3, "the card was read three times");
	check(counted(3, 1, 1), "they count as two retries and one failure");
	check(storage_errors().last_code == ESP_ERR_INVALID_CRC,
		  "the last error has the code of the card");
	check(right(image, 64, 8, 0), "the open file reads again after a failure");

	fault(WRITE_RUN, 1);
	pattern(data, 80, RUN, 5);
	check(move(image, 80, data, RUN, true) == (ssize_t)sizeof(data) &&
			  right(image, 80, RUN, 5),
		  "one failed write is repeated and the data is on the card");
	check(counted(4, 1, 1), "a repeated write is no saved read");

	fault(WRITE_RUN, 3);
	pattern(data, 112, RUN, 9);
	check(move(image, 112, data, RUN, true) < 0,
		  "three failed writes are reported");
	check(right(image, 112, RUN, 0), "the sectors keep their old data");
	check(counted(6, 1, 2), "a failed write counts as a failure");

	fault(READ, 3);
	absent = 1;
	check(move(image, 160, data, 8, false) < 0 && attempts == 1,
		  "a removed card is not read again");
	check(counted(6, 1, 2), "a removed card is no card error");
	absent = 0;
	faults = 0;
	check(right(image, 160, 8, 0), "the file reads again with the card");
	check(fclose(stream) == 0, "the file closes");
	return failed_checks != 0;
}
