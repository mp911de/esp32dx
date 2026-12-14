idf_component_register(SRCS "recovery.c" INCLUDE_DIRS "." REQUIRES framebuffer service PRIV_REQUIRES preboot runtime freertos)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
