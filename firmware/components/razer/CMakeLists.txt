idf_component_register(SRCS "razer.c" "razer-report.c" INCLUDE_DIRS "." PRIV_REQUIRES input priority log freertos)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
