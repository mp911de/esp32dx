if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS keyboard.c mouse.c key-state.c INCLUDE_DIRS include PRIV_REQUIRES freertos)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic)
    return()
endif()
idf_component_register(SRCS keyboard.c mouse.c usb.c key-state.c INCLUDE_DIRS include
        PRIV_REQUIRES tinyusb esp_driver_gpio esp_hw_support esp_timer runtime soc)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--undefined=input_usb_start")
