if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS "debug-console.c" "settings-file.c"
            INCLUDE_DIRS "." REQUIRES input service PRIV_REQUIRES freertos runtime storage)
else()
    idf_component_register(SRCS "debug-console.c" "settings-nvs.c" "usb-device.c"
            INCLUDE_DIRS "." REQUIRES input service
            PRIV_REQUIRES console esp_driver_usb_serial_jtag freertos nvs_flash nvs_store runtime vfs)
endif()

