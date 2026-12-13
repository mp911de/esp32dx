idf_component_register(SRCS "sound.c" "port-p4.c" INCLUDE_DIRS "."
        PRIV_REQUIRES display esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_timer priority)
