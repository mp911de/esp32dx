if(NOT IDF_TARGET STREQUAL "linux")
    set(storage vfs psram)
endif()
idf_component_register(SRCS "exchange.c" "shortname.c" INCLUDE_DIRS "include" PRIV_REQUIRES ${storage} storage)

target_compile_options(${COMPONENT_LIB} PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
