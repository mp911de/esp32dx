idf_component_register(SRCS "optical.c" "optical-usb.c" "cdda.c" INCLUDE_DIRS "." PRIV_REQUIRES esp_timer log runtime tinyusb)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
