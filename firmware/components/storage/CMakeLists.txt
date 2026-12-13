if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS storage.c INCLUDE_DIRS "." PRIV_REQUIRES freertos)
else()
    idf_component_register(SRCS storage.c storage-idf.c INCLUDE_DIRS "."
            PRIV_REQUIRES esp_driver_gpio esp_driver_sdmmc fatfs freertos sdmmc)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STORAGE_DEVICE)
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE STORAGE_FREERTOS)
