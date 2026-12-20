idf_component_register(SRCS light-eye.c
        PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_uart esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -Wshadow)
