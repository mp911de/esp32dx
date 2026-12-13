if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    esp386_dependency(miniz)
endif()
if(NOT IDF_TARGET STREQUAL "linux")
    set(storage vfs psram)
endif()
idf_component_register(SRCS "archive.c" "${miniz_SOURCE_DIR}/miniz.c" INCLUDE_DIRS "include"
        PRIV_INCLUDE_DIRS "${miniz_SOURCE_DIR}" PRIV_REQUIRES ${storage} storage)
set_source_files_properties("${miniz_SOURCE_DIR}/miniz.c" PROPERTIES SKIP_LINTING ON COMPILE_OPTIONS -w)

target_compile_options(${COMPONENT_LIB} PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
