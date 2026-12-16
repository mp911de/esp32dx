idf_component_register(SRCS "psram.c" INCLUDE_DIRS "." REQUIRES esp_system freertos PRIV_REQUIRES heap)
if(CONFIG_ESP386_QUIET_START)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC QUIET_START)
endif()
