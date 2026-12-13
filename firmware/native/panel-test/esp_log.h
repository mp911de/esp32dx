#pragma once

#define esp_err_to_name(err) "error"
#define ESP_LOGE(...) panel_log(__VA_ARGS__)
#define ESP_LOGI(...) panel_log(__VA_ARGS__)
void panel_log(const char*, const char*, ...);
