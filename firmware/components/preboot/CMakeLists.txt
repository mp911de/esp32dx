idf_component_register(SRCS "preboot.c" "splash.c" INCLUDE_DIRS "." PRIV_REQUIRES vgafont)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic)
