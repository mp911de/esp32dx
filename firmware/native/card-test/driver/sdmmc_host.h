#pragma once

#include "sd_protocol_types.h"

enum { SDMMC_FREQ_HIGHSPEED = 40000 };

typedef struct {
	int width, clk, cmd, d0, d1, d2, d3, gpio_cd;
} sdmmc_slot_config_t;

#define SDMMC_HOST_DEFAULT() \
	((sdmmc_host_t){.do_transaction = sdmmc_host_do_transaction})
#define SDMMC_SLOT_CONFIG_DEFAULT() ((sdmmc_slot_config_t){0})

esp_err_t sdmmc_host_do_transaction(int slot, sdmmc_command_t* command);
