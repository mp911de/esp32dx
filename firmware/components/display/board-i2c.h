#pragma once

#include "driver/i2c_master.h"

esp_err_t board_i2c_start(i2c_master_bus_handle_t* shared);
