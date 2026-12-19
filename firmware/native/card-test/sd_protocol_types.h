#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "esp_err.h"

enum { MMC_WRITE_BLOCK_SINGLE = 24, MMC_WRITE_BLOCK_MULTIPLE = 25 };

typedef struct {
	uint32_t opcode;
	esp_err_t error;
} sdmmc_command_t;

typedef struct {
	int slot;
	int max_freq_khz;
	void* pwr_ctrl_handle;
	esp_err_t (*do_transaction)(int slot, sdmmc_command_t* command);
} sdmmc_host_t;

typedef struct {
	sdmmc_host_t host;
	struct {
		int capacity;
		int sector_size;
	} csd;
	int real_freq_khz;
} sdmmc_card_t;

typedef enum { SDMMC_ERASE_ARG, SDMMC_DISCARD_ARG } sdmmc_erase_arg_t;
