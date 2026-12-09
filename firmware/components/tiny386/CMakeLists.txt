include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/tiny386.cmake")
set(tiny386 "${tiny386_SOURCE_DIR}")
set(sources ${TINY386_FAST_SOURCE} ${TINY386_DEVICE_SOURCES})
list(TRANSFORM sources PREPEND "${tiny386}/")
idf_component_register(SRCS ${sources} INCLUDE_DIRS "${tiny386}" PRIV_REQUIRES esp_hw_support esp_driver_uart sdmmc)

target_compile_definitions(${COMPONENT_LIB} PRIVATE ${TINY386_FEATURES} USE_FAST BUILD_ESP32 IRAM_ATTR_CPU_EXEC1=)
target_compile_options(${COMPONENT_LIB} PRIVATE -w -O2)
set_source_files_properties("${tiny386}/${TINY386_FAST_SOURCE}" "${tiny386}/vga.c" "${tiny386}/pc.c" PROPERTIES COMPILE_OPTIONS -O3)
set_source_files_properties(${sources} PROPERTIES SKIP_LINTING ON)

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

target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--undefined=cpui386_step")
