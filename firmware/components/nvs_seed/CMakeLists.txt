idf_component_register(SRCS "nvs-keys.c" "nvs-seed.c"
        INCLUDE_DIRS include PRIV_INCLUDE_DIRS .
        PRIV_REQUIRES bootloader_support esp_hw_support esp_partition mbedtls nvs_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
