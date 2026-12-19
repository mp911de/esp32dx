#pragma once

#include "sd_protocol_types.h"

esp_err_t sdmmc_get_status(sdmmc_card_t* card);
esp_err_t sdmmc_read_sectors(sdmmc_card_t* card, void* data, size_t sector,
							 size_t count);
esp_err_t sdmmc_write_sectors(sdmmc_card_t* card, const void* data,
							  size_t sector, size_t count);
esp_err_t sdmmc_can_discard(sdmmc_card_t* card);
esp_err_t sdmmc_can_trim(sdmmc_card_t* card);
esp_err_t sdmmc_erase_sectors(sdmmc_card_t* card, size_t sector, size_t count,
							  sdmmc_erase_arg_t arg);
