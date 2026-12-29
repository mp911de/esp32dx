set(translation "${CMAKE_CURRENT_BINARY_DIR}/translation")
file(CONFIGURE OUTPUT "${translation}/aot_cfg.h" CONTENT "")
set(translation_core "${tiny386}/${TINY386_FAST_SOURCE}" "${tiny386}/i8257.c" "${tiny386}/pc.c" "${tiny386}/vga.c")
set_source_files_properties(${translation_sources} PROPERTIES SKIP_LINTING ON
        COMPILE_OPTIONS "-w;-O2;-std=gnu17;-include;${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h"
        COMPILE_DEFINITIONS BUILD_ESP32)
set_property(SOURCE ${translation_core} ${translation_sources} APPEND PROPERTY COMPILE_DEFINITIONS
        NATIVE_PROGRAMS AOT_KEEP_CHECK "BART_FIRMWARE=\"${ESP386_VERSION}\"")
set_property(SOURCE ${translation_core} ${translation_sources} APPEND PROPERTY INCLUDE_DIRECTORIES
        "${translation}" "${BART}/runtime" "${BART}/modules" "${BART}/frinc" "${BART}/cle")
set_property(SOURCE "${BART}/frinc/bartfile-dos.c" APPEND PROPERTY COMPILE_DEFINITIONS
        calloc=bart_calloc free=bart_calloc_free)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_cpu_configure_region_protection")
target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/translation.ld")
