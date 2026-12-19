#include <ff.h>
#include <string.h>

#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "sd_protocol_defs.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "storage.h"

enum { SECTOR = 512, SECTORS = 16384, RUN = 16, BYTES = RUN * SECTOR };

FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image);
ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing);
off_t storage_device_seek(void* image, off_t offset, int whence);

static unsigned char memory[SECTORS * SECTOR];
static unsigned char data[BYTES];
static FIL file;
static void* image;
static uint32_t fault;
static unsigned faults;
static unsigned attempts;
static bool absent;
static bool failed;

static void check(bool valid, const char* claim) {
	(void)printf("%s %s\n", valid ? "ok  " : "FAIL", claim);
	failed |= !valid;
}

static void need(bool valid, const char* step) {
	if (!valid) {
		check(false, step);
		exit(1);
	}
}

int gpio_get_level(gpio_num_t pin) { return absent; }
esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) { return ESP_OK; }
esp_err_t gpio_config(const gpio_config_t* config) { return ESP_OK; }
esp_err_t sd_pwr_ctrl_new_on_chip_ldo(const sd_pwr_ctrl_ldo_config_t* config,
									  sd_pwr_ctrl_handle_t* control) {
	return ESP_OK;
}
esp_err_t sd_pwr_ctrl_del_on_chip_ldo(sd_pwr_ctrl_handle_t control) {
	return ESP_OK;
}
esp_err_t sd_pwr_ctrl_set_io_voltage(sd_pwr_ctrl_handle_t control, int mv) {
	return ESP_OK;
}
esp_err_t esp_vfs_fat_info(const char* path, uint64_t* total,
						   uint64_t* unused) {
	return ESP_FAIL;
}
esp_err_t sdmmc_get_status(sdmmc_card_t* card) { return ESP_OK; }
esp_err_t sdmmc_can_discard(sdmmc_card_t* card) { return ESP_FAIL; }
esp_err_t sdmmc_can_trim(sdmmc_card_t* card) { return ESP_FAIL; }
esp_err_t sdmmc_erase_sectors(sdmmc_card_t* card, size_t sector, size_t count,
							  sdmmc_erase_arg_t kind) {
	return ESP_FAIL;
}

esp_err_t sdmmc_host_do_transaction(int slot, sdmmc_command_t* command) {
	const bool hit = command->opcode == fault && faults > 0;
	attempts += command->opcode == fault;
	faults -= hit;
	command->error = hit ? ESP_ERR_INVALID_CRC : ESP_OK;
	return ESP_OK;
}

static esp_err_t send(const sdmmc_card_t* card, uint32_t opcode) {
	sdmmc_command_t command = {.opcode = opcode};
	(void)card->host.do_transaction(card->host.slot, &command);
	return command.error;
}

esp_err_t sdmmc_read_sectors(sdmmc_card_t* card, void* to, size_t sector,
							 size_t count) {
	const esp_err_t result = send(card, MMC_READ_BLOCK_MULTIPLE);
	if (result == ESP_OK) {
		memcpy(to, memory + sector * SECTOR, count * SECTOR);
	}
	return result;
}

esp_err_t sdmmc_write_sectors(sdmmc_card_t* card, const void* from,
							  size_t sector, size_t count) {
	if (send(card, MMC_WRITE_BLOCK_MULTIPLE) == ESP_OK) {
		memcpy(memory + sector * SECTOR, from, count * SECTOR);
	}
	return ESP_OK;
}

esp_err_t esp_vfs_fat_sdmmc_mount(const char* path, const sdmmc_host_t* host,
								  const void* slot,
								  const esp_vfs_fat_mount_config_t* settings,
								  sdmmc_card_t** mounted) {
	static sdmmc_card_t card;
	static FATFS volume;
	static unsigned char work[4096];
	const MKFS_PARM format = {.fmt = FM_FAT | FM_SFD, .au_size = 4096};
	card.host = *host;
	card.csd.capacity = SECTORS;
	card.csd.sector_size = SECTOR;
	ff_diskio_register_sdmmc(0, &card);
	need(f_mkfs("0:", &format, work, sizeof(work)) == FR_OK, "format");
	need(f_mount(&volume, "0:", 1) == FR_OK, "mount");
	*mounted = &card;
	return ESP_OK;
}

static bool move(unsigned run, bool writing, uint32_t opcode, unsigned times) {
	fault = opcode;
	faults = times;
	attempts = 0;
	return storage_device_seek(image, (off_t)run * BYTES, SEEK_SET) >= 0 &&
		   storage_device_transfer(image, data, BYTES, writing) == BYTES;
}

static bool reads(unsigned run, unsigned char wanted, unsigned times) {
	memset(data, 0xee, BYTES);
	bool right = move(run, false, MMC_READ_BLOCK_MULTIPLE, times);
	for (size_t index = 0; index < BYTES; index++) {
		right = right && data[index] == wanted;
	}
	return right;
}

static bool writes(unsigned run, unsigned char value, unsigned times) {
	memset(data, value, BYTES);
	return move(run, true, MMC_WRITE_BLOCK_MULTIPLE, times);
}

static bool counted(uint32_t retries, uint32_t saved, uint32_t failures) {
	const StorageErrors errors = storage_errors();
	return errors.retries == retries && errors.saved_reads == saved &&
		   errors.failures == failures;
}

int main(void) {
	(void)storage_device_start();
	need(f_open(&file, "0:/disk.img", FA_WRITE | FA_CREATE_NEW) == FR_OK,
		 "create the image");
	for (unsigned char run = 0; run < RUN; run++) {
		UINT done = 0;
		memset(data, run, BYTES);
		need(f_write(&file, data, BYTES, &done) == FR_OK && done == BYTES,
			 "fill the image");
	}
	need(f_close(&file) == FR_OK, "close the image");
	FILE* stream =
		storage_device_fopen("/sdcard/disk.img", "/disk.img", "r+b", &image);
	need(stream != NULL && image != NULL, "open the image");
	check(counted(0, 0, 0), "the counters start at zero");
	check(reads(1, 1, 1) && counted(1, 1, 0),
		  "one failed read gives the data, as one retry and one saved read");
	check(!reads(2, 2, 3) && attempts == 3 && counted(3, 1, 1),
		  "three failed reads are reported, as two retries and one failure");
	check(storage_errors().last_code == ESP_ERR_INVALID_CRC,
		  "the last error has the code of the card");
	check(reads(2, 2, 0), "the open file reads again after a failure");
	check(writes(3, 99, 1) && reads(3, 99, 0) && counted(4, 1, 1),
		  "one failed write is repeated and is no saved read");
	check(!writes(4, 99, 3) && reads(4, 4, 0) && counted(6, 1, 2),
		  "three failed writes are reported and the old data stays");
	absent = true;
	check(!reads(5, 5, 3) && attempts == 1 && counted(6, 1, 2),
		  "a removed card is not read again and is no card error");
	absent = false;
	check(reads(5, 5, 0) && fclose(stream) == 0,
		  "with the card back the file reads and closes");
	return failed;
}
