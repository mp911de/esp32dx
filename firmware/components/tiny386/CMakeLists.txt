include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/tiny386.cmake")
set(tiny386 "${tiny386_SOURCE_DIR}")
set(adapters malloc=machine_malloc calloc=machine_calloc realloc=machine_realloc
        free=machine_free strdup=machine_strdup exit=machine_core_exit abort=machine_core_abort
        __assert_func=machine_core_assert __assert_rtn=machine_core_assert_rtn)
set(sources ${TINY386_FAST_SOURCE} ${TINY386_DEVICE_SOURCES})
list(TRANSFORM sources PREPEND "${tiny386}/")
set_property(SOURCE "${tiny386}/pc.c" APPEND PROPERTY COMPILE_DEFINITIONS pcspk_ioport_write=machine_speaker_write)
if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS ${sources} INCLUDE_DIRS "${tiny386}" PRIV_REQUIRES machine storage)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ${TINY386_FEATURES} USE_FAST ${adapters})
    target_compile_definitions(${COMPONENT_LIB} INTERFACE MACHINE_SLICE_US=512 TINY386_MIXER_FRAMES=1024)
    target_compile_options(${COMPONENT_LIB} PRIVATE -w -O2 -fno-strict-aliasing -U_GNU_SOURCE)
    set_source_files_properties("${tiny386}/${TINY386_FAST_SOURCE}" PROPERTIES COMPILE_DEFINITIONS "${TINY386_CORE_DEFINITIONS}")
    target_compile_options(${COMPONENT_LIB} PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
    return()
endif()
idf_component_register(SRCS ${sources} INCLUDE_DIRS "${tiny386}" PRIV_REQUIRES esp_hw_support esp_driver_uart sdmmc machine storage)

target_compile_definitions(${COMPONENT_LIB} PRIVATE ${TINY386_FEATURES} USE_FAST BUILD_ESP32 NE2000_EXTERNAL_LINK IRAM_ATTR_CPU_EXEC1=
        ${adapters})
target_compile_definitions(${COMPONENT_LIB} INTERFACE MACHINE_SLICE_US=64 TINY386_MIXER_FRAMES=64)
target_compile_options(${COMPONENT_LIB} PRIVATE -w -O2)
set_source_files_properties("${tiny386}/${TINY386_FAST_SOURCE}" "${tiny386}/vga.c" "${tiny386}/pc.c" PROPERTIES COMPILE_OPTIONS -O3)
set_source_files_properties(${sources} PROPERTIES SKIP_LINTING ON)
set_source_files_properties("${tiny386}/${TINY386_FAST_SOURCE}" PROPERTIES COMPILE_DEFINITIONS "${TINY386_CORE_DEFINITIONS}")

find_program(HOST_CC NAMES cc clang REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(tables "${CMAKE_CURRENT_BINARY_DIR}/fmopl")
add_custom_command(OUTPUT "${tables}/fmopl.inc"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${tables}"
        COMMAND "${HOST_CC}" -DGENTABLE "${tiny386}/fmopl.c" -o "${tables}/fmoplgen" -lm
        COMMAND "${tables}/fmoplgen" > "${tables}/fmopl.inc"
        DEPENDS "${tiny386}/fmopl.c" VERBATIM)
add_custom_target(tiny386_fmopl_tables DEPENDS "${tables}/fmopl.inc")
add_dependencies(${COMPONENT_LIB} tiny386_fmopl_tables)
set_property(SOURCE "${tiny386}/fmopl.c" APPEND PROPERTY INCLUDE_DIRECTORIES "${tables}")


target_compile_options(${COMPONENT_LIB} PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")

set_property(SOURCE "${tiny386}/ide.c" APPEND PROPERTY COMPILE_OPTIONS -UBUILD_ESP32)
