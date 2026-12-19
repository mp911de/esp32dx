#pragma once

#include "esp_err.h"

typedef void* sd_pwr_ctrl_handle_t;
typedef struct {
	int ldo_chan_id;
} sd_pwr_ctrl_ldo_config_t;

#define sd_pwr_ctrl_new_on_chip_ldo(config, handle) \
	((void)(config), (void)(handle), ESP_OK)
#define sd_pwr_ctrl_set_io_voltage(handle, millivolts) \
	((void)(handle), (void)(millivolts), ESP_OK)
#define sd_pwr_ctrl_del_on_chip_ldo(handle) ((void)(handle), ESP_OK)
