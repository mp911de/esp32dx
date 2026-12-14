if(NOT IDF_TARGET STREQUAL "linux")
    set(platform_requires vfs runtime)
endif()
idf_component_register(SRCS "exchange-disc.c" "fat-volume.c" "floppy-image.c" "shortname.c"
        INCLUDE_DIRS "include" PRIV_REQUIRES storage ${platform_requires})
set_property(SOURCE exchange-disc.c APPEND PROPERTY COMPILE_OPTIONS
        -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
