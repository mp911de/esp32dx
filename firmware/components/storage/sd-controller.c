#include <sys/lock.h>

#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_private/sd_host_private.h"
#include "esp_rom_sys.h"
#include "sd_protocol_defs.h"

enum { RESET_US = 1000, STOP_MS = 500 };

static const char* const TAG = "sd-controller";
static _lock_t lock;

sd_host_slot_handle_t sdmmc_get_slot_handle(int slot);
esp_err_t __real_sdmmc_host_do_transaction(int slot, sdmmc_command_t* command);
esp_err_t __wrap_sdmmc_host_do_transaction(int slot, sdmmc_command_t* command);

static bool reset_done(sdmmc_dev_t* device) {
	return sdmmc_ll_is_controller_reset_done(device) &&
		   sdmmc_ll_is_dma_reset_done(device) &&
		   sdmmc_ll_is_fifo_reset_done(device);
}

static esp_err_t reset(sd_host_sdmmc_slot_t* slot) {
	sdmmc_dev_t* device = slot->ctlr->hal.dev;
	sdmmc_ll_reset_controller(device);
	sdmmc_ll_reset_dma(device);
	sdmmc_ll_reset_fifo(device);
	for (unsigned waited = 0; !reset_done(device); waited++) {
		if (waited == RESET_US) {
			return ESP_ERR_TIMEOUT;
		}
		esp_rom_delay_us(1);
	}
	(void)xQueueReset(slot->ctlr->event_queue);
	return sd_host_slot_set_card_clk(slot);
}

static bool moves_blocks(uint32_t opcode) {
	return opcode == MMC_READ_BLOCK_SINGLE ||
		   opcode == MMC_READ_BLOCK_MULTIPLE ||
		   opcode == MMC_WRITE_BLOCK_SINGLE ||
		   opcode == MMC_WRITE_BLOCK_MULTIPLE;
}

static void recover(int slot, const sdmmc_command_t* command, esp_err_t error) {
	sd_host_slot_handle_t handle = sdmmc_get_slot_handle(slot);
	const esp_err_t result =
		reset(__containerof(handle, sd_host_sdmmc_slot_t, drv));
	ESP_LOGW(TAG, "Slot %d command %lu failed with 0x%X, controller reset: %s",
			 slot, (unsigned long)command->opcode, (unsigned)error,
			 esp_err_to_name(result));
	if (result == ESP_OK && moves_blocks(command->opcode)) {
		sdmmc_command_t stop = {
			.opcode = MMC_STOP_TRANSMISSION,
			.flags = SCF_CMD_AC | SCF_RSP_R1B | SCF_WAIT_BUSY,
			.timeout_ms = STOP_MS};
		(void)__real_sdmmc_host_do_transaction(slot, &stop);
	}
}

esp_err_t __wrap_sdmmc_host_do_transaction(int slot, sdmmc_command_t* command) {
	_lock_acquire(&lock);
	const esp_err_t result = __real_sdmmc_host_do_transaction(slot, command);
	const esp_err_t error = result != ESP_OK ? result : command->error;
	if (result == ESP_ERR_TIMEOUT ||
		(error != ESP_OK && result == ESP_OK && command->data != NULL)) {
		recover(slot, command, error);
	}
	_lock_release(&lock);
	return result;
}
