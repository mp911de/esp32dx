if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS "debug-console.c" "settings-file.c" "usb-host.c"
            INCLUDE_DIRS "." REQUIRES service PRIV_REQUIRES freertos storage)
else()
    idf_component_register(SRCS "debug-console.c" "settings-nvs.c" "usb-device.c"
            INCLUDE_DIRS "." REQUIRES service
            PRIV_REQUIRES console esp_driver_usb_serial_jtag freertos nvs_flash priority vfs)
endif()

