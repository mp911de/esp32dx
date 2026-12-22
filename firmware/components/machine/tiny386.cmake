set(adapters malloc=machine_malloc calloc=machine_calloc realloc=machine_realloc
        free=machine_free strdup=machine_strdup exit=machine_core_exit abort=machine_core_abort
        __assert_func=machine_core_assert __assert_rtn=machine_core_assert_rtn)
if(ESP386_FAST_PD)
    list(APPEND TINY386_FEATURES FAST_PD)
endif()
if(NOT CONFIG_ESP386_SPEED_SELECTION)
    list(REMOVE_ITEM TINY386_FEATURES I386_TIMING)
endif()
set_source_files_properties(${core_sources} PROPERTIES SKIP_LINTING ON
        COMPILE_DEFINITIONS "${TINY386_FEATURES};USE_FAST;${adapters}"
        COMPILE_OPTIONS "-w;-O2;-include;${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
set_property(SOURCE "${tiny386}/ide.c" APPEND PROPERTY COMPILE_DEFINITIONS IDE_TRY_MALLOC=machine_try_malloc)
set_property(SOURCE "${tiny386}/pc.c" APPEND PROPERTY COMPILE_DEFINITIONS pcspk_ioport_write=machine_speaker_write)
if(CONFIG_ESP386_TRACE)
    set_property(SOURCE "${tiny386}/pc.c" APPEND PROPERTY COMPILE_DEFINITIONS cpui386_new=machine_cpu_new)
endif()
set_property(SOURCE "${tiny386}/${TINY386_FAST_SOURCE}" APPEND PROPERTY COMPILE_DEFINITIONS ${TINY386_CORE_DEFINITIONS})

if(IDF_TARGET STREQUAL "linux")
    set_property(SOURCE ${core_sources} APPEND PROPERTY COMPILE_OPTIONS -fno-strict-aliasing -U_GNU_SOURCE)
    return()
endif()
set_property(SOURCE ${core_sources} APPEND PROPERTY COMPILE_DEFINITIONS BUILD_ESP32 NE2000_EXTERNAL_LINK IRAM_ATTR_CPU_EXEC1=)
set_property(SOURCE "${tiny386}/${TINY386_FAST_SOURCE}" "${tiny386}/vga.c" "${tiny386}/pc.c" APPEND PROPERTY COMPILE_OPTIONS -O3)
set_property(SOURCE "${tiny386}/ide.c" APPEND PROPERTY COMPILE_OPTIONS -UBUILD_ESP32)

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
