idf_component_register(SRCS "openrazer.c" "mood.c" "usb.c" "razer-report.c" INCLUDE_DIRS "include"
        REQUIRES framebuffer PRIV_REQUIRES freertos input log preboot runtime)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
