#pragma once

#include "driver/i2c_master.h"

esp_err_t display_bridge_init(i2c_master_bus_handle_t bus);
esp_err_t display_bridge_connected(i2c_master_bus_handle_t bus,
								   bool* connected);
void display_bridge_close(void);
