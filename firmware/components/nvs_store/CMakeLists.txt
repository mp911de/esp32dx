idf_component_register(SRCS "nvs-store.c" "nvs-callers.c" INCLUDE_DIRS include
        REQUIRES esp_common PRIV_REQUIRES esp_system freertos log nvs_flash nvs_seed runtime)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
foreach(wrapped nvs_open nvs_close nvs_set_blob nvs_get_blob nvs_erase_key nvs_commit)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${wrapped}")
endforeach()
