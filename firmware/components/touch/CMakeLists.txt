idf_component_register(SRCS "port-touch.c" "${rpi_touch_display_2_SOURCE_DIR}/examples/bars/main/touch.c"
        INCLUDE_DIRS "." PRIV_INCLUDE_DIRS "${rpi_touch_display_2_SOURCE_DIR}/examples/bars/main"
        REQUIRES input display PRIV_REQUIRES esp_driver_i2c esp_timer i2c runtime rpi_touch_display_2 esp_lcd_touch_gt911)
